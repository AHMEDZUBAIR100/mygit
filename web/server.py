#!/usr/bin/env python3
"""Zero-dependency local HTTP bridge for the MyGit black-and-white web UI."""

import argparse
import json
import os
import shlex
import subprocess
from http import HTTPStatus
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

PROJECT_ROOT = Path(__file__).resolve().parent.parent
WEB_DIR = Path(__file__).resolve().parent
MYGIT_BIN = PROJECT_ROOT / "mygit"
DEFAULT_REPO = Path.home() / "demo"


def ensure_binary() -> None:
    if not MYGIT_BIN.exists():
        subprocess.run(["make", "-C", str(PROJECT_ROOT)], check=True)


def safe_resolve(base: Path, rel_path: str) -> Path:
    base_resolved = base.resolve()
    target = (base_resolved / rel_path).resolve()
    if target != base_resolved and base_resolved not in target.parents:
        raise ValueError("Path escapes allowed directory")
    return target


def read_text_safe(path: Path, limit: int = 128_000) -> dict:
    if not path.exists() or not path.is_file():
        return {"exists": False, "content": "", "size": 0, "binary": False}
    raw = path.read_bytes()
    size = len(raw)
    if b"\x00" in raw[:4096]:
        return {
            "exists": True,
            "content": f"[binary file: {size} bytes]",
            "size": size,
            "binary": True,
        }
    truncated = size > limit
    text = raw[:limit].decode("utf-8", errors="replace")
    if truncated:
        text += f"\n\n... [truncated after {limit} bytes of {size}]"
    return {"exists": True, "content": text, "size": size, "binary": False}


