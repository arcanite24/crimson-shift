"""Unit tests for tools/compare-native-renderer.py (self-test + NC1..NC11 regression)."""

from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


class TestCompareNativeRenderer(unittest.TestCase):
    def test_compare_self_test_passes(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(REPO_ROOT / "tools/compare-native-renderer.py"), "--self-test"],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)


if __name__ == "__main__":
    unittest.main()
