# MyGit — Educational Git-Like Version Control System in C++17

**MyGit** is a local, Git-inspired command-line version control system written entirely in **pure C++17** using only the **C++ Standard Library** and **ordinary files/folders** (no database of any kind).

It is designed as a university **Data Structures & Algorithms (DSA)** project demonstrating how custom linked lists, stacks, queues, n-ary trees, directed acyclic graphs (DAGs), dynamic programming, recursion, and safe file I/O work together inside a real systems application.

---

## Core Architectural Rules

- **Pure C++17 (Standard Library only):** Zero external libraries or frameworks.
- **No Database:** Zero SQL, SQLite, MongoDB, Firebase, or external services. All persistence lives in plain files and snapshot directories under `.mygit/`.
- **Custom Singly Linked List as Primary Commit Store:** `CommitList` manually manages `CommitNode*` (`head_`, `tail_`, `count_`) in memory. Branches store only commit IDs, and all lookups traverse the linked list.
- **Memory-Safe Manual DSA Structures:** Every raw-pointer structure (`CommitList`, `UndoStack`, `LinkedQueue<T>`, `FileTree`) implements deterministic destructors and disables unsafe shallow copying.

---

## Build & Test Instructions

### Using `make` (Recommended)
```bash
# Build ./mygit binary (-std=c++17 -Wall -Wextra -Wpedantic)
make

# Build and run all 7 automated test suites
make test

# Build and run all 7 test suites under AddressSanitizer + UndefinedBehaviorSanitizer
make asan

# Clean build artifacts
make clean
```

### Using Direct `g++` (One-Liner)
```bash
g++ -std=c++17 -Wall -Wextra -Wpedantic -Iinclude src/*.cpp -o mygit
./mygit help
```

### Using CMake
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

---

## Usage Modes

1. **One-shot CLI mode:**
   ```bash
   ./mygit init
   ./mygit add src/main.cpp
   ./mygit commit "Initial project"
   ```
2. **Interactive REPL mode:**
   ```bash
   ./mygit
   mygit (main)> status
   mygit (main)> log --bfs
   mygit (main)> exit
   ```

---

## Command Reference

| Command | Syntax | Description |
| :--- | :--- | :--- |
| `init` | `mygit init` | Initialize `.mygit/` metadata directories, `main` branch (`-1`), and `HEAD.txt`. |
| `add` | `mygit add <path>` | Validate repo-relative path, copy file bytes to `.mygit/staging/` immediately, and record undo entry. |
| `unstage` | `mygit unstage <path>` | Remove staged copy from `.mygit/staging/` and update `staging_index.txt`. |
| `status` | `mygit status` | Show active branch, merge-in-progress conflicts, staged changes, unstaged modifications/deletions, and untracked files. |
| `commit` | `mygit commit "<msg>"` | Dequeue staged files via `LinkedQueue`, build atomic full snapshot, write commit metadata, append to `CommitList`, advance branch tip, and clear staging. |
| `log` | `mygit log [--dfs \| --bfs \| --all]` | Default: follow `firstParentId` links newest-first. `--dfs` / `--bfs` traverse the DAG; `--all` dumps `CommitList`. |
| `show` | `mygit show <id>` | Traverse `CommitList::findById(id)` and display commit metadata + tracked files with byte sizes. |
| `restore` | `mygit restore <id> [--force]` | Safely copy snapshot files back into working directory without moving branch pointers or deleting untracked files. |
| `branch` | `mygit branch [name]` | List all branches (marking current with `*`) or create a new branch pointer at the current commit. |
| `checkout` | `mygit checkout <branch>` | Refuse if dirty or merging; swap tracked files cleanly and update `HEAD.txt`. |
| `diff` | `mygit diff <id1> <id2>` | Compare two snapshots: detect added/deleted/binary files and compute LCS DP line diffs on modified text files. |
| `merge` | `mygit merge <branch \| --continue \| --abort>` | Find LCA via `CommitGraph`, handle up-to-date/fast-forward, perform 3-way merge, emit conflict markers on conflicts, or create a 2-parent merge commit. |
| `undo` | `mygit undo` | Pop top record from `UndoStack` and reverse the last `add`, `unstage`, or `restore`. |
| `tree` | `mygit tree [--find <name>]` | Build `FileTree` (skipping `.mygit` and symlinks) and run recursive DFS print or filename search. |
| `help` | `mygit help` | Display command syntax and descriptions. |
| `exit` | `mygit exit` | Cleanly exit interactive REPL mode. |

---

## On-Disk Persistence Layout (`.mygit/`)

```text
<ProjectRoot>/
├── .mygit/
│   ├── config.txt              # VERSION=1 and durable NEXT_ID counter
│   ├── HEAD.txt                # Active branch name (e.g. main)
│   ├── staging_index.txt       # Escaped sorted list of staged paths
│   ├── undo.txt                # Binary-safe persisted UndoStack records
│   ├── MERGE_HEAD.txt          # Transient state during unresolved merge conflicts
│   ├── commits/
│   │   ├── 1001.txt            # Escaped KEY=VALUE commit metadata & file manifest
│   │   └── ...
│   ├── snapshots/
│   │   ├── 1001/               # Full copy of tracked files at commit 1001
│   │   └── ...
│   ├── branches/
│   │   ├── main.txt            # Single commit ID (or -1 before first commit)
│   │   └── ...
│   └── staging/                # Add-time byte-for-byte copies of staged files
└── ...
```

---

## Data Structures & Algorithms Summary

| Component | File(s) | Role in MyGit |
| :--- | :--- | :--- |
| **Custom Singly Linked List** (`CommitList`) | [Commit.h](file:///home/ahmed-zubair/mygit/include/Commit.h), [CommitList.h](file:///home/ahmed-zubair/mygit/include/CommitList.h), [CommitList.cpp](file:///home/ahmed-zubair/mygit/src/CommitList.cpp) | Primary in-memory commit store (`head_`, `tail_`, `count_`); $O(1)$ append, $O(C)$ search/traversal. |
| **Custom Linked Stack** (`UndoStack`) | [UndoStack.h](file:///home/ahmed-zubair/mygit/include/UndoStack.h), [UndoStack.cpp](file:///home/ahmed-zubair/mygit/src/UndoStack.cpp) | Reverses local `add`, `unstage`, and `restore` operations in $O(1)$ LIFO order with binary-safe persistence. |
| **Custom Linked Queue** (`LinkedQueue<T>`) | [LinkedQueue.h](file:///home/ahmed-zubair/mygit/include/LinkedQueue.h) | FIFO processing of staged files in `createCommit()` and BFS queue in `CommitGraph`. |
| **N-ary Directory Tree** (`FileTree`) | [FileTree.h](file:///home/ahmed-zubair/mygit/include/FileTree.h), [FileTree.cpp](file:///home/ahmed-zubair/mygit/src/FileTree.cpp) | Represents working-directory hierarchy; recursive DFS printing & path search while skipping `.mygit` and symlinks. |
| **Logical Commit DAG** (`CommitGraph`) | [CommitGraph.h](file:///home/ahmed-zubair/mygit/include/CommitGraph.h), [CommitGraph.cpp](file:///home/ahmed-zubair/mygit/src/CommitGraph.cpp) | Resolves `firstParentId` / `secondParentId` via `CommitList::findById()` for DFS, BFS, dual-BFS LCA, and cycle checks. |
| **LCS Dynamic Programming** (`DiffEngine`) | [DiffEngine.h](file:///home/ahmed-zubair/mygit/include/DiffEngine.h), [DiffEngine.cpp](file:///home/ahmed-zubair/mygit/src/DiffEngine.cpp) | Computes $O(m \cdot n)$ Longest Common Subsequence line diffs across commit snapshots. |
| **Three-Way Merge** (`MergeEngine`) | [MergeEngine.h](file:///home/ahmed-zubair/mygit/include/MergeEngine.h), [MergeEngine.cpp](file:///home/ahmed-zubair/mygit/src/MergeEngine.cpp) | Compares Base / Ours / Theirs to auto-merge compatible changes, emit conflict markers, and finalize 2-parent merge commits. |

For detailed invariants, Mermaid architecture diagrams, Big-O complexity analysis, test checklist, and viva Q&A, see [docs/architecture.md](file:///home/ahmed-zubair/mygit/docs/architecture.md).

---

## Sample End-to-End Workflow

```bash
mkdir demo && cd demo
/path/to/mygit init

echo "int main() { return 0; }" > main.cpp
echo "# Demo" > README.md
/path/to/mygit add main.cpp
/path/to/mygit add README.md
/path/to/mygit status
/path/to/mygit commit "Initial project"

/path/to/mygit branch feature
/path/to/mygit checkout feature
echo "int main() { return 1; }" > main.cpp
/path/to/mygit add main.cpp
/path/to/mygit commit "Return 1 on feature"

/path/to/mygit checkout main
echo "# Updated README" > README.md
/path/to/mygit add README.md
/path/to/mygit commit "Update README on main"

/path/to/mygit diff 1001 1002
/path/to/mygit merge feature
/path/to/mygit log --bfs
```

---

## Known Scope & Limitations

- Local single-machine repositories only (no remote networking, SSH/HTTP transport, or Git packfile compatibility).
- Stores complete file snapshots per commit for simplicity and reliability rather than delta-compressed blobs.
- Text line diffs and conflict markers operate on text files; binary files are reported as differing without line-level merge.
- No detached `HEAD` state (`HEAD.txt` always names an active branch).
- Symbolic links inside the working tree are intentionally ignored/rejected to prevent directory traversal cycles.
