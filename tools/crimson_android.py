"""Crimson Shift (Forza Motorsport 4 TU4) for Android arm64-v8a (no Gradle).

Cross-compiles libmain.so, libcrimson_shift_XMediaFacade_default.so,
libcrimson_shift_SpeechFacade_default.so, librexruntime.so, librexgpu-fh1.so,
and the 4 libadrenotools hook libraries via CMake + Android NDK, bundles
libshift_forzatech_render.so, libshift_forzatech_audio.so, and Mesa Turnip
Gen8 v37, enforces 16 KiB (0x4000) PT_LOAD alignment on every .so via
llvm-readelf -lW, and builds/signs the APK with aapt2, javac, d8, and apk_sign.py.

  crimson_android.py doctor [--install --accept-licenses]
  crimson_android.py build [--jobs N]
  crimson_android.py package
  crimson_android.py install
  crimson_android.py push-data [--device-root DIR]
  crimson_android.py push-driver ZIP [--name NAME]
  crimson_android.py run [-- args]
  crimson_android.py stop
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import time
import urllib.request
import zipfile
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import apk_sign  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"
CONFIG = json.loads((ROOT / "config" / "android-toolchain.json").read_text(encoding="utf-8"))
PACKAGE = CONFIG["package"]
ACTIVITY = CONFIG["activity"]
WORK = ROOT / ".local" / "android"
DOWNLOADS = ROOT / ".local" / "downloads"
LOCAL_SDK = ROOT / ".local" / "toolchain" / "android-sdk"

NATIVE_LIBRARIES = (
    "librexruntime.so",
    "librexgpu-fh1.so",
    "libcrimson_shift_SpeechFacade_default.so",
    "libcrimson_shift_XMediaFacade_default.so",
    "libmain.so",
)
FORZATECH_LIBRARIES = (
    "libshift_forzatech_render.so",
    "libshift_forzatech_audio.so",
)
ADRENOTOOLS_HOOKS = (
    "libhook_impl.so",
    "libmain_hook.so",
    "libfile_redirect_hook.so",
    "libgsl_alloc_hook.so",
)
BUNDLED_DRIVERS = ["turnip-gen8-v37"]


class AndroidError(RuntimeError):
    pass


def _exe(name: str) -> str:
    return name + (".exe" if WINDOWS else "")


def _script(name: str) -> str:
    return name + (".bat" if WINDOWS else "")


def sdk_root() -> Path:
    candidates = [os.environ.get("ANDROID_HOME"), os.environ.get("ANDROID_SDK_ROOT")]
    if WINDOWS and os.environ.get("LOCALAPPDATA"):
        candidates.append(str(Path(os.environ["LOCALAPPDATA"]) / "Android" / "Sdk"))
    home = Path.home()
    candidates += [
        str(home / "Library" / "Android" / "sdk"),
        str(home / "Android" / "Sdk"),
        str(LOCAL_SDK),
    ]
    for candidate in candidates:
        if candidate and (Path(candidate) / "platform-tools").is_dir():
            return Path(candidate)
    return LOCAL_SDK


def _pinned_tool(name: str) -> Path | None:
    try:
        entry = json.loads((ROOT / "config" / "release-toolchain.json").read_text(encoding="utf-8"))[name]
    except (OSError, KeyError, json.JSONDecodeError):
        return None
    path = ROOT / entry["install_path"] / entry["executable"]
    return path if path.is_file() else None


def _find_javac() -> Path | None:
    candidates = []
    if os.environ.get("JAVA_HOME"):
        candidates.append(Path(os.environ["JAVA_HOME"]) / "bin" / _exe("javac"))
    which = shutil.which("javac")
    if which:
        candidates.append(Path(which))
    if WINDOWS:
        for base in (Path("C:/Program Files/Microsoft"), Path("C:/Program Files/Eclipse Adoptium"),
                     Path("C:/Program Files/Java"), Path("C:/Program Files/Android/Android Studio/jbr")):
            if base.is_dir():
                if (base / "bin" / "javac.exe").is_file():
                    candidates.append(base / "bin" / "javac.exe")
                candidates.extend(sorted(base.glob("*/bin/javac.exe"), reverse=True))
    for c in candidates:
        if c and c.is_file():
            return c
    return None


class Tools:
    def __init__(self) -> None:
        self.sdk = sdk_root()
        pins = CONFIG["android_sdk"]
        self.ndk = self.sdk / "ndk" / pins["ndk"]
        build_tools = self.sdk / "build-tools" / pins["build_tools"]
        self.android_jar = self.sdk / "platforms" / pins["platform"] / "android.jar"
        self.adb = self.sdk / "platform-tools" / _exe("adb")
        self.aapt2 = build_tools / _exe("aapt2")
        self.d8 = build_tools / _script("d8")
        self.javac = _find_javac()
        host = "windows-x86_64" if WINDOWS else f"{platform.system().lower()}-x86_64"
        prebuilt = self.ndk / "toolchains" / "llvm" / "prebuilt" / host
        self.llvm_bin = prebuilt / "bin"
        self.strip = self.llvm_bin / _exe("llvm-strip")
        self.readelf = self.llvm_bin / _exe("llvm-readelf")
        self.libcxx = prebuilt / "sysroot" / "usr" / "lib" / "aarch64-linux-android" / "libc++_shared.so"
        self.cmake = _pinned_tool("cmake") or shutil.which("cmake")
        self.ninja = _pinned_tool("ninja") or shutil.which("ninja")
        self.python = _pinned_tool("python") or Path(sys.executable)

    def missing(self) -> list[str]:
        required = {
            "NDK " + CONFIG["android_sdk"]["ndk"]: self.ndk / "build" / "cmake" / "android.toolchain.cmake",
            "platform-tools (adb)": self.adb,
            "build-tools " + CONFIG["android_sdk"]["build_tools"]: self.aapt2,
            CONFIG["android_sdk"]["platform"]: self.android_jar,
            f"JDK {CONFIG['jdk_major']}+ (javac)": self.javac,
            "CMake": self.cmake,
            "Ninja": self.ninja,
        }
        return [name for name, path in required.items() if not path or not Path(path).exists()]


def run(command: list, **kwargs) -> subprocess.CompletedProcess:
    completed = subprocess.run([str(part) for part in command], **kwargs)
    if completed.returncode:
        raise AndroidError(f"{Path(str(command[0])).name} failed ({completed.returncode})")
    return completed


def adb(tools: Tools, args: argparse.Namespace, *command, **kwargs):
    prefix = [tools.adb] + (["-s", args.serial] if args.serial else [])
    return run(prefix + list(command), **kwargs)


def adb_output(tools: Tools, args: argparse.Namespace, command: str) -> str:
    prefix = [str(tools.adb)] + (["-s", args.serial] if args.serial else [])
    return subprocess.run(prefix + ["shell", command], capture_output=True, text=True).stdout.strip()


def device_root(tools: Tools, args: argparse.Namespace) -> str:
    if getattr(args, "device_root", None):
        return args.device_root.rstrip("/")
    roots = [f"/sdcard/Android/data/{PACKAGE}/files"] + [
        f"/storage/{volume}/Android/data/{PACKAGE}/files"
        for volume in adb_output(tools, args, "ls /storage").split()
        if volume not in ("emulated", "self")
    ]
    for root in roots:
        if adb_output(tools, args, f"[ -f '{root}/game/disc/default.xex' ] && echo yes") == "yes":
            return root
    return roots[0]


def share_with_app(tools: Tools, args: argparse.Namespace, *remote: str) -> None:
    for path in remote:
        adb(tools, args, "shell", f"find '{path}' -user shell -exec chmod a+rwX {{}} +")


def build_directory() -> Path:
    return ROOT / "out" / "build" / CONFIG["configure_preset"]


def _version() -> tuple[str, int]:
    name = os.environ.get("CRIMSON_SHIFT_VERSION") or CONFIG.get("version_name", "0.1.0")
    code = int(CONFIG.get("version_code", 100))
    return name, code


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def download(entry: dict, label: str) -> Path:
    DOWNLOADS.mkdir(parents=True, exist_ok=True)
    url = entry["url"]
    name = url.replace("\\", "/").rsplit("/", 1)[1].replace("%2B", "+")
    target = DOWNLOADS / name
    want = entry["sha256"].upper()
    if target.is_file() and _sha256(target) == want:
        return target
    partial = target.with_name(target.name + ".partial")
    request = urllib.request.Request(url, headers={"User-Agent": "crimson-shift-android"})
    for attempt in range(1, 4):
        try:
            with urllib.request.urlopen(request, timeout=60) as response, partial.open("wb") as stream:
                while block := response.read(1 << 20):
                    stream.write(block)
            break
        except OSError as error:
            if attempt == 3:
                raise AndroidError(f"downloading {label} failed ({error})") from error
            time.sleep(3 * attempt)
    partial.replace(target)
    if _sha256(target) != want:
        target.unlink()
        raise AndroidError(f"{label} from {url} failed SHA-256 verification")
    return target


def unpack(archive: Path, install: Path) -> None:
    staging = install.with_name(install.name + ".staging")
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir(parents=True)
    prefix = "\\\\?\\" if WINDOWS else ""
    with zipfile.ZipFile(archive) as zipped:
        zipped.extractall(prefix + str(staging.resolve()))
    entries = list(staging.iterdir())
    source = entries[0] if len(entries) == 1 and entries[0].is_dir() else staging
    if install.exists():
        shutil.rmtree(install)
    install.parent.mkdir(parents=True, exist_ok=True)
    source.rename(install)
    if staging.exists():
        shutil.rmtree(staging)


def host_generator() -> Path | None:
    suffix = ".exe" if WINDOWS else ""
    host = "win" if WINDOWS else ("mac" if platform.system() == "Darwin" else "linux")
    arch = "amd64" if platform.machine().lower() in ("amd64", "x86_64") else "arm64"
    for candidate in (
        ROOT / "thirdparty" / "shiftglue-sdk" / "out" / f"{host}-{arch}" / f"rexglue{suffix}",
        ROOT / "thirdparty" / "shiftglue-sdk" / "out" / f"{host}-{arch}" / "Release" / f"rexglue{suffix}",
        ROOT / "out" / "build" / "win-amd64-release" / "rexglue-sdk" / "src" / "rexglue" / f"rexglue{suffix}",
    ):
        if candidate.is_file():
            return candidate
    return None


def configured(directory: Path) -> bool:
    return (directory / "CMakeCache.txt").is_file() and (directory / "build.ninja").is_file()


def doctor(args: argparse.Namespace) -> int:
    tools = Tools()
    missing = tools.missing()
    for line in (
        f"sdk: {tools.sdk}",
        f"ndk: {tools.ndk}",
        f"aapt2: {tools.aapt2}",
        f"d8: {tools.d8}",
        f"javac: {tools.javac}",
        f"cmake: {tools.cmake}",
        f"ninja: {tools.ninja}",
        f"host_generator: {host_generator()}",
    ):
        print(line)
    if missing:
        print("missing: " + ", ".join(missing), file=sys.stderr)
        return 1
    print("ready")
    return 0


def build(args: argparse.Namespace) -> int:
    tools = Tools()
    missing = tools.missing()
    if missing:
        raise AndroidError("missing " + ", ".join(missing))
    if not (ROOT / ".local" / "generated" / "default" / "sources.cmake").is_file():
        raise AndroidError("generated game code is missing; build desktop first (tools/build.ps1)")
    generator = host_generator()
    if not generator:
        raise AndroidError("host rexglue generator is missing; build desktop first (tools/build.ps1)")

    environment = dict(os.environ, ANDROID_NDK_HOME=str(tools.ndk))
    directory = build_directory()
    if not configured(directory):
        run(
            [
                tools.cmake,
                "--preset",
                CONFIG["configure_preset"],
                f"-DREXSDK_DIR={(ROOT / 'thirdparty' / 'shiftglue-sdk').as_posix()}",
                "-DCRIMSON_SHIFT_SHIFTGLUE_KIT=",
                f"-DCRIMSON_SHIFT_HOST_CODEGEN={generator.as_posix()}",
                f"-DCMAKE_MAKE_PROGRAM={tools.ninja}",
                f"-DPython3_EXECUTABLE={tools.python}",
                f"-DPYTHON_EXECUTABLE={tools.python}",
            ],
            cwd=ROOT,
            env=environment,
        )
    targets = [
        "crimson_shift",
        "crimson_shift_SpeechFacade_default",
        "crimson_shift_XMediaFacade_default",
    ] + [Path(name).stem.removeprefix("lib") for name in ADRENOTOOLS_HOOKS]
    command = [tools.cmake, "--build", directory, "--target", *targets]
    if args.jobs:
        command += ["-j", str(args.jobs)]
    run(command, cwd=ROOT, env=environment)
    return package(args, tools)


def bundled_driver_files() -> list[tuple[Path, str]]:
    files = []
    for name in BUNDLED_DRIVERS:
        binary = WORK / "drivers" / name
        found = sorted(binary.glob("*")) if binary.is_dir() else []
        if not any(path.suffix == ".so" for path in found):
            # Reuse sibling cached Turnip driver if already downloaded, else fetch pinned SHA-256 archive.
            for sibling in (
                ROOT.parent / "lavender-shift" / ".local" / "android" / "drivers" / name,
                ROOT.parent / "horizon1-recomp" / ".local" / "android" / "drivers" / name,
            ):
                if sibling.is_dir() and any(p.suffix == ".so" for p in sibling.glob("*")):
                    binary.mkdir(parents=True, exist_ok=True)
                    for src in sibling.glob("*"):
                        if src.is_file():
                            shutil.copy2(src, binary / src.name)
                    found = sorted(binary.glob("*"))
                    break
        entry = CONFIG.get("drivers", {}).get(name)
        if not any(path.suffix == ".so" for path in found) and entry:
            archive = download(entry, f"the {name} driver")
            unpack(archive, binary)
            archive.unlink()
            found = sorted(binary.glob("*"))
        if not any(path.suffix == ".so" for path in found):
            raise AndroidError(f"bundled driver {name} is missing from {binary}")
        notice = ROOT / "android" / "drivers" / name
        seen = set()
        for path in found + sorted(notice.glob("*")):
            if path.is_file() and path.name not in seen:
                seen.add(path.name)
                files.append((path, f"assets/drivers/{name}/{path.name}"))
    return files


def _java_parts(tools: Tools, staging: Path, version_name: str, version_code: int) -> tuple[Path, Path]:
    (staging / "classes").mkdir(parents=True, exist_ok=True)
    (staging / "dex").mkdir(exist_ok=True)
    manifest = (ROOT / "android" / "AndroidManifest.xml").read_text(encoding="utf-8")
    manifest = manifest.replace("<manifest ", f'<manifest package="{PACKAGE}" ', 1)
    (staging / "AndroidManifest.xml").write_text(manifest, encoding="utf-8")
    unsigned = staging / "unsigned.apk"
    resources = staging / "resources.zip"
    run([tools.aapt2, "compile", "--dir", ROOT / "android" / "res", "-o", resources])
    run(
        [
            tools.aapt2,
            "link",
            "-o",
            unsigned,
            "-I",
            tools.android_jar,
            "--manifest",
            staging / "AndroidManifest.xml",
            resources,
            "--min-sdk-version",
            str(CONFIG["min_sdk"]),
            "--target-sdk-version",
            str(CONFIG["target_sdk"]),
            "--version-name",
            version_name,
            "--version-code",
            str(version_code),
        ]
    )
    sdl_java = (
        ROOT / "thirdparty" / "shiftglue-sdk" / "thirdparty" / "sdl3"
        / "android-project" / "app" / "src" / "main" / "java"
    )
    sources = sorted(sdl_java.rglob("*.java")) + sorted((ROOT / "android" / "java").rglob("*.java"))
    run(
        [
            tools.javac,
            "-source",
            "1.8",
            "-target",
            "1.8",
            "-nowarn",
            "-Xlint:-options",
            "-bootclasspath",
            tools.android_jar,
            "-classpath",
            tools.android_jar,
            "-encoding",
            "UTF-8",
            "-d",
            staging / "classes",
            *sources,
        ]
    )
    classes = staging / "classes.jar"
    with zipfile.ZipFile(classes, "w", zipfile.ZIP_DEFLATED) as jar:
        for path in sorted((staging / "classes").rglob("*.class")):
            jar.write(path, path.relative_to(staging / "classes").as_posix())
    run(
        [
            tools.d8,
            "--release",
            "--min-api",
            str(CONFIG["min_sdk"]),
            "--lib",
            tools.android_jar,
            "--output",
            staging / "dex",
            classes,
        ]
    )
    return unsigned, staging / "dex" / "classes.dex"


def package(args: argparse.Namespace, tools: Tools | None = None) -> int:
    tools = tools or Tools()
    directory = build_directory()
    libraries: list[Path] = []
    places = [directory, ROOT / "thirdparty" / "shiftglue-sdk" / "out" / "android-arm64"]
    for name in NATIVE_LIBRARIES + ADRENOTOOLS_HOOKS:
        found = [
            path
            for place in places
            if place.is_dir()
            for path in place.glob(f"**/{name}")
            if "CMakeFiles" not in path.parts
        ]
        if not found:
            raise AndroidError(f"{name} is not built in {directory}")
        libraries.append(max(found, key=lambda p: p.stat().st_mtime))

    ft_places = [
        ROOT / "android" / "libs" / CONFIG["abi"],
        directory,
        ROOT.parent / "shift-engine" / "build-android-arm64" / "libs",
    ]
    for name in FORZATECH_LIBRARIES:
        matched = None
        for place in ft_places:
            if not place.is_dir():
                continue
            found = [path for path in place.glob(f"**/{name}") if "CMakeFiles" not in path.parts]
            if found:
                matched = max(found, key=lambda p: p.stat().st_mtime)
                break
        if not matched:
            raise AndroidError(f"{name} not found in {ft_places}")
        libraries.append(matched)
    libraries.append(tools.libcxx)

    staging = WORK / "package"
    if staging.exists():
        shutil.rmtree(staging)
    (staging / "lib").mkdir(parents=True)
    version_name, version_code = _version()
    unsigned, dex = _java_parts(tools, staging, version_name, version_code)

    stripped: list[Path] = []
    pt_load_aligns: dict[str, str] = {}
    for library in libraries:
        target = staging / "lib" / library.name
        run([tools.strip, "--strip-debug", "-o", target, library])
        stripped.append(target)
        segments = subprocess.run(
            [str(tools.readelf), "-lW", str(target)], capture_output=True, text=True, check=True
        ).stdout.splitlines()
        aligns = {int(line.split()[-1], 16) for line in segments if line.strip().startswith("LOAD")}
        if not aligns or min(aligns) < 0x4000:
            raise AndroidError(f"{target.name} has PT_LOAD alignment below 0x4000: {aligns}")
        pt_load_aligns[target.name] = hex(min(aligns))

    try:
        commit = subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True, text=True
        ).stdout.strip()
    except OSError:
        commit = ""
    (staging / "crimson_shift_build.json").write_text(
        json.dumps(
            {
                "schema_version": 1,
                "version": version_name,
                "commit": commit,
                "built_utc": datetime.now(timezone.utc).isoformat(),
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    driver_files = bundled_driver_files()
    with zipfile.ZipFile(unsigned, "a", compression=zipfile.ZIP_DEFLATED, strict_timestamps=False) as apk:
        apk.write(dex, "classes.dex")
        apk.write(staging / "crimson_shift_build.json", "assets/crimson_shift_build.json")
        for library in stripped:
            apk.write(library, f"lib/{CONFIG['abi']}/{library.name}")
        for path, name in driver_files:
            apk.write(path, name)

    output = WORK / "crimson-shift.apk"
    signing = WORK / "signing"
    key, certificate = apk_sign.signing_key(signing)
    output.write_bytes(apk_sign.sign(unsigned.read_bytes(), key, certificate))
    print(
        json.dumps(
            {
                "apk": str(output),
                "bytes": output.stat().st_size,
                "version": version_name,
                "libraries": pt_load_aligns,
                "bundled_drivers": [name for _, name in driver_files],
            },
            indent=2,
        )
    )
    return 0


def install(args: argparse.Namespace) -> int:
    tools = Tools()
    apk = WORK / "crimson-shift.apk"
    if not apk.is_file():
        raise AndroidError("build the package first (crimson_android.py build)")
    adb(tools, args, "install", "-r", apk)
    return 0


def push_data(args: argparse.Namespace) -> int:
    tools = Tools()
    game = ROOT / ".local" / "game"
    if not (game / "disc" / "default.xex").is_file():
        raise AndroidError(f"extracted FM4 disc not found at {game / 'disc'}")
    remote = device_root(tools, args)
    adb(tools, args, "shell", "mkdir", "-p", f"{remote}/game/disc", f"{remote}/game/update",
        f"{remote}/game/content", f"{remote}/user")
    for folder in ("disc", "update", "content"):
        src_dir = game / folder
        if not src_dir.is_dir():
            continue
        folders = sorted(
            f"{remote}/game/{folder}/{path.relative_to(src_dir).as_posix()}"
            for path in src_dir.rglob("*")
            if path.is_dir()
        )
        for start in range(0, len(folders), 64):
            adb(tools, args, "shell", "mkdir -p " + " ".join(f"'{p}'" for p in folders[start:start + 64]))
        for entry in sorted(src_dir.iterdir()):
            adb(tools, args, "push", "--sync", entry, f"{remote}/game/{folder}/")
    share_with_app(tools, args, f"{remote}/game", f"{remote}/user")
    print(f"game files pushed to {remote}/game")
    return 0


def push_driver(args: argparse.Namespace) -> int:
    tools = Tools()
    source = args.driver.resolve()
    name = args.name or source.stem.lower()
    staging = WORK / "driver-staging" / name
    if staging.exists():
        shutil.rmtree(staging)
    if source.is_dir():
        shutil.copytree(source, staging)
    else:
        with zipfile.ZipFile(source) as archive:
            archive.extractall(staging)
    if not any(staging.glob("*.so")):
        raise AndroidError(f"{source} holds no driver library (.so)")
    root = device_root(tools, args)
    remote = f"{root}/user/drivers/{name}"
    adb(tools, args, "shell", "rm", "-rf", remote)
    adb(tools, args, "shell", "mkdir", "-p", remote)
    adb(tools, args, "push", f"{staging}{os.sep}.", remote, stdout=subprocess.DEVNULL)
    share_with_app(tools, args, f"{root}/user/drivers")
    print(f"driver {name}: run with --android_gpu_driver={name}")
    return 0


def run_game(args: argparse.Namespace) -> int:
    tools = Tools()
    extras: list[str] = []
    if args.game_arguments:
        extras += ["--esa", "args", ",".join(args.game_arguments)]
    adb(tools, args, "shell", "am", "start", "-S", "-W", "-n", f"{PACKAGE}/{ACTIVITY}", *extras,
        stdout=subprocess.DEVNULL)
    return 0


def stop(args: argparse.Namespace) -> int:
    adb(Tools(), args, "shell", "am", "force-stop", PACKAGE)
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--serial", help="adb device serial")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("doctor").set_defaults(handler=doctor)
    cmd = sub.add_parser("build")
    cmd.add_argument("--jobs", type=int)
    cmd.set_defaults(handler=build)
    sub.add_parser("package").set_defaults(handler=package)
    sub.add_parser("install").set_defaults(handler=install)
    cmd = sub.add_parser("push-data")
    cmd.add_argument("--device-root")
    cmd.set_defaults(handler=push_data)
    cmd = sub.add_parser("push-driver")
    cmd.add_argument("driver", type=Path)
    cmd.add_argument("--name")
    cmd.add_argument("--device-root")
    cmd.set_defaults(handler=push_driver)
    cmd = sub.add_parser("run")
    cmd.add_argument("game_arguments", nargs="*")
    cmd.set_defaults(handler=run_game)
    sub.add_parser("stop").set_defaults(handler=stop)
    args = parser.parse_args()
    try:
        return args.handler(args)
    except AndroidError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
