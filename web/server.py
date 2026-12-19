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


def parse_commit_file(path: Path) -> dict:
    info = {
        "id": path.stem,
        "message": "",
        "timestamp": "",
        "parent1": "-1",
        "parent2": "-1",
        "snapshot": "",
        "files": [],
    }
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("ID="):
            info["id"] = line[3:]
        elif line.startswith("MESSAGE="):
            info["message"] = line[8:].replace("\\n", "\n")
        elif line.startswith("TIMESTAMP="):
            info["timestamp"] = line[10:]
        elif line.startswith("PARENT1="):
            info["parent1"] = line[8:]
        elif line.startswith("PARENT2="):
            info["parent2"] = line[8:]
        elif line.startswith("SNAPSHOT="):
            info["snapshot"] = line[9:]
        elif line.startswith("FILE="):
            info["files"].append(line[5:])
    return info


def collect_repo_state(repo_path: Path) -> dict:
    repo_resolved = repo_path.resolve()
    mygit_dir = repo_resolved / ".mygit"
    initialized = mygit_dir.is_dir()

    working_files = []
    if repo_resolved.is_dir():
        for root, dirs, files in os.walk(repo_resolved):
            dirs[:] = sorted(d for d in dirs if d != ".mygit")
            for name in sorted(files):
                full = Path(root) / name
                if full.is_symlink():
                    continue
                rel = full.relative_to(repo_resolved).as_posix()
                working_files.append({"path": rel, "size": full.stat().st_size})

    state = {
        "repoPath": str(repo_resolved),
        "exists": repo_resolved.is_dir(),
        "initialized": initialized,
        "head": "",
        "config": "",
        "branches": {},
        "commits": [],
        "stagingIndex": "",
        "stagedFiles": [],
        "undo": "",
        "mergeHead": "",
        "mergeMsg": "",
        "storageTree": [],
        "workingFiles": working_files,
    }

    if not initialized:
        return state

    head_file = mygit_dir / "HEAD.txt"
    if head_file.is_file():
        state["head"] = head_file.read_text(encoding="utf-8", errors="replace").strip()

    config_file = mygit_dir / "config.txt"
    if config_file.is_file():
        state["config"] = config_file.read_text(encoding="utf-8", errors="replace")

    branches_dir = mygit_dir / "branches"
    if branches_dir.is_dir():
        for bfile in sorted(branches_dir.glob("*.txt")):
            state["branches"][bfile.stem] = bfile.read_text(
                encoding="utf-8", errors="replace"
            ).strip()

    commits_dir = mygit_dir / "commits"
    if commits_dir.is_dir():
        commits = [parse_commit_file(c) for c in commits_dir.glob("*.txt")]
        commits.sort(key=lambda c: int(c["id"]) if c["id"].isdigit() else 0)
        state["commits"] = commits

    staging_idx = mygit_dir / "staging_index.txt"
    if staging_idx.is_file():
        state["stagingIndex"] = staging_idx.read_text(
            encoding="utf-8", errors="replace"
        )

    staging_dir = mygit_dir / "staging"
    if staging_dir.is_dir():
        for root, dirs, files in os.walk(staging_dir):
            dirs.sort()
            for name in sorted(files):
                full = Path(root) / name
                state["stagedFiles"].append(
                    full.relative_to(staging_dir).as_posix()
                )

    undo_file = mygit_dir / "undo.txt"
    if undo_file.is_file():
        state["undo"] = undo_file.read_text(encoding="utf-8", errors="replace")

    merge_head = mygit_dir / "MERGE_HEAD.txt"
    if merge_head.is_file():
        state["mergeHead"] = merge_head.read_text(
            encoding="utf-8", errors="replace"
        ).strip()

    merge_msg = mygit_dir / "MERGE_MSG.txt"
    if merge_msg.is_file():
        state["mergeMsg"] = merge_msg.read_text(
            encoding="utf-8", errors="replace"
        ).strip()

    for root, dirs, files in os.walk(mygit_dir):
        dirs.sort()
        for name in sorted(files):
            full = Path(root) / name
            rel = full.relative_to(mygit_dir).as_posix()
            state["storageTree"].append({"path": rel, "size": full.stat().st_size})

    return state


