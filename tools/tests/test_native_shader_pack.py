"""Unit tests & negative controls for tools/native-shader-pack.py."""

from __future__ import annotations

import hashlib
import importlib.util
import json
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


class TestNativeShaderPack(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.mod = _load("tools/native-shader-pack.py")

    def test_roundtrip_and_tamper_negative_control(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            spv = b"\x03\x02\x23\x07" + b"\x00\x01\x02\x03" * 8
            spv_path = root / "s0.spv"
            spv_path.write_bytes(spv)
            manifest = {
                "schema": self.mod.SCHEMA,
                "backend": "vulkan",
                "translation": {
                    "translator_version": "00000001",
                    "device_features": 0,
                    "bindless_resources": True,
                    "edram_rov": False,
                    "gamma_render_target_as_unorm8": False,
                    "msaa_2x": False,
                    "draw_resolution_scale_x": 1,
                    "draw_resolution_scale_y": 1,
                },
                "entries": [
                    {
                        "stage": "pixel",
                        "guest_hash": "0123456789ABCDEF",
                        "specialization_mask": "0000000000000000",
                        "bytecode": "s0.spv",
                        "sha256": hashlib.sha256(spv).hexdigest().upper(),
                        "used_texture_mask": 0,
                        "texture_bindings": [],
                        "sampler_bindings": [],
                    }
                ],
            }
            man_path = root / "manifest.json"
            man_path.write_text(json.dumps(manifest), encoding="utf-8")
            pack_path = root / "fm4.pack"

            pack_in = self.mod.load_manifest(man_path)
            pack_bytes = self.mod.serialize(pack_in)
            verified = self.mod.verify_pack(pack_bytes)
            self.assertEqual(verified["entry_count"], 1)

            # Negative control: flip one bytecode byte -> verify_pack MUST reject!
            raw = bytearray(pack_bytes)
            raw[-1] ^= 0xFF
            with self.assertRaises(self.mod.PackError):
                self.mod.verify_pack(bytes(raw))


if __name__ == "__main__":
    unittest.main()
