"""Unit tests & mandatory negative controls for UI4 multi-frame lockstep oracle."""

from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[2]


class TestUi4MultiframeOracle(unittest.TestCase):
    def test_runner_offline_self_test(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(REPO_ROOT / "tools/run-ui4-multiframe-oracle.py"), "--offline-self-test"],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def test_negative_control_missing_and_divergent_ui4_frame_fails(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            f0 = root / "frame_0000"
            f0.mkdir()
            x = np.zeros((64, 64, 4), dtype=np.uint8)
            x[10:50, 10:50] = (240, 20, 20, 255)
            n = np.zeros((64, 64, 4), dtype=np.uint8)
            n[10:50, 10:50] = (20, 240, 20, 255)  # wildly divergent RGB!
            Image.fromarray(x, mode="RGBA").save(f0 / "xenos_ui4.png")
            Image.fromarray(n, mode="RGBA").save(f0 / "native_ui4.png")
            stream = {"frame": 0, "draws": [], "passes": []}
            (f0 / "xenos_ui4_stream.json").write_text(json.dumps(stream), encoding="utf-8")
            (f0 / "native_ui4_stream.json").write_text(json.dumps(stream), encoding="utf-8")

            proc = subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools/re/verify-ui4-multiframe.py"), "--capture-dir", str(root)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertNotEqual(proc.returncode, 0, "Divergent UI4 frame MUST fail non-zero!")

            # Missing frame artifact negative control
            (f0 / "native_ui4.png").unlink()
            proc2 = subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools/re/verify-ui4-multiframe.py"), "--capture-dir", str(root)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertNotEqual(proc2.returncode, 0, "Missing native_ui4.png MUST fail non-zero!")


if __name__ == "__main__":
    unittest.main()
