"""Unit tests for tools/run-fm4-render-test.py (31-flag CLI parity, baselines, pose & pass parsing)."""

from __future__ import annotations

import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[2]


def _load(rel: str):
    path = REPO_ROOT / rel
    spec = importlib.util.spec_from_file_location(path.stem.replace("-", "_"), path)
    mod = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    spec.loader.exec_module(mod)
    return mod


class TestRunFm4RenderTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.mod = _load("tools/run-fm4-render-test.py")

    def test_all_31_parity_cli_flags_exist(self) -> None:
        ap = self.mod.build_parser()
        opts = set()
        for act in ap._actions:
            opts.update(act.option_strings)
        required = {
            "--state-root", "--output", "--build-directory", "--configuration",
            "--disc-root", "--game-root", "--timeout", "--game-argument",
            "--baseline-dir", "--record-baseline", "--pose-baseline-result", "--pose-distance-max",
            "--no-performance-gate", "--collect-pass-inventory", "--shader-capture-dir",
            "--disc-shader-corpus-dir", "--shader-pack", "--require-zero-shader-misses",
            "--seed-shader-storage", "--seed-vulkan-shader-storage", "--seed-pipeline-prewarm",
            "--nsight-gpu-trace", "--nsight-output-dir", "--nsight-start-after-frames",
            "--nsight-frames", "--vram-balloon-gb", "--sibling-load", "--null-gpu",
            "--fresh-profile", "--hidden", "--host-cpus", "--include-opening-movies",
        }
        missing = required - opts
        self.assertEqual(missing, set(), f"Missing CLI flags: {sorted(missing)}")

    def test_parse_cpu_list_and_negative_control(self) -> None:
        self.assertEqual(self.mod.parse_cpu_list("0,2-4,6"), [0, 2, 3, 4, 6])
        with self.assertRaises(ValueError):
            self.mod.parse_cpu_list("8-4")

    def test_baseline_image_compare_pass_and_negative_control(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "a.ppm"
            p2 = Path(td) / "b.ppm"
            p3 = Path(td) / "c.ppm"
            img = np.full((32, 32, 3), 120, dtype=np.uint8)
            img[:16, :, 0] = 200
            Image.fromarray(img).save(p1)
            Image.fromarray(img).save(p2)
            Image.fromarray(255 - img).save(p3)
            self.assertTrue(self.mod.compare_images(p1, p2)["passed"])
            # Negative control: inverted image MUST fail baseline check
            self.assertFalse(self.mod.compare_images(p1, p3)["passed"])

    def test_vehicle_pose_compare_pass_and_negative_control(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td) / "base.json"
            base.write_text(json.dumps({
                "captures": [{"file": "01_grid.ppm", "vehicle_pose": {"x": 10.0, "y": 1.0, "z": -5.0}}]
            }), encoding="utf-8")
            ok = self.mod.compare_vehicle_poses(
                [{"file": "01_grid.ppm", "vehicle_pose": {"x": 10.5, "y": 1.0, "z": -5.0}}],
                base,
                5.0,
            )
            self.assertTrue(ok["passed"])
            # Negative control: 25m drift MUST fail pose distance check
            bad = self.mod.compare_vehicle_poses(
                [{"file": "01_grid.ppm", "vehicle_pose": {"x": 35.0, "y": 1.0, "z": -5.0}}],
                base,
                5.0,
            )
            self.assertFalse(bad["passed"])
            self.assertGreater(bad["max_distance_m"], 20.0)


if __name__ == "__main__":
    unittest.main()
