#!/usr/bin/env python3
"""Interactive Stage 5 Temporal Pose-Coherence & Cockpit-Stability Gate (Slice R1).

Verifies that car chassis poses and the camera move coherently during interactive
(`!lockstep_now`) driving without:
  1. Second-order pose acceleration jitter: max(|Delta^2(car_pos - cam_eye)|) <= 0.03 m/frame
     at speeds > 120 km/h (catches car-only CoherentPoseRing -4 ms desync!).
  2. Cockpit state flip-flopping (`cockpit=1 <-> 0`) without a user camera-cycle input
     (catches camera/car distance threshold oscillation!).
  3. Sudden single-frame visual pops across consecutive `dt=1` burst captures
     (`car_ROI_MAD <= 18.0`, `world_ROI_MAD <= 45.0`, `full_MAD <= 35.0`).

Includes mandatory `--self-test` with negative controls proving every defect fails loudly.
"""

from __future__ import annotations

import argparse
import json
import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image

SCHEMA = "crimson-shift.verify-pose-coherence.v1"

CAR_EXTRACT_RE = re.compile(
    r"FM4 M4 cars extracted \([^\)]*\[0\]='(?P<car>[^']+)'\s+"
    r"pos=\[(?P<x>-?[0-9.]+),(?P<y>-?[0-9.]+),(?P<z>-?[0-9.]+)\]\s+"
    r"slod=(?P<slod>\d+)\s+cockpit=(?P<cockpit>\d+)"
)
BURST_NAME_RE = re.compile(r"(?:^|_)t(?P<idx>\d{2})$", re.IGNORECASE)

DEFAULT_MAX_D2_M = 0.03
DEFAULT_MIN_SPEED_KMH = 120.0
DEFAULT_MAX_FULL_MAD = 35.0
DEFAULT_MAX_CAR_MAD = 18.0
DEFAULT_MAX_WORLD_MAD = 45.0


def _vec3_norm(v: tuple[float, float, float]) -> float:
    return math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])


def check_pose_trace(
    samples: list[dict[str, Any]],
    *,
    max_d2_m: float = DEFAULT_MAX_D2_M,
    min_speed_kmh: float = DEFAULT_MIN_SPEED_KMH,
) -> dict[str, Any]:
    """Evaluate camera-relative car pose coherence & cockpit stability on a pose trace.

    Each sample may contain:
      frame (int), car (str), car_pos ([x,y,z]), cam_eye ([x,y,z]),
      speed_kmh (float, optional), cockpit (0|1, optional), camera_switch (bool, optional).
    """
    failures: list[str] = []
    rel_vecs: list[tuple[int, str, tuple[float, float, float], float]] = []
    cockpit_flips: list[dict[str, Any]] = []

    prev_cockpit: int | None = None
    prev_car = ""
    for i, s in enumerate(samples):
        frame = int(s.get("frame", i))
        car = str(s.get("car", "unknown"))
        cam_switch = bool(s.get("camera_switch", False))
        if "cockpit" in s and s["cockpit"] is not None:
            ck = int(s["cockpit"])
            if prev_cockpit is not None and ck != prev_cockpit and not cam_switch:
                cockpit_flips.append(
                    {"frame": frame, "car": car, "from": prev_cockpit, "to": ck}
                )
            prev_cockpit = ck
            prev_car = car

        if "car_pos" in s and "cam_eye" in s and s["car_pos"] is not None and s["cam_eye"] is not None:
            cp = s["car_pos"]
            ce = s["cam_eye"]
            rel = (float(cp[0]) - float(ce[0]), float(cp[1]) - float(ce[1]), float(cp[2]) - float(ce[2]))
            spd = float(s.get("speed_kmh", 150.0))
            rel_vecs.append((frame, car, rel, spd, cam_switch))

    max_d2 = 0.0
    worst_d2_frame: int | None = None
    worst_d2_car = prev_car or "unknown"
    high_speed_triples = 0
    for i in range(1, len(rel_vecs) - 1):
        f_prev, _, r_prev, _, sw_prev = rel_vecs[i - 1]
        f_cur, car_cur, r_cur, spd_cur, sw_cur = rel_vecs[i]
        f_next, _, r_next, _, sw_next = rel_vecs[i + 1]
        if (f_cur - f_prev) != 1 or (f_next - f_cur) != 1:
            continue
        if sw_prev or sw_cur or sw_next:
            continue
        if spd_cur < min_speed_kmh:
            continue
        high_speed_triples += 1
        d2 = (
            r_next[0] - 2.0 * r_cur[0] + r_prev[0],
            r_next[1] - 2.0 * r_cur[1] + r_prev[1],
            r_next[2] - 2.0 * r_cur[2] + r_prev[2],
        )
        mag = _vec3_norm(d2)
        if mag > max_d2:
            max_d2 = mag
            worst_d2_frame = f_cur
            worst_d2_car = car_cur

    if max_d2 > max_d2_m:
        failures.append(
            f"pose_acceleration_jitter:{worst_d2_car}@frame={worst_d2_frame} "
            f"max_|Delta^2(car_pos-cam_eye)|={max_d2:.4f}m > {max_d2_m:.4f}m"
        )
    if cockpit_flips:
        first = cockpit_flips[0]
        failures.append(
            f"cockpit_flip_flop:{first['car']} count={len(cockpit_flips)} "
            f"first@frame={first['frame']} ({first['from']}->{first['to']})"
        )

    return {
        "samples": len(samples),
        "high_speed_triples": high_speed_triples,
        "max_d2_m": round(max_d2, 5),
        "worst_d2_frame": worst_d2_frame,
        "worst_d2_car": worst_d2_car,
        "cockpit_flip_count": len(cockpit_flips),
        "cockpit_flips": cockpit_flips[:10],
        "failures": failures,
    }


def parse_runtime_log_cockpit_trace(
    log_path: Path,
    camera_switch_frames: set[int] | None = None,
) -> list[dict[str, Any]]:
    """Extract live `FM4 M4 cars extracted` rows (car, pos, cockpit) from runtime.log."""
    out: list[dict[str, Any]] = []
    if not log_path.is_file():
        return out
    cam_sw = camera_switch_frames or set()
    idx = 0
    for line in log_path.read_text(encoding="utf-8", errors="replace").splitlines():
        m = CAR_EXTRACT_RE.search(line)
        if not m:
            continue
        out.append(
            {
                "frame": idx,
                "car": m.group("car"),
                "car_pos": [float(m.group("x")), float(m.group("y")), float(m.group("z"))],
                "cockpit": int(m.group("cockpit")),
                "camera_switch": idx in cam_sw,
            }
        )
        idx += 1
    return out


def check_burst_images(
    image_paths: list[Path],
    *,
    max_full_mad: float = DEFAULT_MAX_FULL_MAD,
    max_car_mad: float = DEFAULT_MAX_CAR_MAD,
    max_world_mad: float = DEFAULT_MAX_WORLD_MAD,
) -> dict[str, Any]:
    """Check consecutive `dt=1` burst frames for camera/car pops and flashes."""
    failures: list[str] = []
    pairs: list[dict[str, Any]] = []
    if len(image_paths) < 2:
        return {"burst_frames": len(image_paths), "pairs": [], "failures": []}

    imgs: list[tuple[str, np.ndarray]] = []
    for p in image_paths:
        arr = np.asarray(
            Image.open(p).convert("RGB").resize((640, 360), Image.Resampling.BILINEAR),
            dtype=np.float32,
        )
        imgs.append((p.name, arr))

    worst_full = 0.0
    worst_car = 0.0
    worst_world = 0.0
    for i in range(1, len(imgs)):
        n0, a0 = imgs[i - 1]
        n1, a1 = imgs[i]
        diff = np.abs(a1 - a0)
        full_mad = float(diff.mean())
        car_mad = float(diff[180:330, 190:450].mean())
        world_mad = float(diff[30:160, 50:590].mean())
        worst_full = max(worst_full, full_mad)
        worst_car = max(worst_car, car_mad)
        worst_world = max(worst_world, world_mad)
        pairs.append(
            {
                "from": n0,
                "to": n1,
                "full_mad": round(full_mad, 2),
                "car_roi_mad": round(car_mad, 2),
                "world_roi_mad": round(world_mad, 2),
            }
        )
        if full_mad > max_full_mad or car_mad > max_car_mad or world_mad > max_world_mad:
            failures.append(
                f"temporal_burst_pop:{n0}->{n1} "
                f"(full_MAD={full_mad:.2f}, car_MAD={car_mad:.2f}, world_MAD={world_mad:.2f})"
            )

    return {
        "burst_frames": len(imgs),
        "worst_full_mad": round(worst_full, 2),
        "worst_car_roi_mad": round(worst_car, 2),
        "worst_world_roi_mad": round(worst_world, 2),
        "pairs": pairs,
        "failures": failures,
    }


def _discover_burst_images(directory: Path) -> list[Path]:
    found: list[tuple[int, Path]] = []
    for ext in ("*.ppm", "*.png"):
        for p in sorted(directory.glob(ext)):
            m = BURST_NAME_RE.search(p.stem)
            if m:
                found.append((int(m.group("idx")), p))
    found.sort(key=lambda x: (x[0], x[1].name))
    return [p for _, p in found]


def check_directory(
    check_dir: Path,
    *,
    pose_trace_path: Path | None = None,
    log_file: Path | None = None,
    max_d2_m: float = DEFAULT_MAX_D2_M,
    max_full_mad: float = DEFAULT_MAX_FULL_MAD,
    max_car_mad: float = DEFAULT_MAX_CAR_MAD,
    max_world_mad: float = DEFAULT_MAX_WORLD_MAD,
) -> dict[str, Any]:
    failures: list[str] = []
    trace_samples: list[dict[str, Any]] = []

    if pose_trace_path and pose_trace_path.is_file():
        raw = json.loads(pose_trace_path.read_text(encoding="utf-8"))
        trace_samples = raw if isinstance(raw, list) else raw.get("samples", [])
    elif (check_dir / "pose_trace.json").is_file():
        raw = json.loads((check_dir / "pose_trace.json").read_text(encoding="utf-8"))
        trace_samples = raw if isinstance(raw, list) else raw.get("samples", [])

    log_candidates = []
    if log_file:
        log_candidates.append(log_file)
    log_candidates.extend(
        [
            check_dir.with_suffix(".state") / "user" / "logs" / "runtime.log",
            check_dir / "runtime.log",
            check_dir / "logs" / "runtime.log",
        ]
    )
    resolved_log = next((p for p in log_candidates if p and p.is_file()), None)
    log_samples = parse_runtime_log_cockpit_trace(resolved_log) if resolved_log else []
    if not trace_samples:
        trace_samples = log_samples

    pose_res = check_pose_trace(trace_samples, max_d2_m=max_d2_m)
    failures.extend(pose_res["failures"])

    burst_imgs = _discover_burst_images(check_dir)
    burst_res = check_burst_images(
        burst_imgs,
        max_full_mad=max_full_mad,
        max_car_mad=max_car_mad,
        max_world_mad=max_world_mad,
    )
    failures.extend(burst_res["failures"])

    if not trace_samples and not burst_imgs:
        failures.append(f"no_pose_or_burst_artifacts_found:{check_dir}")

    return {
        "schema": SCHEMA,
        "ok": len(failures) == 0,
        "check_dir": str(check_dir),
        "log_file": str(resolved_log) if resolved_log else None,
        "pose": pose_res,
        "burst": burst_res,
        "failures": failures,
    }


def _make_synthetic_burst(tmp: Path, inject_pop: bool) -> list[Path]:
    paths: list[Path] = []
    rng = np.random.default_rng(42)
    base = np.zeros((360, 640, 3), dtype=np.uint8)
    base[:180, :, :] = [120, 165, 220]  # sky
    base[180:, :, :] = [70, 72, 75]     # asphalt
    base[200:320, 220:420, :] = [180, 25, 25]  # car
    for i in range(6):
        arr = base.copy()
        # Smooth 1-px road shimmer
        arr[180:, :, :] = np.clip(arr[180:, :, :].astype(np.int16) + int(i), 0, 255).astype(np.uint8)
        if inject_pop and i == 3:
            # Simulate camera popping outside roof / sudden sky flash
            arr[30:160, 50:590, :] = 10
            arr[180:330, 190:450, :] = 230
        p = tmp / f"burst_t{i:02d}.png"
        Image.fromarray(arr, mode="RGB").save(p)
        paths.append(p)
    return paths


def run_self_test() -> int:
    # 1. Clean 30-frame smooth >150 km/h trace (car + camera advance identically)
    clean_samples = []
    for f in range(30):
        z = f * 0.75  # 45 m/s = 162 km/h at 60 Hz
        clean_samples.append(
            {
                "frame": f,
                "car": "FER_F142_10",
                "car_pos": [0.0, 0.5, z],
                "cam_eye": [0.0, 1.3, z - 4.2],
                "speed_kmh": 162.0,
                "cockpit": 0,
            }
        )
    ok_clean = check_pose_trace(clean_samples)
    assert not ok_clean["failures"], f"clean trace must pass: {ok_clean}"
    assert ok_clean["high_speed_triples"] == 28

    # 2. NC1: 4 ms car-only lag oscillation at 162 km/h (0.18 m car-only jump!)
    nc1_samples = [dict(s) for s in clean_samples]
    for f in range(30):
        lag_m = -0.18 if (f % 2 == 1) else 0.0
        nc1_samples[f]["car_pos"] = [0.0, 0.5, nc1_samples[f]["car_pos"][2] + lag_m]
    nc1 = check_pose_trace(nc1_samples)
    assert nc1["failures"] and any("pose_acceleration_jitter:FER_F142_10" in x for x in nc1["failures"]), (
        f"NC1 (4 ms car-only lag) MUST fail naming FER_F142_10: {nc1}"
    )

    # 3. NC2: Cockpit flip-flop without camera switch
    nc2_samples = [dict(s) for s in clean_samples]
    nc2_samples[10]["cockpit"] = 1
    nc2_samples[11]["cockpit"] = 0
    nc2 = check_pose_trace(nc2_samples)
    assert nc2["failures"] and any("cockpit_flip_flop:FER_F142_10" in x for x in nc2["failures"]), (
        f"NC2 (cockpit flip-flop) MUST fail naming FER_F142_10: {nc2}"
    )

    # 4. NC3: Burst image single-frame visual pop
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        clean_dir = tmp / "clean"
        clean_dir.mkdir()
        b_clean = check_burst_images(_make_synthetic_burst(clean_dir, inject_pop=False))
        assert not b_clean["failures"], f"clean burst must pass: {b_clean}"

        pop_dir = tmp / "pop"
        pop_dir.mkdir()
        b_pop = check_burst_images(_make_synthetic_burst(pop_dir, inject_pop=True))
        assert b_pop["failures"] and any("temporal_burst_pop" in x for x in b_pop["failures"]), (
            f"NC3 (burst pop) MUST fail: {b_pop}"
        )

    print("verify-pose-coherence.py --self-test: PASS (clean + 3/3 negative controls)")
    return 0


def run_live_burst(
    repo_root: Path,
    state_root: Path,
    build_dir: Path,
    out_dir: Path,
    timeout: int,
) -> int:
    out_dir.mkdir(parents=True, exist_ok=True)
    scenario = repo_root / "config" / "render-tests" / "parity" / "suite_09_fresh_intro_f458.fm4test"
    cmd = [
        sys.executable,
        str(repo_root / "tools" / "run-fm4-render-test.py"),
        str(scenario),
        "--state-root",
        str(state_root),
        "--build-directory",
        str(build_dir),
        "--output",
        str(out_dir),
        "--timeout",
        str(timeout),
        "--no-performance-gate",
        "--game-argument=--crimson_native_renderer=native",
        "--game-argument=--crimson_native_renderer_quality=4",
        "--game-argument=--crimson_native_renderer_bypass_stage=5",
    ]
    res = subprocess.run(cmd, cwd=str(repo_root))
    report = check_directory(out_dir)
    if res.returncode != 0:
        report["ok"] = False
        report["failures"].append(f"render_test_exit:{res.returncode}")
    (out_dir / "pose_coherence_report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 2


def main() -> int:
    ap = argparse.ArgumentParser(description="Interactive Stage 5 pose-coherence & cockpit stability gate.")
    ap.add_argument("--self-test", action="store_true", help="Run unit + negative-control self-test")
    ap.add_argument("--check-dir", type=Path, help="Analyze an existing capture/run directory")
    ap.add_argument("--pose-trace", type=Path, help="Optional pose_trace.json file")
    ap.add_argument("--log-file", type=Path, help="Optional runtime.log path")
    ap.add_argument("--run", action="store_true", help="Launch live Stage 5 burst test")
    ap.add_argument("--state-root", type=Path, default=Path(".local/seeds/bernese-race"))
    ap.add_argument("--build-dir", type=Path, default=Path("out/build/win-amd64-release"))
    ap.add_argument("--out-dir", type=Path, default=Path(".local/parity-work/pose-coherence"))
    ap.add_argument("--timeout", type=int, default=240)
    ap.add_argument("--max-d2-m", type=float, default=DEFAULT_MAX_D2_M)
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.run:
        return run_live_burst(
            Path(__file__).resolve().parents[1],
            args.state_root,
            args.build_dir,
            args.out_dir,
            args.timeout,
        )
    if args.check_dir:
        rep = check_directory(
            args.check_dir,
            pose_trace_path=args.pose_trace,
            log_file=args.log_file,
            max_d2_m=args.max_d2_m,
        )
        print(json.dumps(rep, indent=2))
        return 0 if rep["ok"] else 2
    ap.print_help()
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
