#!/usr/bin/env python3
"""Packages the prebuilt Crimson Shift (Forza Motorsport 4 TU4) desktop launcher
and compiled runtime binaries for Linux and macOS.

  python tools/package-launcher.py --platform linux-x64 --runtime-dir out/build/linux-amd64-release
  python tools/package-launcher.py --platform osx-arm64 --runtime-dir out/build/macos-arm64-release
  python tools/package-launcher.py --platform osx-x64   --runtime-dir out/build/macos-amd64-release
"""

from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ARTIFACTS = ROOT / ".artifacts" / "launcher-desktop"
PROJECT = ROOT / "launcher" / "CrimsonShift.Launcher.Desktop" / "CrimsonShift.Launcher.Desktop.csproj"

FORBIDDEN_EXTS = {
    ".iso", ".xex", ".xexp", ".pdb", ".obj", ".lib", ".dxil",
    ".apk", ".aab", ".idsig", ".keystore", ".jks", ".dex",
}

MAC_RUNTIMES = {
    "osx-arm64": ("macos-arm64", "arm64", "13.3"),
    "osx-x64": ("macos-x86_64", "x86_64", "13.3"),
}

INFO_PLIST = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Crimson Shift</string>
  <key>CFBundleDisplayName</key><string>Crimson Shift</string>
  <key>CFBundleIdentifier</key><string>studio.deimos.crimsonshift.launcher</string>
  <key>CFBundleVersion</key><string>{version}</string>
  <key>CFBundleShortVersionString</key><string>{version}</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleExecutable</key><string>CrimsonShiftLauncher</string>
  <key>LSMinimumSystemVersion</key><string>{minimum}</string>
  <key>LSArchitecturePriority</key><array><string>{architecture}</string></array>
  <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
"""


def required_runtime_names(platform_id: str) -> list[str]:
    if platform_id == "linux-x64":
        return [
            "crimson_shift",
            "libshift_forzatech_render.so",
            "libshift_forzatech_audio.so",
        ]
    return [
        "crimson_shift",
        "libshift_forzatech_render.dylib",
        "libshift_forzatech_audio.dylib",
    ]


def git(*arguments: str) -> str:
    return subprocess.run(
        ["git", "-C", str(ROOT)] + list(arguments),
        capture_output=True, text=True, check=True,
    ).stdout.strip()


def validate_stage(stage_root: Path) -> None:
    for item in stage_root.rglob("*"):
        if not item.is_file():
            continue
        if item.suffix.lower() in FORBIDDEN_EXTS:
            raise SystemExit(f"forbidden file entered binary package: {item}")
    for bad_dir in ("data", ".local"):
        if (stage_root / bad_dir).exists():
            raise SystemExit(f"forbidden user directory entered binary package: {bad_dir}")


def stage_common_files(stage_root: Path, runtime_dir: Path, platform_id: str, version: str) -> None:
    bin_out = stage_root / "bin"
    bin_out.mkdir(parents=True, exist_ok=True)
    for name in required_runtime_names(platform_id):
        src = runtime_dir / name
        if not src.is_file():
            raise SystemExit(f"required runtime file is missing: {src}")
        shutil.copy2(src, bin_out / name)
        if name == "crimson_shift":
            (bin_out / name).chmod(0o755)
    for item in sorted(runtime_dir.iterdir()):
        if not item.is_file():
            continue
        lname = item.name.lower()
        if lname.endswith(".dylib") or ".so" in lname or lname == "gamecontrollerdb.txt":
            dst = bin_out / item.name
            if not dst.exists():
                shutil.copy2(item, dst)
    upscalers = runtime_dir / "upscalers"
    if upscalers.is_dir():
        shutil.copytree(upscalers, bin_out / "upscalers", dirs_exist_ok=True)

    (stage_root / "portable.txt").write_text("", encoding="utf-8")
    (stage_root / "config").mkdir(parents=True, exist_ok=True)
    provenance = {
        "schema_version": 1,
        "release_kind": "binary",
        "product": "Crimson Shift",
        "title_id": "4D530910",
        "version": version,
        "commit": git("rev-parse", "HEAD"),
        "dirty": bool(git("status", "--porcelain")),
    }
    (stage_root / "config" / "release-provenance.json").write_text(
        json.dumps(provenance, indent=2) + "\n", encoding="utf-8"
    )


def write_sha256_sidecar(archive_path: Path) -> str:
    digest = hashlib.sha256(archive_path.read_bytes()).hexdigest()
    archive_path.with_name(archive_path.name + ".sha256").write_text(
        f"{digest}  {archive_path.name}\n", encoding="utf-8"
    )
    return digest


def publish(runtime: str, version: str, output: Path) -> None:
    file_version = version.split("-", 1)[0] + ".0"
    subprocess.run(
        [
            "dotnet", "publish", str(PROJECT), "-c", "Release", "-r", runtime,
            "--self-contained", "true", "-o", str(output),
            f"-p:BaseOutputPath={ARTIFACTS / 'build'}/",
            f"-p:Version={version}", f"-p:FileVersion={file_version}",
        ],
        check=True,
    )


def package_linux(version: str, runtime_dir: Path, published: Path | None = None) -> Path:
    if published is None:
        published = ARTIFACTS / "publish-linux-x64"
        publish("linux-x64", version, published)
    stage = ARTIFACTS / "stage-linux-x64"
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    for item in published.iterdir():
        if item.is_file() and item.suffix.lower() not in FORBIDDEN_EXTS:
            shutil.copy2(item, stage / item.name)
    launcher_bin = stage / "CrimsonShiftLauncher"
    if launcher_bin.exists():
        launcher_bin.chmod(0o755)
    stage_common_files(stage, runtime_dir, "linux-x64", version)
    validate_stage(stage)

    release = ROOT / ".artifacts" / "CrimsonShift-Launcher-linux-x86_64.tar.gz"
    release.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(release, "w:gz") as archive:
        for path in sorted(p for p in stage.rglob("*") if p.is_file()):
            rel = path.relative_to(stage).as_posix()
            info = archive.gettarinfo(str(path), arcname=f"CrimsonShift/{rel}")
            is_exec = rel in ("CrimsonShiftLauncher", "bin/crimson_shift")
            info.mode = 0o755 if is_exec else 0o644
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            info.mtime = 1784764800
            with path.open("rb") as stream:
                archive.addfile(info, stream)
    write_sha256_sidecar(release)
    return release


def package_mac(version: str, runtime_dir: Path, published: Path | None = None, runtime: str = "osx-arm64") -> Path:
    if sys.platform != "darwin":
        raise SystemExit("package the macOS launcher on macOS so codesign can sign the bundle")
    suffix, architecture, minimum = MAC_RUNTIMES[runtime]
    if published is None:
        published = ARTIFACTS / f"publish-{runtime}"
        publish(runtime, version, published)
    stage = ARTIFACTS / f"stage-{runtime}"
    if stage.exists():
        shutil.rmtree(stage)
    bundle = stage / "Crimson Shift.app"
    (bundle / "Contents" / "MacOS").mkdir(parents=True)
    (bundle / "Contents" / "Resources").mkdir()
    for item in published.iterdir():
        if item.is_file() and item.suffix.lower() not in FORBIDDEN_EXTS:
            shutil.copy2(item, bundle / "Contents" / "MacOS" / item.name)
    (bundle / "Contents/MacOS/CrimsonShiftLauncher").chmod(0o755)
    stage_common_files(bundle / "Contents" / "Resources", runtime_dir, runtime, version)
    (stage / "portable.txt").write_text("", encoding="utf-8")
    (bundle / "Contents" / "Info.plist").write_text(
        INFO_PLIST.format(version=version.split("-", 1)[0], architecture=architecture, minimum=minimum),
        encoding="utf-8",
    )
    validate_stage(stage)
    subprocess.run(["codesign", "--force", "--deep", "--sign", "-", str(bundle)], check=True)
    release = ROOT / ".artifacts" / f"CrimsonShift-Launcher-{suffix}.zip"
    if release.exists():
        release.unlink()
    subprocess.run(["ditto", "-c", "-k", "--keepParent", str(bundle), str(release)], check=True)
    write_sha256_sidecar(release)
    return release


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--platform", choices=("linux-x64", *MAC_RUNTIMES), required=True)
    parser.add_argument("--runtime-dir", type=Path, required=True)
    parser.add_argument("--version", default="0.1.0")
    parser.add_argument("--published", type=Path)
    args = parser.parse_args()
    runtime_dir = args.runtime_dir.resolve()
    if not runtime_dir.is_dir():
        raise SystemExit(f"runtime directory not found: {runtime_dir}")
    release = (
        package_linux(args.version, runtime_dir, args.published)
        if args.platform == "linux-x64"
        else package_mac(args.version, runtime_dir, args.published, args.platform)
    )
    print(release)
    return 0


if __name__ == "__main__":
    sys.exit(main())
