#!/usr/bin/env python3
"""Thin wrapper delegating to shift-engine/tools/re/verify-fh1-frame-draws.py."""
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

TARGET = Path(r"C:\Users\neri\code\shift-engine\tools\re\verify-fh1-frame-draws.py")


def main() -> int:
    return subprocess.call([sys.executable, str(TARGET), *sys.argv[1:]], env=os.environ.copy())


if __name__ == "__main__":
    raise SystemExit(main())
