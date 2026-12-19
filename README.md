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

