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


if __name__ == "__main__":
    unittest.main()
