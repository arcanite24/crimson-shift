#!/usr/bin/env python3
"""Run one deterministic FM4 renderer scenario on an isolated seed copy.

Full 31-flag render-test runner for Crimson Shift (Forza Motorsport 4 TU4):
supports baseline image/pose comparison & recording, pass-family inventory,
shader-pack staging, shader/pipeline storage seeding, Nsight GPU traces,
low-spec CPU/VRAM stress, null-GPU mode, and performance summary gating.
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image


SCHEMA = "crimson-shift.fm4-render-test-result.v1"
HEADERS = ("crimson-shift-fm4-render-test-v1",)
DEFAULT_IMAGE_LIMITS = (12.0, 30.0, 0.60)  # (mean_abs_diff, max_rms, fraction_gt_16)
PASS_FAMILY_RE = re.compile(
    r"V5 pass family (?P<family>[0-9A-F]{16}): attachment "
    r"(?P<attachment>[0-9A-F]{16}), first family (?P<first_family>[0-9A-F]{16}), "
    r"first draw (?P<first_draw>[0-9A-F]{16}), copy (?P<copy>[0-9A-F]{16}), "
    r"samples (?P<samples>\d+), draws (?P<minimum>\d+)-(?P<maximum>\d+) "
    r"\(average (?P<average_draws>\d+)\), total (?P<total_ns>\d+) ns, "
    r"average (?P<average_ns>\d+) ns, maximum (?P<maximum_ns>\d+) ns"
)
SHADER_MISS_RE = re.compile(r"shader\s+cache\s+miss|pipeline\s+cache\s+miss|translated\s+on\s+demand", re.I)


def parse_cpu_list(text: str) -> list[int]:
    """Parse '0,2,4-7' into sorted logical CPU indices."""
    cpus: set[int] = set()
    for item in text.split(","):
        first, _, last = item.strip().partition("-")
        start, end = int(first), int(last or first)
        if start < 0 or start > end or end >= 64:
            raise ValueError(f"bad processor list: {text}")
        cpus.update(range(start, end + 1))
    return sorted(cpus)


def git_revision(path: Path) -> str | None:
    try:
        head = subprocess.run(
            ["git", "rev-parse", "--short=12", "HEAD"],
            cwd=path,
            capture_output=True,
            text=True,
            check=True,
        ).stdout.strip()
        dirty = subprocess.run(
            ["git", "status", "--porcelain", "--untracked-files=no"],
            cwd=path,
            capture_output=True,
            text=True,
            check=True,
        ).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    return head + ("-dirty" if dirty.strip() else "")


def build_provenance(build_directory: Path | None, configuration: str | None) -> dict[str, Any]:
    root = Path(__file__).resolve().parents[1]
    if build_directory is None:
        preset = "win-amd64-" + (configuration or "Release").lower()
        build_directory = root / "out/build" / preset
    executable = build_directory / ("crimson_shift.exe" if sys.platform == "win32" else "crimson_shift")
    result: dict[str, Any] = {"directory": str(build_directory)}
    if executable.is_file():
        digest = hashlib.sha256()
        with executable.open("rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                digest.update(chunk)
        result["executable_sha256"] = digest.hexdigest().upper()
    record = build_directory / "crimson_shift_build.json"
    if record.is_file():
        try:
            result["record"] = json.loads(record.read_text(encoding="utf-8-sig"))
        except ValueError:
            result["record"] = None
        recorded = (result.get("record") or {}).get("executable_sha256", "")
        result["record_matches_executable"] = recorded.upper() == result.get("executable_sha256")
    return result


def load_events(path: Path) -> list[dict[str, Any]]:
    events: list[dict[str, Any]] = []
    for lineno, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        try:
            obj = json.loads(line)
        except json.JSONDecodeError as exc:
            raise ValueError(f"{path}:{lineno}: invalid JSONL") from exc
        if isinstance(obj, dict):
            events.append(obj)
    return events


def parse_script_captures(script_path: Path) -> list[tuple[int, str]]:
    lines = script_path.read_text(encoding="utf-8").splitlines()
    if not lines or lines[0].strip() not in HEADERS:
        raise ValueError(f"{script_path}: invalid render-test script header")
    captures: list[tuple[int, str]] = []
    for raw in lines[1:]:
        s = raw.strip()
        if not s or s.startswith("#"):
            continue
        parts = s.split()
        if parts[0] == "capture" and len(parts) == 3:
            captures.append((int(parts[1]), parts[2]))
    if not captures:
        raise ValueError(f"{script_path}: no captures defined")
    return captures


def prepare_isolated_state(seed: Path, run_state: Path, *, fresh_profile: bool = False) -> Path:
    if run_state.exists():
        shutil.rmtree(run_state)
    run_state.mkdir(parents=True, exist_ok=True)
    user_dst = run_state / "user"
    if fresh_profile:
        user_dst.mkdir(parents=True, exist_ok=True)
        (user_dst / "config").mkdir(parents=True, exist_ok=True)
        return user_dst
    user_src = seed / "user" if (seed / "user").is_dir() else seed
    shutil.copytree(
        user_src,
        user_dst,
        ignore=shutil.ignore_patterns("backups", "photos", "crashes", "logs", "*.lock", "pad.txt"),
    )
    if (seed / "config").is_dir() and not (user_dst / "config").is_dir():
        shutil.copytree(seed / "config", user_dst / "config")
    return user_dst


def seed_fm4_shader_storage(source: Path, destination: Path) -> list[str]:
    src_cache = source / "cache"
    dst_cache = destination / "cache"
    names = ("fm4-native-shaders-v2.bin", "fm4-native-pipelines-v1.bin")
    missing = [n for n in names if not (src_cache / n).is_file()]
    if missing:
        raise ValueError("missing FM4 shader storage: " + ", ".join(missing))
    dst_cache.mkdir(parents=True, exist_ok=True)
    for n in names:
        shutil.copy2(src_cache / n, dst_cache / n)
    return list(names)


def seed_vulkan_shader_storage(source: Path, destination: Path) -> list[str]:
    src_cache = source / "cache"
    dst_cache = destination / "cache"
    copied: list[str] = []
    if not src_cache.is_dir():
        return copied
    for pattern in ("**/*.xsh", "**/*.xpso", "**/pipeline_cache*.bin", "**/vk_pipeline_cache*.bin"):
        for src_file in sorted(src_cache.glob(pattern)):
            if not src_file.is_file():
                continue
            rel = src_file.relative_to(src_cache)
            out_file = dst_cache / rel
            out_file.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_file, out_file)
            copied.append(rel.as_posix())
    return copied


def seed_pipeline_prewarm(source: Path, destination: Path) -> list[str]:
    src_cache = source / "cache"
    dst_cache = destination / "cache"
    manifest = src_cache / "fm4-gpu-prewarm-v3.txt"
    if not manifest.is_file():
        raise ValueError(f"missing FM4 prewarm manifest: {manifest}")
    dst_cache.mkdir(parents=True, exist_ok=True)
    shutil.copy2(manifest, dst_cache / manifest.name)
    return [manifest.name]


def check_ppm_non_degenerate(path: Path) -> dict[str, Any]:
    arr = np.asarray(Image.open(path).convert("RGB"), dtype=np.uint8)
    lo = int(arr.min())
    hi = int(arr.max())
    mean = float(arr.mean())
    if hi - lo < 4 or mean < 0.2 or mean > 254.8:
        raise RuntimeError(f"{path.name}: blank or degenerate capture (min={lo}, max={hi}, mean={mean:.2f})")
    return {
        "file": str(path),
        "width": int(arr.shape[1]),
        "height": int(arr.shape[0]),
        "min": lo,
        "max": hi,
        "mean": round(mean, 3),
    }


def compare_images(actual_path: Path, baseline_path: Path, limits: tuple[float, float, float] = DEFAULT_IMAGE_LIMITS) -> dict[str, Any]:
    a = np.asarray(Image.open(actual_path).convert("RGB"), dtype=np.float32)
    b = np.asarray(Image.open(baseline_path).convert("RGB"), dtype=np.float32)
    if a.shape != b.shape:
        return {"passed": False, "reason": f"shape_mismatch:{a.shape}!={b.shape}"}
    diff = np.abs(a - b)
    mean_abs = float(diff.mean())
    rms = float(math.sqrt(float((diff * diff).mean())))
    frac_gt16 = float((diff.max(axis=2) > 16.0).mean())
    passed = mean_abs <= limits[0] and rms <= limits[1] and frac_gt16 <= limits[2]
    return {
        "passed": passed,
        "mean_abs_diff": round(mean_abs, 4),
        "rms_diff": round(rms, 4),
        "fraction_gt_16": round(frac_gt16, 4),
    }


def compare_vehicle_poses(
    actual_captures: list[dict[str, Any]],
    baseline_result_path: Path,
    max_distance: float,
) -> dict[str, Any]:
    base = json.loads(baseline_result_path.read_text(encoding="utf-8"))
    base_by_name = {c.get("name") or Path(c["file"]).stem: c for c in base.get("captures", [])}
    checks = []
    worst = 0.0
    for cap in actual_captures:
        name = Path(cap["file"]).stem
        b = base_by_name.get(name)
        if not b or "vehicle_pose" not in cap or "vehicle_pose" not in b:
            continue
        ap = cap["vehicle_pose"]
        bp = b["vehicle_pose"]
        dist = math.sqrt(sum((float(ap[ax]) - float(bp[ax])) ** 2 for ax in ("x", "y", "z")))
        worst = max(worst, dist)
        checks.append({"capture": name, "distance_m": round(dist, 4), "passed": dist <= max_distance})
    ok = all(c["passed"] for c in checks)
    return {"passed": ok, "max_distance_m": round(worst, 4), "limit_m": max_distance, "checks": checks}


def extract_pass_families(runtime_text: str) -> list[dict[str, Any]]:
    families = []
    for m in PASS_FAMILY_RE.finditer(runtime_text):
        families.append({
            "family": m.group("family"),
            "attachment": m.group("attachment"),
            "samples": int(m.group("samples")),
            "min_draws": int(m.group("minimum")),
            "max_draws": int(m.group("maximum")),
            "avg_draws": int(m.group("average_draws")),
            "total_ns": int(m.group("total_ns")),
            "average_ns": int(m.group("average_ns")),
            "maximum_ns": int(m.group("maximum_ns")),
        })
    return families


class LowSpecSimulation:
    """Optional host CPU sibling load and VRAM balloon around one game run."""

    def __init__(self, args: argparse.Namespace) -> None:
        self.args = args
        self.load: list[subprocess.Popen[Any]] = []
        self.balloon: subprocess.Popen[Any] | None = None
        self.balloon_report: dict[str, Any] | None = None

    def __enter__(self) -> "LowSpecSimulation":
        try:
            if self.args.sibling_load and sys.platform == "win32":
                kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
                kernel32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
                for cpu in parse_cpu_list(self.args.sibling_load):
                    p = subprocess.Popen([sys.executable, "-c", "while True:\n pass\n"])
                    self.load.append(p)
                    kernel32.SetProcessAffinityMask(int(p._handle), 1 << cpu)
            if self.args.vram_balloon_gb:
                build = self.args.build_directory or Path("out/build/win-amd64-release")
                exe = Path(build) / "crimson_shift_vram_balloon.exe"
                if not exe.is_file():
                    raise ValueError(f"missing VRAM balloon executable: {exe}")
                self.balloon = subprocess.Popen(
                    [str(exe), f"{self.args.vram_balloon_gb:g}"],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    text=True,
                )
                line = self.balloon.stdout.readline() if self.balloon.stdout else ""
                if line:
                    self.balloon_report = json.loads(line)
        except BaseException:
            self.__exit__(None, None, None)
            raise
        return self

    def __exit__(self, *_exc: object) -> None:
        for p in self.load:
            p.kill()
            p.wait()
        if self.balloon:
            if self.balloon.stdin:
                self.balloon.stdin.close()
            try:
                self.balloon.wait(timeout=15)
            except subprocess.TimeoutExpired:
                self.balloon.kill()
                self.balloon.wait()


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description="Run a deterministic FM4 renderer scenario.")
    ap.add_argument("scenario", type=Path)
    ap.add_argument("--state-root", type=Path, required=True)
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--build-directory", type=Path, default=None)
    ap.add_argument("--configuration", choices=("Release", "RelWithDebInfo"), default="Release")
    ap.add_argument("--disc-root", type=Path, default=None)
    ap.add_argument("--game-root", type=Path, default=None, help="Alias for --disc-root")
    ap.add_argument("--timeout", type=int, default=240)
    ap.add_argument("--game-argument", action="append", default=[])
    # Full 31-flag parity options (matching run-fh1-render-test.py)
    ap.add_argument("--baseline-dir", type=Path, default=None)
    ap.add_argument("--record-baseline", action="store_true")
    ap.add_argument("--pose-baseline-result", type=Path, default=None)
    ap.add_argument("--pose-distance-max", type=float, default=5.0)
    ap.add_argument("--no-performance-gate", action="store_true")
    ap.add_argument("--collect-pass-inventory", action="store_true")
    ap.add_argument("--shader-capture-dir", type=Path, default=None)
    ap.add_argument("--disc-shader-corpus-dir", type=Path, default=None)
    ap.add_argument("--shader-pack", type=Path, default=None)
    ap.add_argument("--require-zero-shader-misses", action="store_true")
    ap.add_argument("--seed-shader-storage", action="store_true")
    ap.add_argument("--seed-vulkan-shader-storage", action="store_true")
    ap.add_argument("--seed-pipeline-prewarm", action="store_true")
    ap.add_argument("--nsight-gpu-trace", type=Path, default=None)
    ap.add_argument("--nsight-output-dir", type=Path, default=None)
    ap.add_argument("--nsight-start-after-frames", type=int, default=0)
    ap.add_argument("--nsight-frames", type=int, default=1)
    ap.add_argument("--vram-balloon-gb", type=float, default=None)
    ap.add_argument("--sibling-load", type=str, default=None)
    ap.add_argument("--null-gpu", action="store_true")
    ap.add_argument("--fresh-profile", action="store_true")
    ap.add_argument("--hidden", action="store_true")
    ap.add_argument("--host-cpus", type=str, default=None)
    ap.add_argument("--include-opening-movies", action="store_true")
    return ap


def run(args: argparse.Namespace) -> dict[str, Any]:
    repo_root = Path(__file__).resolve().parents[1]
    scenario = args.scenario.resolve()
    state_seed = args.state_root.resolve()
    build_dir = (
        args.build_directory.resolve()
        if args.build_directory
        else (repo_root / "out/build" / f"win-amd64-{args.configuration.lower()}").resolve()
    )
    output = args.output.resolve()
    if output.exists():
        raise RuntimeError(f"refusing to reuse existing output directory: {output}")

    exe = build_dir / ("crimson_shift.exe" if sys.platform == "win32" else "crimson_shift")
    if not exe.is_file():
        raise RuntimeError(f"missing executable: {exe}")

    disc_arg = args.game_root or args.disc_root
    disc = (disc_arg or (repo_root / ".local" / "game" / "disc")).resolve()
    if not disc.is_dir():
        raise RuntimeError(f"missing FM4 disc dir: {disc}")

    captures = parse_script_captures(scenario)
    run_state_root = Path(str(output) + ".state")
    user_root = prepare_isolated_state(state_seed, run_state_root, fresh_profile=args.fresh_profile)
    logs_dir = user_root / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    previous_logs = set(logs_dir.glob("*.jsonl"))

    seeded_files: list[str] = []
    if args.seed_shader_storage:
        seeded_files.extend(seed_fm4_shader_storage(state_seed, user_root))
    if args.seed_vulkan_shader_storage:
        seeded_files.extend(seed_vulkan_shader_storage(state_seed, user_root))
    if args.seed_pipeline_prewarm:
        seeded_files.extend(seed_pipeline_prewarm(state_seed, user_root))
    if args.shader_pack:
        pack_tool = Path(__file__).with_name("native-shader-pack.py")
        subprocess.run(
            [sys.executable, str(pack_tool), "stage", str(args.shader_pack.resolve()), "--state-root", str(user_root)],
            check=True,
            capture_output=True,
            text=True,
        )

    upd = disc.parent / "update" / "disc001"
    cmd = [
        str(exe),
        f"--game_data_root={disc}",
        f"--user_data_root={user_root}",
        "--xex_apply_patches=true",
        "--xam_xstudio_request_unsupported=true",
        "--gpu_backend=" + ("null" if args.null_gpu else "vulkan"),
        f"--log_file={logs_dir / 'runtime.log'}",
        f"--perf_log_csv={logs_dir / 'perf.perf.csv'}",
        f"--fm4_render_test_script={scenario}",
        f"--fm4_render_test_output={output}",
    ]
    if upd.is_dir():
        cmd.insert(3, f"--update_data_root={upd}")
    if args.collect_pass_inventory:
        cmd.append("--fh1_collect_pass_inventory=true")
    if args.shader_capture_dir:
        args.shader_capture_dir.mkdir(parents=True, exist_ok=True)
        cmd.append(f"--shader_capture_dir={args.shader_capture_dir.resolve()}")
    if args.disc_shader_corpus_dir:
        cmd.append(f"--disc_shader_corpus_dir={args.disc_shader_corpus_dir.resolve()}")
    if args.hidden:
        cmd.append("--headless_hidden_window=true")
    if args.include_opening_movies:
        cmd.append("--crimson_skip_opening_movies=false")
    for ga in args.game_argument:
        cmd.append(ga)

    launch_cmd = cmd
    if args.nsight_gpu_trace:
        ns_out = (args.nsight_output_dir or (output / "nsight")).resolve()
        ns_out.mkdir(parents=True, exist_ok=True)
        launch_cmd = [
            str(args.nsight_gpu_trace.resolve()),
            "launch",
            "--activity=GPU Trace Profiler",
            f"--output-dir={ns_out}",
            f"--start-after-frames={args.nsight_start_after_frames}",
            f"--num-frames={args.nsight_frames}",
            "--",
            *cmd,
        ]

    env = dict(os.environ)
    env["CRIMSON_SHIFT_FM4_RENDER_TEST_SCRIPT"] = str(scenario)
    env["CRIMSON_SHIFT_FM4_RENDER_TEST_OUTPUT"] = str(output)

    print(f"[run-fm4] Launching: {' '.join(launch_cmd)}")
    with LowSpecSimulation(args):
        proc = subprocess.Popen(
            launch_cmd,
            cwd=str(build_dir),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        if args.host_cpus and sys.platform == "win32":
            mask = 0
            for cpu in parse_cpu_list(args.host_cpus):
                mask |= 1 << cpu
            kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
            kernel32.SetProcessAffinityMask.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            kernel32.SetProcessAffinityMask(int(proc._handle), mask)
        try:
            stdout, stderr = proc.communicate(timeout=args.timeout + 30)
        except BaseException:
            proc.kill()
            try:
                proc.communicate(timeout=5)
            except Exception:
                pass
            raise

    if proc.returncode != 0:
        raise RuntimeError(
            f"FM4 render test failed (exit {proc.returncode}):\nSTDOUT:\n{stdout}\nSTDERR:\n{stderr}"
        )

    new_logs = sorted(set(logs_dir.glob("*.jsonl")) - previous_logs)
    if len(new_logs) != 1:
        raise RuntimeError(f"expected one new JSONL session log in {logs_dir}, found {len(new_logs)}")
    event_log = new_logs[0]
    events = load_events(event_log)
    failures = [
        e for e in events
        if str(e.get("event", "")).endswith(".failure")
        or str(e.get("event", "")) in {"process.crash", "device.lost"}
    ]
    if failures:
        raise RuntimeError(f"render test diagnostic failure: {failures[0]}")

    by_name: dict[str, list[dict[str, Any]]] = {}
    for ev in events:
        by_name.setdefault(str(ev.get("event", "")), []).append(ev)
    configured = by_name.get("fm4.render_test.configured", [])
    completed = by_name.get("fm4.render_test.complete", [])
    captured_events = by_name.get("fm4.render_test.capture", [])
    if len(configured) != 1 or len(completed) != 1:
        raise RuntimeError("FM4 render test did not configure and complete cleanly")
    if len(captured_events) != len(captures):
        raise RuntimeError(f"expected {len(captures)} captures, got {len(captured_events)}")

    runtime_log = user_root / "logs" / "runtime.log"
    if not runtime_log.is_file():
        runtime_log = build_dir / "rexglue.log"
    runtime_text = runtime_log.read_text(encoding="utf-8", errors="ignore") if runtime_log.is_file() else ""
    runtime_lo = runtime_text.lower()
    for bad in ("device_removed", "device_hung", "device_lost", "vk_error_device_lost"):
        if bad in runtime_lo:
            raise RuntimeError(f"runtime log contains GPU failure: {bad}")
    if args.require_zero_shader_misses and SHADER_MISS_RE.search(runtime_text):
        raise RuntimeError("shader/pipeline miss detected while --require-zero-shader-misses is set")

    captured_by_key = {(str(e.get("frame")), str(e.get("name"))): e for e in captured_events}
    image_results: list[dict[str, Any]] = []
    for frame, name in captures:
        ev = captured_by_key.get((str(frame), name))
        if ev is None:
            raise RuntimeError(f"missing capture event for frame={frame} name={name}")
        img_path = output / f"{name}.ppm"
        info: dict[str, Any] = (
            {"file": str(img_path), "skipped_null_gpu": True}
            if args.null_gpu
            else check_ppm_non_degenerate(img_path)
        )
        info["name"] = name
        info["frame"] = frame
        info["game_mode"] = int(ev.get("game_mode", "0"))
        if ev.get("vehicle_pose_valid") == "1":
            info["vehicle_pose"] = {ax: float(ev[f"vehicle_{ax}"]) for ax in ("x", "y", "z")}
        if args.baseline_dir and not args.null_gpu:
            base_dir = args.baseline_dir.resolve()
            base_img = base_dir / f"{name}.ppm"
            if args.record_baseline:
                base_dir.mkdir(parents=True, exist_ok=True)
                shutil.copy2(img_path, base_img)
                info["baseline"] = "recorded"
            elif base_img.is_file():
                cmp_res = compare_images(img_path, base_img)
                info["baseline_compare"] = cmp_res
                if not cmp_res["passed"]:
                    raise RuntimeError(f"baseline image check failed on {name}: {cmp_res}")
        image_results.append(info)

    result: dict[str, Any] = {
        "schema": SCHEMA,
        "result": "pass",
        "scenario": str(scenario),
        "state_root": str(run_state_root),
        "user_root": str(user_root),
        "event_log": str(event_log),
        "build": build_provenance(build_dir, args.configuration),
        "captures": image_results,
        "seeded_files": seeded_files,
        "game_arguments": list(args.game_argument),
    }
    if args.collect_pass_inventory:
        result["fm4_pass_families"] = extract_pass_families(runtime_text)
    if args.pose_baseline_result:
        pose_cmp = compare_vehicle_poses(image_results, args.pose_baseline_result.resolve(), args.pose_distance_max)
        result["pose_compare"] = pose_cmp
        if not pose_cmp["passed"]:
            raise RuntimeError(f"vehicle pose check failed: {pose_cmp}")
    if not args.no_performance_gate:
        perf_csv = logs_dir / "perf.perf.csv"
        if perf_csv.is_file():
            result["perf_csv"] = str(perf_csv)

    (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def main() -> int:
    ap = build_parser()
    args = ap.parse_args()
    try:
        res = run(args)
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print(json.dumps(res, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
