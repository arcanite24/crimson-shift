"""Unit tests & mandatory negative controls for tools/verify-zero-xenos-lifecycle.py."""

from __future__ import annotations

import csv
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def _load(rel: str):
    path = REPO_ROOT / rel
    spec = importlib.util.spec_from_file_location(path.stem.replace("-", "_"), path)
    mod = importlib.util.module_from_spec(spec)
    assert spec and spec.loader
    sys.modules[spec.name] = mod
    spec.loader.exec_module(mod)
    return mod


class TestVerifyZeroXenosLifecycle(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.mod = _load("tools/verify-zero-xenos-lifecycle.py")

    def test_builtin_self_test_cli(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(REPO_ROOT / "tools/verify-zero-xenos-lifecycle.py"), "--self-test"],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def _make_run(self, root: Path, name: str, perf_override: dict[str, int], log: str) -> Path:
        out_dir = root / name
        logs = root / f"{name}.state" / "user" / "logs"
        out_dir.mkdir(parents=True)
        logs.mkdir(parents=True)
        (out_dir / "result.json").write_text(json.dumps({"result": "pass"}), encoding="utf-8")
        cols = ["frame", *self.mod.ZERO_PERF_COLUMNS]
        with (logs / "perf.perf.csv").open("w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=cols)
            w.writeheader()
            row = {"frame": 100, **{c: 0 for c in self.mod.ZERO_PERF_COLUMNS}}
            row.update(perf_override)
            w.writerow(row)
        (logs / "runtime.log").write_text(log, encoding="utf-8")
        return out_dir

    def test_negative_controls_fail_nonzero_cli(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # Injected Xenos draw
            bad_draw = self._make_run(root, "bad_draw", {"draw_calls": 1}, "Ui4Elide (frame=5): elided=12 submitted=0\n")
            p1 = subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools/verify-zero-xenos-lifecycle.py"), "--check-dir", str(bad_draw)],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(p1.returncode, 0)
            self.assertIn("draw_calls", p1.stdout)

            # Injected EDRAM resolve / GPU->CPU readback
            bad_rb = self._make_run(
                root,
                "bad_rb",
                {"resolve_readback_requests": 2, "gpu_renderings": 1},
                "Ui4Elide (frame=5): elided=12 submitted=0\n",
            )
            p2 = subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools/verify-zero-xenos-lifecycle.py"), "--check-dir", str(bad_rb)],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(p2.returncode, 0)
            self.assertIn("resolve_readback_requests", p2.stdout)


if __name__ == "__main__":
    unittest.main()
