"""Unit tests for FM4 coverage audits, perf summarizers, seed creator, and AOT prewarm tools."""

from __future__ import annotations

import csv
import importlib.util
import json
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def _load(rel: str):
    path = REPO_ROOT / rel
    spec = importlib.util.spec_from_file_location(path.stem.replace("-", "_"), path)
    mod = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(mod)
    return mod


class TestCoverageAndSummarizers(unittest.TestCase):
    def test_audit_render_and_audio_inventory_synthetic(self) -> None:
        r_mod = _load("tools/audit-fm4-render-coverage.py")
        a_mod = _load("tools/audit-fm4-audio-coverage.py")
        with tempfile.TemporaryDirectory() as td:
            disc = Path(td) / "disc"
            tr = disc / "Media" / "Tracks" / "Alps"
            tr.mkdir(parents=True)
            with zipfile.ZipFile(tr / "bin.zip", "w") as zf:
                zf.writestr("alps.rmb.bin", b"RMB")
                zf.writestr("road_main.fxobj", b"FX")
                zf.writestr("alps.soundscape", b"SS")
            aud = disc / "Media" / "Audio"
            aud.mkdir(parents=True)
            (aud / "engine.fev").write_bytes(b"FEV1" + struct.pack("<I", 0x00010000))
            (aud / "engine.fsb").write_bytes(b"FSB4" + struct.pack("<IIIII", 12, 0, 0, 0x40000, 0) + b"\x00" * 32)

            r_rep = r_mod.audit_fm4_render_inventory(disc)
            self.assertIn("ASSET INVENTORY ONLY", r_rep["disclaimer"])
            self.assertEqual(r_rep["tracks_count"], 1)
            self.assertEqual(r_rep["total_rmb_files"], 1)
            self.assertEqual(r_rep["total_fxobj_files"], 1)

            a_rep = a_mod.audit_fm4_audio_inventory(disc)
            self.assertIn("ASSET INVENTORY ONLY", a_rep["disclaimer"])
            self.assertEqual(a_rep["unique_fev_banks"], 1)
            self.assertEqual(a_rep["fsb_wavebanks"], 1)
            self.assertEqual(a_rep["fsb_total_samples"], 12)
            self.assertEqual(a_rep["soundscape_files"], 1)

    def test_summarize_performance_and_negative_control(self) -> None:
        s_mod = _load("tools/summarize-performance.py")
        with tempfile.TemporaryDirectory() as td:
            good_csv = Path(td) / "good.perf.csv"
            cols = [
                "frame_time_us", "fps", "draw_calls", "command_buffer_stalls",
                "texture_cache_hits", "texture_cache_misses",
                "pipeline_cache_hits", "pipeline_cache_misses",
            ]
            with good_csv.open("w", newline="", encoding="utf-8") as f:
                w = csv.DictWriter(f, fieldnames=cols)
                w.writeheader()
                for ft in (4000, 4200, 4500, 5000):
                    w.writerow({
                        "frame_time_us": ft,
                        "fps": round(1e6 / ft, 2),
                        "draw_calls": 0,
                        "command_buffer_stalls": 0,
                        "texture_cache_hits": 100,
                        "texture_cache_misses": 2,
                        "pipeline_cache_hits": 50,
                        "pipeline_cache_misses": 0,
                    })
            res = s_mod.summarize(good_csv)
            self.assertEqual(res["schema"], "crimson-shift.performance-summary.v1")
            self.assertEqual(res["frames"]["sample_count"], 4)

            # Negative control: missing required column MUST raise CaptureError
            bad_csv = Path(td) / "bad.perf.csv"
            bad_csv.write_text("frame_time_us,fps\n4000,250\n", encoding="utf-8")
            with self.assertRaises(s_mod.CaptureError):
                s_mod.summarize(bad_csv)

    def test_create_render_seed_and_aot_prewarm(self) -> None:
        seed_mod = _load("tools/create-render-seed.py")
        prewarm_mod = _load("tools/build-fm4-gpu-prewarm.py")
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            src = root / "live_state"
            (src / "user" / "4D530910").mkdir(parents=True)
            (src / "user" / "4D530910" / "ForzaProfile").write_bytes(b"FM4SAVE")
            (src / "config").mkdir()
            (src / "config" / "crimson_shift.toml").write_text("# cfg\n", encoding="utf-8")
            dst = root / "seed_out"
            mf = seed_mod.create_seed(src, dst, "unit-test")
            self.assertEqual(mf["title_id"], "4D530910")
            self.assertTrue((dst / "seed.json").is_file())
            # Negative control: refusing to overwrite existing seed
            with self.assertRaises(ValueError):
                seed_mod.create_seed(src, dst)

            corpus = root / "corpus.json"
            corpus.write_text(json.dumps({
                "schema": "crimson-shift.fm4-gpu-corpus.v3",
                "key_version": 2,
                "entries": [
                    {"kind": 1, "pipeline_state": "0000000000001234", "identity": "AABBCCDDEEFF0011"},
                    {"kind": 2, "identity": "1122334455667788"},
                ],
            }), encoding="utf-8")
            out_pre = root / "fm4-gpu-prewarm-v3.txt"
            np_, nd_, nc_ = prewarm_mod.build(corpus, out_pre)
            self.assertEqual((np_, nd_, nc_), (1, 1, 1))


if __name__ == "__main__":
    unittest.main()
