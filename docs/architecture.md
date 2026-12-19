# MyGit Architecture, Complexity Analysis & Viva Guide

> Authoritative design notes for **MyGit** — Pure C++17 educational local version control system with zero database dependencies.

---

## 1. System Architecture & Module Dependency Graph

```mermaid
flowchart TD
    CLI["main.cpp & CommandParser (CLI + REPL)"] --> Repo["Repository (Orchestrator)"]
    Repo --> CL["CommitList (Custom Singly Linked List)"]
    Repo --> SA["StagingArea (staging/ + staging_index.txt)"]
    Repo --> BM["BranchManager (HEAD.txt + branches/*.txt)"]
    Repo --> US["UndoStack (Custom Linked Stack + undo.txt)"]
    Repo --> LQ["LinkedQueue (Custom FIFO Queue)"]
    Repo --> FT["FileTree (Custom N-ary Tree + DFS)"]
    Repo --> CG["CommitGraph (Logical DAG over CommitList)"]
    Repo --> DE["DiffEngine (LCS Dynamic Programming)"]
    Repo --> ME["MergeEngine (3-Way Merge + MERGE_HEAD.txt)"]
    CL --> FM["FileManager (Path Safety, Atomic I/O, Escaping)"]
    SA --> FM
    BM --> FM
    US --> FM
    DE --> FM
    ME --> FM
    CG --> CL
    CG --> LQ
```

### Hybrid Commit Model: Singly Linked List + Logical DAG

MyGit satisfies both **linear linked-list ownership** and **branching/merging DAG history** without duplicating `Commit` objects:

```mermaid
flowchart LR
    subgraph RAM["In-Memory CommitList (Sole Owner of CommitNodes)"]
        N1["Node 1001 (p1=-1, p2=-1)"] --> N2["Node 1002 (p1=1001, p2=-1)"]
        N2 --> N3["Node 1003 (p1=1001, p2=-1)"]
        N3 --> N4["Node 1004 (p1=1003, p2=1002)"]
    end
    B1["Branch: main -> 1004"] -.-> N4
    B2["Branch: feature -> 1002"] -.-> N2
```

- `CommitList` owns all `CommitNode` allocations via `head_`, `tail_`, and `count_`.
- Branch files store only a commit ID (`main -> 1004`).
- `CommitGraph` traverses parent IDs (`firstParentId`, `secondParentId`) by calling `CommitList::findById(id)`.

---

## 2. Core Data Structures & Invariants

### 2.1 `CommitList` (Custom Singly Linked List)
- **File:** [CommitList.h](file:///home/ahmed-zubair/mygit/include/CommitList.h), [CommitList.cpp](file:///home/ahmed-zubair/mygit/src/CommitList.cpp)
- **Invariants:**
  - `count_ == 0` $\iff$ `head_ == nullptr && tail_ == nullptr`
  - `count_ == 1` $\iff$ `head_ == tail_ && head_ != nullptr && head_->next == nullptr`
  - `count_ > 1` $\iff$ `tail_ != nullptr && tail_->next == nullptr` and `head_` reaches `tail_` in `count_ - 1` hops
- **Ownership:** Copy construction and copy assignment are deleted (`= delete`); move operations transfer ownership and null out the source; `~CommitList()` frees nodes iteratively (never recursively) to prevent stack overflow.

### 2.2 `UndoStack` (Custom Linked Stack)
- **File:** [UndoStack.h](file:///home/ahmed-zubair/mygit/include/UndoStack.h), [UndoStack.cpp](file:///home/ahmed-zubair/mygit/src/UndoStack.cpp)
- **Invariants:** `count_ == 0` $\iff$ `top_ == nullptr`; `push` and `pop` operate at `top_` in $O(1)$ time.
- **Supported Reversible Operations:** `STAGE_ADD` (`add`), `STAGE_REMOVE` (`unstage`), and `WORKING_RESTORE` (`restore`).
- **Persistence:** `.mygit/undo.txt` writes records bottom-to-top using explicit `OLD_LEN` / `NEW_LEN` byte counts so binary NUL bytes and newlines round-trip cleanly across CLI runs.

### 2.3 `LinkedQueue<T>` (Custom Linked FIFO Queue)
- **File:** [LinkedQueue.h](file:///home/ahmed-zubair/mygit/include/LinkedQueue.h)
- **Invariants:** `count_ == 0` $\iff$ `front_ == nullptr && rear_ == nullptr`; `dequeue` resets `rear_ = nullptr` when the last element is removed.
- **Uses:**
  1. `LinkedQueue<StagedFileTask>` processes staged files in FIFO order during `createCommit()` and `mergeContinue()`.
  2. `LinkedQueue<std::pair<int, int>>` powers level-order BFS traversal in `CommitGraph::bfsLevels()`.

### 2.4 `FileTree` (Custom N-ary Directory Tree)
- **File:** [FileTree.h](file:///home/ahmed-zubair/mygit/include/FileTree.h), [FileTree.cpp](file:///home/ahmed-zubair/mygit/src/FileTree.cpp)
- **Safety:** Checks `std::filesystem::symlink_status` before recursing and skips both `.mygit` and all symbolic links to prevent directory-loop cycles. Children are sorted deterministically (directories first, then files alphabetically).
- **Algorithms:** Recursive DFS for `printTree()`, `findByName()`, `findByRelPath()`, and `countNodes()`.

### 2.5 `CommitGraph` (Logical DAG over `CommitList`)
- **File:** [CommitGraph.h](file:///home/ahmed-zubair/mygit/include/CommitGraph.h), [CommitGraph.cpp](file:///home/ahmed-zubair/mygit/src/CommitGraph.cpp)
- **Algorithms:**
  - `dfsAncestors()`: Recursive DFS over `firstParentId` and `secondParentId` with visited set (visits diamond merge ancestors once).
  - `bfsLevels()`: Iterative BFS using `LinkedQueue` returning `(commitId, depth)`.
  - `findCommonAncestor()`: Dual-BFS Lowest Common Ancestor minimizing `distA + distB`, breaking ties by `max(distA, distB)` then highest commit ID.
  - `hasCycle()`: 3-color DFS (`0 = unvisited`, `1 = visiting`, `2 = visited`) across all nodes in `CommitList`.

### 2.6 `DiffEngine` & `MergeEngine`
- **Files:** [DiffEngine.h](file:///home/ahmed-zubair/mygit/include/DiffEngine.h), [DiffEngine.cpp](file:///home/ahmed-zubair/mygit/src/DiffEngine.cpp), [MergeEngine.h](file:///home/ahmed-zubair/mygit/include/MergeEngine.h), [MergeEngine.cpp](file:///home/ahmed-zubair/mygit/src/MergeEngine.cpp)
- **LCS Recurrence:**
  - If `oldLines[i] == newLines[j]`: `dp[i][j] = 1 + dp[i+1][j+1]`
  - Else: `dp[i][j] = max(dp[i+1][j], dp[i][j+1])`
  - Includes a memory cap (`m * n <= 4,000,000`) falling back to linear removed/added output for extreme files.
- **Three-Way Merge Rules (`decideThreeWay(base, ours, theirs)`):**
  1. `ours == theirs` $\rightarrow$ keep shared result (unchanged, identical edit, or both deleted).
  2. `ours == base && theirs != base` $\rightarrow$ take incoming (`theirs`).
  3. `theirs == base && ours != base` $\rightarrow$ keep current (`ours`).
  4. `ours != base && theirs != base && ours != theirs` $\rightarrow$ **conflict** (emit conflict markers, write `.mygit/MERGE_HEAD.txt`, refuse commit until resolved & staged).

---

