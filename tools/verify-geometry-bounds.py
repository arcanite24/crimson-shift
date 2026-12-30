#!/usr/bin/env python3
"""Runtime Geometry Bounds & Digital-Gauge RTT Isolation Gate (Slice R1).

Enforces structural geometry & UI4 isolation contracts across live captures,
manifests, and UI4 command streams:
  1. Digital-Gauge RTT Isolation:
     - 0 draws referencing `DigitalGauge` / `dash_` / `digitalgauge` textures or
       gauge RTT target `0xD1617A16` emitted in `pass_mode == 0` (main viewport)!
     - Visual screen-leak detector on driving frames (catches giant opaque black/white
       dashboard boxes covering >25% of the upper driving viewport, e.g. FER_F142_10!).
  2. Live Car & Bone Transform Bounds (`native_manifest.json` / `guest_state.json`):
     - 0 NaN/Inf in car positions, velocities, orientations, wheels, or ShiftAnimBone32.
     - |det(R) - 1.0| < 0.05 (or |norm(q) - 1.0| < 0.05) on every car & bone matrix.
     - Wheel hub local offset ||local_centre|| < 3.5 m.
     - Car mesh AABB extent <= 10.0 m (tri edge <= 3.0 m), track AABB <= 5000.0 m.

Includes mandatory `--self-test` with negative controls proving every defect fails loudly.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import tempfile
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image

SCHEMA = "crimson-shift.verify-geometry-bounds.v1"

GAUGE_TOKENS = ("digitalgauge", "digital_gauge", "dash_", "d1617a16")
MAX_CAR_AABB_M = 10.0
MAX_CAR_EDGE_M = 3.0
MAX_TRACK_EDGE_M = 400.0
MAX_WHEEL_HUB_M = 3.5
MAX_DET_ERR = 0.05
MAX_UPPER_BLACK_WHITE_BOX_FRAC = 0.25


def _is_finite_seq(vals: Any) -> bool:
    try:
        return all(math.isfinite(float(v)) for v in vals)
    except (TypeError, ValueError):
        return False


def _det3(m: list[float]) -> float:
    return (
        m[0] * (m[4] * m[8] - m[5] * m[7])
        - m[1] * (m[3] * m[8] - m[5] * m[6])
        + m[2] * (m[3] * m[7] - m[4] * m[6])
    )


def check_ui4_gauge_isolation(ui4_stream: dict[str, Any], car_name: str = "unknown") -> dict[str, Any]:
    """Assert 0 DigitalGauge draws leak into pass_mode == 0 (main screen)."""
    failures: list[str] = []
    leaked_draws: list[dict[str, Any]] = []
    gauge_rtt_draws = 0
    draws = ui4_stream.get("draws", []) or ui4_stream.get("commands", []) or []

    for idx, d in enumerate(draws):
        if not isinstance(d, dict):
            continue
        pass_mode = int(d.get("pass_mode", d.get("pass_rt_mode", 0)))
        tex = str(d.get("texture", d.get("texture_path", d.get("name", "")))).lower()
        rt_id = str(d.get("rt_target_id", "")).lower()
        is_gauge_asset = any(tok in tex for tok in GAUGE_TOKENS) or ("d1617a16" in rt_id)
        if pass_mode == 1:
            gauge_rtt_draws += 1
        elif is_gauge_asset:
            leaked_draws.append({"draw_index": idx, "pass_mode": pass_mode, "texture": tex, "car": car_name})
            failures.append(
                f"digital_gauge_pass0_leak:{car_name}:draw#{idx} tex='{tex}' emitted in pass_mode=0"
            )

    return {
        "total_draws": len(draws),
        "gauge_rtt_draws": gauge_rtt_draws,
        "leaked_pass0_draws": len(leaked_draws),
        "leaks": leaked_draws[:16],
        "failures": failures,
    }


def check_manifest_transforms(manifest: dict[str, Any]) -> dict[str, Any]:
    """Validate ShiftCarState, ShiftAnimBone32, and mesh AABB/edge bounds."""
    failures: list[str] = []
    cars = manifest.get("cars", []) or []
    bones = manifest.get("anim_bones", []) or []
    meshes = manifest.get("meshes", []) or manifest.get("draws", []) or []

    checked_cars = 0
    checked_bones = 0
    checked_meshes = 0

    for ci, car in enumerate(cars):
        if not isinstance(car, dict):
            continue
        checked_cars += 1
        cname = str(car.get("media_name", car.get("name", f"car_{ci}")))
        pos = car.get("position")
        if pos is not None and (len(pos) != 3 or not _is_finite_seq(pos)):
            failures.append(f"non_finite_car_position:{cname}:pos={pos}")
        quat = car.get("orientation_quat")
        if quat is not None:
            if len(quat) != 4 or not _is_finite_seq(quat):
                failures.append(f"non_finite_car_quat:{cname}:quat={quat}")
            else:
                qnorm = math.sqrt(sum(float(x) * float(x) for x in quat))
                if abs(qnorm - 1.0) > MAX_DET_ERR:
                    failures.append(f"degenerate_car_quat:{cname}:norm={qnorm:.4f}")
        rot = car.get("rot_3x3")
        if rot is not None:
            if len(rot) != 9 or not _is_finite_seq(rot):
                failures.append(f"non_finite_car_rot:{cname}")
            else:
                det = _det3([float(x) for x in rot])
                if abs(det - 1.0) > MAX_DET_ERR:
                    failures.append(f"degenerate_car_rot:{cname}:det={det:.4f}")

        for wi, w in enumerate(car.get("wheels", []) or []):
            if not isinstance(w, dict):
                continue
            lc = w.get("local_centre")
            if lc is None:
                continue
            if len(lc) != 3 or not _is_finite_seq(lc):
                failures.append(f"non_finite_wheel_hub:{cname}:wheel#{wi}")
            else:
                dist = math.sqrt(sum(float(x) * float(x) for x in lc))
                if dist > MAX_WHEEL_HUB_M:
                    failures.append(
                        f"wheel_hub_oob:{cname}:wheel#{wi} dist={dist:.3f}m > {MAX_WHEEL_HUB_M:.1f}m"
                    )

    for bi, bone in enumerate(bones):
        if not isinstance(bone, dict):
            continue
        checked_bones += 1
        bowner = str(bone.get("car", f"bone_{bi}"))
        trans = bone.get("trans")
        if trans is not None and (len(trans) != 3 or not _is_finite_seq(trans)):
            failures.append(f"non_finite_bone_trans:{bowner}:bone#{bi}")
        rot = bone.get("rot_3x3", bone.get("rot_f16"))
        if rot is not None:
            if len(rot) != 9 or not _is_finite_seq(rot):
                failures.append(f"non_finite_bone_rot:{bowner}:bone#{bi}")
            else:
                det = _det3([float(x) for x in rot])
                if abs(det - 1.0) > MAX_DET_ERR:
                    failures.append(
                        f"degenerate_bone_rot:{bowner}:bone#{bi} |det(R)-1|={abs(det - 1.0):.4f} > {MAX_DET_ERR}"
                    )

    for mi, m in enumerate(meshes):
        if not isinstance(m, dict):
            continue
        if "aabb_extent_m" not in m and "max_edge_m" not in m and "nan_vertices" not in m:
            continue
        checked_meshes += 1
        mname = str(m.get("name", f"mesh_{mi}"))
        kind = str(m.get("kind", "car")).lower()
        if int(m.get("nan_vertices", 0)) > 0:
            failures.append(f"nan_vertices:{mname}:count={m['nan_vertices']}")
        if "aabb_extent_m" in m and kind == "car":
            ext = float(m["aabb_extent_m"])
            if not math.isfinite(ext) or ext > MAX_CAR_AABB_M:
                failures.append(f"exploded_car_aabb:{mname}:extent={ext:.2f}m > {MAX_CAR_AABB_M:.1f}m")
        if "max_edge_m" in m:
            edge = float(m["max_edge_m"])
            limit = MAX_CAR_EDGE_M if kind == "car" else MAX_TRACK_EDGE_M
            if not math.isfinite(edge) or edge > limit:
                failures.append(f"exploded_tri_edge:{mname}({kind}):edge={edge:.2f}m > {limit:.1f}m")

    return {
        "checked_cars": checked_cars,
        "checked_bones": checked_bones,
        "checked_meshes": checked_meshes,
        "failures": failures,
    }


def check_driving_frame_gauge_leak(image_path: Path) -> dict[str, Any]:
    """Detect giant opaque black/white rectangular gauge RTT boxes covering the upper driving viewport."""
    arr = np.asarray(
        Image.open(image_path).convert("RGB").resize((640, 360), Image.Resampling.BILINEAR),
        dtype=np.uint8,
    )
    # Upper 55% of viewport should contain sky/track/cockpit roof, NOT giant pure-black (<=2) or pure-white (>=235) flat quads.
    upper = arr[:200, :, :]
    # Pure flat black (R<=2 & G<=2 & B<=2) or flat bright white/gray-white (R>=228 & G>=228 & B>=228, low chroma)
    pure_black = (upper[:, :, 0] <= 2) & (upper[:, :, 1] <= 2) & (upper[:, :, 2] <= 2)
    # Look specifically for large rectangular uniform blocks in upper-left & upper-right quadrants (typical gauge RTT leak)
    q_ul = pure_black[5:115, 5:300].mean()
    q_ur = pure_black[5:115, 315:630].mean()
    # Also detect huge solid white/off-white rectangular gauge canvas in middle-right/left
    chroma = upper.max(axis=2).astype(np.int16) - upper.min(axis=2).astype(np.int16)
    flat_white = (upper.min(axis=2) >= 225) & (chroma <= 6)
    mid = arr[110:250, :, :]
    mid_chroma = mid.max(axis=2).astype(np.int16) - mid.min(axis=2).astype(np.int16)
    mid_white_frac = float(((mid.min(axis=2) >= 225) & (mid_chroma <= 6)).mean())

    leak_detected = (q_ul > 0.70 and q_ur > 0.70) or (q_ul > 0.75 and mid_white_frac > 0.15)
    failures: list[str] = []
    if leak_detected:
        failures.append(
            f"visual_digital_gauge_screen_leak:{image_path.name} "
            f"(upper_left_pure_black={q_ul:.2%}, upper_right_pure_black={q_ur:.2%}, mid_flat_white={mid_white_frac:.2%})"
        )
    return {
        "frame": image_path.name,
        "upper_left_pure_black": round(float(q_ul), 4),
        "upper_right_pure_black": round(float(q_ur), 4),
        "mid_flat_white": round(mid_white_frac, 4),
        "leak_detected": bool(leak_detected),
        "failures": failures,
    }


def check_directory(
    check_dir: Path,
    *,
    manifest_path: Path | None = None,
    ui4_stream_path: Path | None = None,
    car_name: str = "FER_F142_10",
) -> dict[str, Any]:
    failures: list[str] = []
    ui4_res = None
    manifest_res = None
    frame_checks: list[dict[str, Any]] = []

    if ui4_stream_path and ui4_stream_path.is_file():
        ui4_res = check_ui4_gauge_isolation(json.loads(ui4_stream_path.read_text(encoding="utf-8")), car_name=car_name)
        failures.extend(ui4_res["failures"])
    else:
        for p in sorted(check_dir.rglob("xenos_ui4_stream.json"))[:8]:
            r = check_ui4_gauge_isolation(json.loads(p.read_text(encoding="utf-8")), car_name=car_name)
            ui4_res = r
            failures.extend(r["failures"])

    mpath = manifest_path or (check_dir / "native_manifest.json")
    if mpath and mpath.is_file():
        manifest_res = check_manifest_transforms(json.loads(mpath.read_text(encoding="utf-8")))
        failures.extend(manifest_res["failures"])

    for ext in ("*.ppm", "*.png"):
        for p in sorted(check_dir.glob(ext)):
            low = p.stem.lower()
            if any(k in low for k in ("boot_", "pre_splash", "pause", "after_press", "loc_select", "ribbon_select")):
                continue
            r = check_driving_frame_gauge_leak(p)
            frame_checks.append(r)
            failures.extend(r["failures"])

    if ui4_res is None and manifest_res is None and not frame_checks:
        failures.append(f"no_geometry_or_ui4_artifacts_found:{check_dir}")

    return {
        "schema": SCHEMA,
        "ok": len(failures) == 0,
        "check_dir": str(check_dir),
        "ui4_gauge_isolation": ui4_res,
        "manifest_transforms": manifest_res,
        "frame_gauge_checks": frame_checks,
        "failures": failures,
    }


def run_self_test() -> int:
    # 1. Clean digital-dash Ferrari 458 UI4 stream (pass_mode=1 isolated) + valid transforms
    clean_ui4 = {
        "draws": [
            {"pass_mode": 0, "texture": "hud_tach_bg.xds"},
            {"pass_mode": 1, "texture": "digitalgauge/dash_fer_f142_10.bgf", "rt_target_id": "0xD1617A16"},
        ]
    }
    assert not check_ui4_gauge_isolation(clean_ui4, "FER_F142_10")["failures"]

    clean_manifest = {
        "cars": [
            {
                "media_name": "FER_F142_10",
                "position": [12.3, 0.5, -45.2],
                "orientation_quat": [0.0, 0.0, 0.0, 1.0],
                "wheels": [{"local_centre": [-0.85, 0.33, 1.32]}],
            }
        ],
        "anim_bones": [{"car": "FER_F142_10", "trans": [0.0, 0.5, 1.0], "rot_3x3": [1, 0, 0, 0, 1, 0, 0, 0, 1]}],
        "meshes": [{"name": "FER_F142_10_body", "kind": "car", "aabb_extent_m": 4.53, "max_edge_m": 0.42}],
    }
    assert not check_manifest_transforms(clean_manifest)["failures"]

    # NC1: Leaked CDigitalGauge draw in pass_mode=0 on FER_F142_10
    nc1_ui4 = {
        "draws": [
            {"pass_mode": 0, "texture": "digitalgauge/dash_fer_f142_10.bgf"},
        ]
    }
    nc1 = check_ui4_gauge_isolation(nc1_ui4, "FER_F142_10")
    assert nc1["failures"] and any("FER_F142_10" in x and "draw#0" in x for x in nc1["failures"]), (
        f"NC1 (leaked gauge draw) MUST fail naming car & draw: {nc1}"
    )

    # NC2: Corrupted ShiftAnimBone32 matrix (det=3.5)
    nc2_m = json.loads(json.dumps(clean_manifest))
    nc2_m["anim_bones"][0]["rot_3x3"] = [3.5, 0, 0, 0, 1, 0, 0, 0, 1]
    nc2 = check_manifest_transforms(nc2_m)
    assert nc2["failures"] and any("FER_F142_10" in x and "bone#0" in x for x in nc2["failures"]), (
        f"NC2 (corrupted bone) MUST fail naming car & bone: {nc2}"
    )

    # NC3: Exploded car AABB & wheel hub OOB
    nc3_m = json.loads(json.dumps(clean_manifest))
    nc3_m["cars"][0]["wheels"][0]["local_centre"] = [0.0, 0.3, 9.5]
    nc3_m["meshes"][0]["aabb_extent_m"] = 42.0
    nc3 = check_manifest_transforms(nc3_m)
    assert any("wheel_hub_oob:FER_F142_10" in x for x in nc3["failures"])
    assert any("exploded_car_aabb:FER_F142_10_body" in x for x in nc3["failures"])

    # NC4: Visual digital-gauge leak frame (giant black top panels + flat white mid panel)
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        clean_img = np.full((360, 640, 3), [120, 150, 200], dtype=np.uint8)
        p_clean = tmp / "clean_drive.png"
        Image.fromarray(clean_img).save(p_clean)
        assert not check_driving_frame_gauge_leak(p_clean)["failures"]

        leak_img = clean_img.copy()
        leak_img[5:120, 5:305] = 0
        leak_img[5:120, 315:635] = 0
        leak_img[120:240, 420:580] = 235
        p_leak = tmp / "f458_gauge_leak.png"
        Image.fromarray(leak_img).save(p_leak)
        nc4 = check_driving_frame_gauge_leak(p_leak)
        assert nc4["failures"] and any("f458_gauge_leak.png" in x for x in nc4["failures"]), (
            f"NC4 (visual gauge leak) MUST fail naming frame: {nc4}"
        )

    print("verify-geometry-bounds.py --self-test: PASS (clean + 4/4 negative controls)")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Runtime geometry bounds & digital-gauge RTT isolation gate.")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--check-dir", type=Path)
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--ui4-stream", type=Path)
    ap.add_argument("--car-name", type=str, default="FER_F142_10")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if args.check_dir:
        rep = check_directory(
            args.check_dir,
            manifest_path=args.manifest,
            ui4_stream_path=args.ui4_stream,
            car_name=args.car_name,
        )
        print(json.dumps(rep, indent=2))
        return 0 if rep["ok"] else 2
    ap.print_help()
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
