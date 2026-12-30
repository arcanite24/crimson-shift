"""Unit & negative-control tests for Slice R1 runtime parity detectors."""

from __future__ import annotations

import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image
import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
TOOLS_DIR = REPO_ROOT / "tools"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


class SliceR1DetectorsTests(unittest.TestCase):
    def test_pose_coherence_self_test(self) -> None:
        r = subprocess.run(
            [sys.executable, str(TOOLS_DIR / "verify-pose-coherence.py"), "--self-test"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(r.returncode, 0, msg=r.stdout + r.stderr)
        self.assertIn("PASS", r.stdout)

    def test_geometry_bounds_self_test(self) -> None:
        r = subprocess.run(
            [sys.executable, str(TOOLS_DIR / "verify-geometry-bounds.py"), "--self-test"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(r.returncode, 0, msg=r.stdout + r.stderr)
        self.assertIn("PASS", r.stdout)

    def test_boot_and_load_self_test(self) -> None:
        r = subprocess.run(
            [sys.executable, str(TOOLS_DIR / "verify-boot-and-load.py"), "--self-test"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(r.returncode, 0, msg=r.stdout + r.stderr)
        self.assertIn("PASS", r.stdout)

    def test_retail_defaults_and_perf_self_test(self) -> None:
        r = subprocess.run(
            [sys.executable, str(TOOLS_DIR / "verify-retail-defaults-and-perf.py"), "--self-test"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(r.returncode, 0, msg=r.stdout + r.stderr)
        self.assertIn("PASS", r.stdout)

    def test_global_parity_registers_suite_09_and_structural_audit_catches_leaks(self) -> None:
        rgp = _load_module("run_global_parity_r1", TOOLS_DIR / "run-global-parity.py")
        names = [s.name for s in rgp.DEFAULT_SUITES]
        self.assertIn("suite_09_fresh_intro_f458", names)
        s9 = next(s for s in rgp.DEFAULT_SUITES if s.name == "suite_09_fresh_intro_f458")
        self.assertTrue(s9.fresh_profile)
        self.assertTrue((REPO_ROOT / s9.scenario_rel).is_file())

        # Structural audit negative control: inject leaked CDigitalGauge draw in pass_mode=0 -> MUST FAIL!
        with tempfile.TemporaryDirectory() as td:
            sdir = Path(td) / "suite_09_fresh_intro_f458"
            lrun = sdir / "lockstep_run"
            lrun.mkdir(parents=True)
            (lrun / "xenos_ui4_stream.json").write_text(
                json.dumps({"draws": [{"pass_mode": 0, "texture": "digitalgauge/dash_fer_f142_10.bgf"}]}),
                encoding="utf-8",
            )
            audit = rgp.run_structural_suite_audit(REPO_ROOT, sdir, "suite_09_fresh_intro_f458")
            self.assertFalse(audit["ok"])
            self.assertTrue(any("digital_gauge_pass0_leak" in f for f in audit["failures"]), audit)

    def test_pose_coherence_log_parser_catches_real_f458_cockpit_flip_flop(self) -> None:
        vp = _load_module("verify_pose_coherence_r1", TOOLS_DIR / "verify-pose-coherence.py")
        with tempfile.TemporaryDirectory() as td:
            log = Path(td) / "runtime.log"
            log.write_text(
                "\n".join(
                    [
                        "[2026-12-29 18:20:41.500] [info] [core] FM4 M4 cars extracted (gen=2, count=8, [0]='FER_F142_10' pos=[6.5,-7.4,2.2] slod=0 cockpit=0 bones=0 livery=0 gauge=1 race_sess=0x41A90010)",
                        "[2026-12-29 18:20:41.817] [info] [core] FM4 M4 cars extracted (gen=2, count=8, [0]='FER_F142_10' pos=[9.3,-7.4,3.4] slod=0 cockpit=1 bones=0 livery=0 gauge=1 race_sess=0x41A90010)",
                        "[2026-12-29 18:20:42.137] [info] [core] FM4 M4 cars extracted (gen=2, count=8, [0]='FER_F142_10' pos=[11.1,-7.3,4.2] slod=0 cockpit=0 bones=0 livery=0 gauge=1 race_sess=0x41A90010)",
                    ]
                ),
                encoding="utf-8",
            )
            rep = vp.check_directory(Path(td), log_file=log)
            self.assertFalse(rep["ok"])
            self.assertTrue(any("cockpit_flip_flop:FER_F142_10" in f for f in rep["failures"]), rep)

    def test_pose_coherence_allows_intentional_camera_switch_and_rejects_uncommanded_jitter(self) -> None:
        vp = _load_module("verify_pose_coherence_r1_sw", TOOLS_DIR / "verify-pose-coherence.py")
        # Positive control: intentional BACK camera switch (Bumper -> Chase, 6.6m step) must pass.
        samples_ok = [
            {"frame": 100, "car": "FER_F142_10", "speed_kmh": 150.0, "cockpit": 0, "camera_switch": False,
             "car_pos": [10.0, 0.0, 0.0], "cam_eye": [11.45, 1.06, 0.62]},
            {"frame": 101, "car": "FER_F142_10", "speed_kmh": 150.2, "cockpit": 0, "camera_switch": False,
             "car_pos": [10.7, 0.0, 0.0], "cam_eye": [12.15, 1.06, 0.62]},
            {"frame": 102, "car": "FER_F142_10", "speed_kmh": 150.4, "cockpit": 0, "camera_switch": True,
             "car_pos": [11.4, 0.0, 0.0], "cam_eye": [6.82, 1.88, -1.94]},
            {"frame": 103, "car": "FER_F142_10", "speed_kmh": 150.6, "cockpit": 0, "camera_switch": False,
             "car_pos": [12.1, 0.0, 0.0], "cam_eye": [7.52, 1.88, -1.94]},
            {"frame": 104, "car": "FER_F142_10", "speed_kmh": 150.8, "cockpit": 0, "camera_switch": False,
             "car_pos": [12.8, 0.0, 0.0], "cam_eye": [8.22, 1.88, -1.94]},
        ]
        rep_ok = vp.check_pose_trace(samples_ok)
        self.assertEqual(rep_ok["failures"], [], rep_ok)

        # Negative control: uncommanded 0.05m jitter on a non-switch frame must STILL FAIL!
        samples_bad = [dict(s) for s in samples_ok]
        samples_bad[2]["camera_switch"] = False
        samples_bad[2]["cam_eye"] = [12.80, 1.06, 0.62]  # 0.05m offset vs expected 12.85
        rep_bad = vp.check_pose_trace(samples_bad)
        self.assertTrue(any("pose_acceleration_jitter:FER_F142_10" in f for f in rep_bad["failures"]), rep_bad)


if __name__ == "__main__":
    unittest.main()
