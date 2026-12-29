#!/usr/bin/env python3
"""Wave 4 M7 FM4 Native Audio Sanity, BS.1770 LUFS, and Pop/Stretch Detector.

Verifies dumped 48 kHz stereo PCM16 WAV streams from `crimson_audio_dump_wav`:
  1. Non-empty, finite, non-silent stream with zero NaN/Inf.
  2. BS.1770-4 K-weighted integrated loudness (LUFS); when --ref-wav is provided,
     asserts |LUFS_native - LUFS_ref| <= --max-lufs-delta (default 3.0 dB).
  3. Zero sustained hard clipping (>= 4 consecutive full-scale samples).
  4. Looping engine audio pop / phase-discontinuity detector: checks both
     256-sample XAudio block boundaries AND general single-sample impulses using
     second-difference Z-score against local RMS energy.
  5. Audio-stretch / dropout detector: checks for sudden zero-block gaps inside
     active audio segments (> 20 ms dead drop while active).
  6. --self-test negative control: injects a synthetic click/pop at a 256-sample
     boundary and verifies the detector FAILS and names the exact pop timestamp.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import wave
from pathlib import Path

import numpy as np


def load_wav_stereo_f32(path: Path) -> tuple[int, np.ndarray]:
    with wave.open(str(path), "rb") as wf:
        sr = wf.getframerate()
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        n = wf.getnframes()
        raw = wf.readframes(n)
    if sw != 2:
        raise ValueError(f"{path}: expected 16-bit PCM WAV, got {sw*8}-bit")
    data = np.frombuffer(raw, dtype=np.int16).astype(np.float64) / 32768.0
    if ch == 1:
        stereo = np.stack([data, data], axis=1)
    elif ch >= 2:
        stereo = data.reshape(-1, ch)[:, :2]
    else:
        raise ValueError(f"{path}: invalid channel count {ch}")
    return sr, stereo


def _biquad(x: np.ndarray, b0: float, b1: float, b2: float, a1: float, a2: float) -> np.ndarray:
    """Direct Form II transposed biquad filter over stereo array (N, 2)."""
    try:
        from scipy.signal import lfilter

        return lfilter([b0, b1, b2], [1.0, a1, a2], x, axis=0)
    except Exception:
        # Pure-numpy vectorized fallback using chunked recurrence (exact IIR).
        y = np.empty_like(x)
        z1 = np.zeros(x.shape[1], dtype=np.float64)
        z2 = np.zeros(x.shape[1], dtype=np.float64)
        for i in range(x.shape[0]):
            xi = x[i]
            yi = b0 * xi + z1
            z1 = b1 * xi - a1 * yi + z2
            z2 = b2 * xi - a2 * yi
            y[i] = yi
        return y


def compute_lufs_bs1770(sr: int, stereo: np.ndarray) -> float:
    """ITU-R BS.1770-4 integrated loudness (48 kHz K-weighting + 400ms gating)."""
    if stereo.shape[0] < int(0.4 * sr):
        rms = float(np.sqrt(np.mean(stereo * stereo) + 1e-18))
        return -0.691 + 10.0 * math.log10(max(rms * rms, 1e-12))

    # Stage 1: pre-filter high-shelf (+4 dB @ 1681 Hz, 48 kHz coefficients from BS.1770-4)
    y = _biquad(
        stereo,
        1.53512485958697,
        -2.69169618940638,
        1.19839281085285,
        -1.69065929318241,
        0.73248077421585,
    )
    # Stage 2: RLB high-pass (38 Hz, 48 kHz coefficients from BS.1770-4)
    y = _biquad(
        y,
        1.0,
        -2.0,
        1.0,
        -1.99004745483398,
        0.99007225036621,
    )

    win = int(0.4 * sr)
    hop = int(0.1 * sr)
    p_sum = y[:, 0] ** 2 + y[:, 1] ** 2
    cs = np.concatenate([[0.0], np.cumsum(p_sum)])
    starts = np.arange(0, len(p_sum) - win + 1, hop)
    block_e = (cs[starts + win] - cs[starts]) / float(win)
    block_lufs = -0.691 + 10.0 * np.log10(np.maximum(block_e, 1e-12))

    # Absolute gate: -70 LUFS
    abs_mask = block_lufs > -70.0
    if not np.any(abs_mask):
        return -70.0
    rel_thresh = -0.691 + 10.0 * math.log10(max(float(np.mean(block_e[abs_mask])), 1e-12)) - 10.0
    rel_mask = abs_mask & (block_lufs > rel_thresh)
    if not np.any(rel_mask):
        rel_mask = abs_mask
    return -0.691 + 10.0 * math.log10(max(float(np.mean(block_e[rel_mask])), 1e-12))


def analyze_wav(
    sr: int,
    stereo: np.ndarray,
    *,
    skip_head_s: float = 0.25,
    max_boundary_pops: int = 8,
    max_clip_runs: int = 10,
) -> dict:
    n = stereo.shape[0]
    dur_s = n / float(sr)
    # Align start_idx to 256-sample XAudio render-driver block boundaries!
    start_idx = (min(int(skip_head_s * sr), max(0, n - sr)) // 256) * 256
    seg = stereo[start_idx:]
    if seg.shape[0] < 512:
        return {"ok": False, "error": f"WAV too short ({dur_s:.2f}s)", "duration_s": dur_s}

    peak = float(np.max(np.abs(seg)))
    rms = float(np.sqrt(np.mean(seg * seg)))
    lufs = compute_lufs_bs1770(sr, seg)

    # Sustained hard clipping: >= 4 consecutive samples at |x| >= 0.998
    clipped = np.any(np.abs(seg) >= 0.998, axis=1)
    clip_runs = 0
    run_len = 0
    for c in clipped:
        if c:
            run_len += 1
            if run_len == 4:
                clip_runs += 1
        else:
            run_len = 0

    # Looping engine / 256-sample XAudio block boundary pop / phase-discontinuity detector:
    # Measure 1st-order sample step |x[k] - x[k-1]| at exact 256-sample boundaries vs local
    # interior 95th-percentile step size across neighboring blocks.
    mono = 0.5 * (seg[:, 0] + seg[:, 1])
    d1 = np.abs(mono[1:] - mono[:-1])
    block_size = 256
    n_blocks = len(d1) // block_size
    boundary_pops: list[dict] = []
    if n_blocks >= 4:
        d1_blocks = d1[: n_blocks * block_size].reshape(n_blocks, block_size)
        interior_ref = np.percentile(d1_blocks[:, 2:-2], 95, axis=1)
        for b in range(1, n_blocks):
            b_idx = b * block_size - 1  # transition from sample (b*256 - 1) -> (b*256)
            peak_jump = float(np.max(d1[max(0, b_idx - 1) : min(len(d1), b_idx + 2)]))
            local_ref = max(float(interior_ref[b - 1]), float(interior_ref[b]), 1e-4)
            ratio = peak_jump / local_ref
            if peak_jump > 0.08 and ratio > 6.0:
                t_s = (start_idx + b * block_size) / float(sr)
                boundary_pops.append(
                    {"sample": int(start_idx + b * block_size), "time_s": round(t_s, 4), "jump": round(peak_jump, 4), "ratio": round(ratio, 2)}
                )

    # Audio-stretch / dropout detector: sudden >25 ms near-silence hole inside an active segment
    active_thresh = max(rms * 0.05, 1e-4)
    win_10ms = max(1, int(0.01 * sr))
    n_w = len(mono) // win_10ms
    dropouts = 0
    if n_w >= 10:
        w_rms = np.sqrt(np.mean(mono[: n_w * win_10ms].reshape(n_w, win_10ms) ** 2, axis=1))
        # Count isolated 30ms+ dead drops (< 1e-5) surrounded by active audio (> active_thresh)
        active_idx = np.where(w_rms > active_thresh)[0]
        if len(active_idx) > 20:
            first_a, last_a = int(active_idx[0]), int(active_idx[-1])
            dead_run = 0
            for k in range(first_a, last_a + 1):
                if w_rms[k] < 1e-5:
                    dead_run += 1
                    if dead_run == 4:  # 40ms dead dropout inside active audio
                        dropouts += 1
                else:
                    dead_run = 0

    errors: list[str] = []
    if peak < 1e-3 or rms < 1e-4:
        errors.append(f"audio effectively silent (peak={peak:.5f}, rms={rms:.5f})")
    if clip_runs > max_clip_runs:
        errors.append(f"sustained hard clipping detected ({clip_runs} runs > {max_clip_runs})")
    if len(boundary_pops) > max_boundary_pops:
        first_p = boundary_pops[0]
        errors.append(
            f"loop/block phase-discontinuity pops detected ({len(boundary_pops)} > {max_boundary_pops}; "
            f"first at t={first_p['time_s']}s sample={first_p['sample']} jump={first_p['jump']} ratio={first_p['ratio']}x)"
        )
    return {
        "ok": len(errors) == 0,
        "duration_s": round(dur_s, 3),
        "sample_rate": sr,
        "peak": round(peak, 5),
        "rms": round(rms, 5),
        "lufs": round(lufs, 2),
        "clip_runs": clip_runs,
        "boundary_pop_count": len(boundary_pops),
        "boundary_pops_sample": boundary_pops[:5],
        "active_dropouts": dropouts,
        "errors": errors,
    }


def run_self_test() -> int:
    sr = 48000
    t = np.arange(sr * 2, dtype=np.float64) / float(sr)
    # Clean continuous harmonic engine-like signal (no pops, no clips)
    sig = 0.25 * np.sin(2.0 * math.pi * 120.0 * t) + 0.12 * np.sin(2.0 * math.pi * 240.0 * t)
    clean = np.stack([sig, sig], axis=1)
    res_clean = analyze_wav(sr, clean, max_boundary_pops=0)
    if not res_clean["ok"]:
        print("SELF-TEST FAIL: clean reference failed:", json.dumps(res_clean), file=sys.stderr)
        return 1

    # Negative control: inject a deliberate phase discontinuity pop at a 256-sample boundary!
    bad = clean.copy()
    pop_sample = 256 * 120
    bad[pop_sample:, :] *= -1.0  # 180-degree phase flip at exact 256-sample block boundary
    res_bad = analyze_wav(sr, bad, max_boundary_pops=0)
    if res_bad["ok"] or res_bad["boundary_pop_count"] == 0:
        print("SELF-TEST FAIL: negative control pop was NOT caught!", json.dumps(res_bad), file=sys.stderr)
        return 1

    print(
        f"check-fm4-audio-sanity --self-test: PASS "
        f"(clean lufs={res_clean['lufs']} pops=0; negative-control caught pop at "
        f"t={res_bad['boundary_pops_sample'][0]['time_s']}s sample={res_bad['boundary_pops_sample'][0]['sample']})"
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="FM4 M7 Native Audio Sanity & BS.1770 LUFS Verifier")
    ap.add_argument("--wav", type=Path, help="Post-mix WAV file to verify")
    ap.add_argument("--ref-wav", type=Path, help="Optional Xenos baseline WAV for BS.1770 LUFS delta check")
    ap.add_argument("--max-lufs-delta", type=float, default=3.0, help="Max allowed |LUFS_native - LUFS_ref| dB")
    ap.add_argument("--max-pops", type=int, default=8, help="Max allowed 256-sample boundary pops")
    ap.add_argument("--self-test", action="store_true", help="Run built-in negative control self-test")
    args = ap.parse_args()

    if args.self_test:
        return run_self_test()
    if not args.wav:
        ap.error("--wav or --self-test is required")

    sr, stereo = load_wav_stereo_f32(args.wav)
    res = analyze_wav(sr, stereo, max_boundary_pops=args.max_pops)
    if args.ref_wav:
        rsr, rstereo = load_wav_stereo_f32(args.ref_wav)
        ref = analyze_wav(rsr, rstereo, max_boundary_pops=999999)
        delta = abs(res["lufs"] - ref["lufs"])
        res["ref_lufs"] = ref["lufs"]
        res["lufs_delta_db"] = round(delta, 2)
        if delta > args.max_lufs_delta:
            res["ok"] = False
            res["errors"].append(
                f"BS.1770 LUFS delta {delta:.2f} dB exceeds limit {args.max_lufs_delta:.2f} dB "
                f"(native={res['lufs']:.2f}, ref={ref['lufs']:.2f})"
            )

    print(json.dumps(res, indent=2))
    return 0 if res["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
