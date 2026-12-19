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


class MyGitHandler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(WEB_DIR), **kwargs)

    def send_json(self, payload: dict, status: int = 200) -> None:
        body = json.dumps(payload).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def read_json_body(self) -> dict:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b"{}"
        return json.loads(raw.decode("utf-8"))

    def do_GET(self) -> None:
        parsed = urlparse(self.path)
        qs = parse_qs(parsed.query)

        if parsed.path == "/api/state":
            repo_arg = qs.get("repo", [str(self.server.default_repo)])[0]
            repo_path = Path(repo_arg).expanduser()
            self.send_json(collect_repo_state(repo_path))
            return

        if parsed.path == "/api/file":
            repo_arg = qs.get("repo", [str(self.server.default_repo)])[0]
            scope = qs.get("scope", ["mygit"])[0]
            rel_path = qs.get("path", [""])[0]
            repo_path = Path(repo_arg).expanduser().resolve()
            base = (repo_path / ".mygit") if scope == "mygit" else repo_path
            try:
                target = safe_resolve(base, rel_path)
            except ValueError as exc:
                self.send_json({"error": str(exc)}, status=HTTPStatus.BAD_REQUEST)
                return
            data = read_text_safe(target)
            data["path"] = rel_path
            data["scope"] = scope
            self.send_json(data)
            return

        if parsed.path == "/":
            self.path = "/index.html"
        super().do_GET()

    def do_POST(self) -> None:
        parsed = urlparse(self.path)
        try:
            body = self.read_json_body()
        except json.JSONDecodeError:
            self.send_json({"error": "Invalid JSON"}, status=HTTPStatus.BAD_REQUEST)
            return

        if parsed.path == "/api/exec":
            repo_arg = body.get("repo") or str(self.server.default_repo)
            cmd_text = (body.get("command") or "").strip()
            repo_path = Path(repo_arg).expanduser().resolve()
            if not repo_path.is_dir():
                self.send_json(
                    {"error": f"Directory does not exist: {repo_path}"},
                    status=HTTPStatus.BAD_REQUEST,
                )
                return
            try:
                tokens = shlex.split(cmd_text)
            except ValueError as exc:
                self.send_json(
                    {"error": f"Command parse error: {exc}"},
                    status=HTTPStatus.BAD_REQUEST,
                )
                return

            if tokens and tokens[0] == "mygit":
                tokens = tokens[1:]
            if not tokens:
                self.send_json(
                    {"error": "Enter a mygit command (e.g. status, log --bfs, help)."},
                    status=HTTPStatus.BAD_REQUEST,
                )
                return

            ensure_binary()
            proc = subprocess.run(
                [str(MYGIT_BIN), *tokens],
                cwd=str(repo_path),
                capture_output=True,
                text=True,
                timeout=15,
            )
            self.send_json(
                {
                    "command": "mygit " + " ".join(tokens),
                    "exitCode": proc.returncode,
                    "stdout": proc.stdout,
                    "stderr": proc.stderr,
                    "state": collect_repo_state(repo_path),
                }
            )
            return

        if parsed.path == "/api/write-file":
            repo_arg = body.get("repo") or str(self.server.default_repo)
            rel_path = (body.get("path") or "").strip()
            content = body.get("content", "")
            repo_path = Path(repo_arg).expanduser().resolve()
            if not rel_path or rel_path.startswith(".mygit") or "/.mygit/" in rel_path:
                self.send_json(
                    {"error": "Cannot write directly into .mygit/ metadata."},
                    status=HTTPStatus.BAD_REQUEST,
                )
                return
            try:
                target = safe_resolve(repo_path, rel_path)
            except ValueError as exc:
                self.send_json({"error": str(exc)}, status=HTTPStatus.BAD_REQUEST)
                return
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8")
            self.send_json(
                {
                    "ok": True,
                    "path": rel_path,
                    "state": collect_repo_state(repo_path),
                }
            )
            return

        self.send_json({"error": "Not found"}, status=HTTPStatus.NOT_FOUND)

    def log_message(self, format: str, *args) -> None:
        pass


def main() -> None:
    parser = argparse.ArgumentParser(description="MyGit local web UI server")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--repo", type=str, default=str(DEFAULT_REPO))
    args = parser.parse_args()

    ensure_binary()
    server = ThreadingHTTPServer(("127.0.0.1", args.port), MyGitHandler)
    server.default_repo = Path(args.repo).expanduser().resolve()
    print(f"MyGit Web UI running at http://127.0.0.1:{args.port}")
    print(f"Default repository: {server.default_repo}")
    print("Press Ctrl+C to stop.")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")


if __name__ == "__main__":
    main()
