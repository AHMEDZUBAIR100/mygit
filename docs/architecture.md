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

## 3. On-Disk Safety & Serialization

- **Atomic Writes (`FileManager::writeFileAtomic`):** Writes to `<target>.tmp`, flushes and checks stream state, closes, then atomically renames over `<target>`.
- **Path-Traversal Defense (`FileManager::normalizeRelativePath`):** Rejects empty paths, symlinks anywhere along the path, `.mygit` internals, and any path escaping `repoRoot` (verified by comparing `std::filesystem::path` components, not raw string prefixes).
- **Escaped `KEY=VALUE` Format:** Escapes `\`, `\n`, and `\r` in commit messages, paths, and merge state so spaces, `=`, quotes, and multiline commit messages parse deterministically without whitespace tokenization bugs.

---

## 4. Complexity Analysis

Let:
- $C$ = total commits in `CommitList`
- $V, E$ = reachable commits and parent edges in the DAG subgraph
- $N$ = files + directories in the working directory
- $m, n$ = line counts of two compared file versions
- $F, S$ = number of tracked files and total snapshot bytes

| Operation | Data Structure / Algorithm | Time Complexity | Space Complexity | Notes |
| :--- | :--- | :--- | :--- | :--- |
| Append commit | `CommitList::append` (tail pointer) | $O(1)$ | $O(1)$ | Direct `tail_->next` insertion |
| Find commit by ID | `CommitList::findById` | $O(C)$ | $O(1)$ | Sequential walk from `head_` |
| Display all commits | `CommitList::displayAll` | $O(C)$ | $O(1)$ | Linear scan from `head_` |
| Push / pop undo | `UndoStack::push` / `pop` | $O(1)$ | $O(1)$ node | File payload bytes stored in entry |
| Enqueue / dequeue task | `LinkedQueue<T>::enqueue` / `dequeue` | $O(1)$ | $O(1)$ node | Uses `front_` and `rear_` pointers |
| Build & search `FileTree` | N-ary tree + recursive DFS | $O(N \log d)$ build, $O(N)$ DFS | $O(N)$ | $d$ = max children per folder (sorting) |
| Commit DAG DFS / BFS | `CommitGraph` over `CommitList` | $O((V + E) \cdot C)$ | $O(V)$ | Each parent ID resolution calls `CommitList::findById()` ($O(C)$) |
| Common Ancestor (LCA) | Dual BFS on `CommitGraph` | $O((V + E) \cdot C)$ | $O(V)$ | Runs BFS from both tips and picks min `(dA + dB)` |
| Cycle Detection | 3-color DFS on `CommitGraph` | $O((V + E) \cdot C)$ | $O(V)$ | Validates DAG acyclicity across all commits |
| Text Diff (LCS) | Bottom-up Dynamic Programming | $O(m \cdot n)$ | $O(m \cdot n)$ | Linear fallback if $m \cdot n > 4 \times 10^6$ |
| Full Snapshot Commit | Queue copy of parent + staged files | $O(F + S)$ | $O(S)$ on disk | Atomic `.tmp_<id>` rename |
| Three-Way Merge | Per-file Base / Ours / Theirs compare | $O(F \cdot \text{fileSize} + (V+E)\cdot C)$ | $O(\text{largestFile})$ | Includes dual-BFS LCA + per-file byte comparison |

> **Important Complexity Note:** Graph traversals (`CommitGraph`) take $O((V + E) \cdot C)$ rather than $O(V + E)$ because `CommitList` is required to be the sole commit store and every ID resolution traverses `CommitList` in $O(C)$ time. If faster lookups were ever needed for large histories, a non-owning hash map (`int -> CommitNode*`) could be rebuilt from `CommitList` at startup to reduce lookups to $O(1)$ average while still keeping `CommitList` as the primary owner.

---

## 5. Verification & Test Matrix (Mapped to Guide Section 11)

| Requirement Area | Test Suite / Coverage |
| :--- | :--- |
| Initialize & duplicate `init` | [test_phase1.cpp](file:///home/ahmed-zubair/mygit/tests/test_phase1.cpp) (`testInitAndDuplicateInit`) |
| Path safety (`../outside`, `.mygit`, symlinks) | [test_phase1.cpp](file:///home/ahmed-zubair/mygit/tests/test_phase1.cpp) (`testPathSafety`) & [test_repository.cpp](file:///home/ahmed-zubair/mygit/tests/test_repository.cpp) |
| Custom `CommitList` ops & leak check | [test_commit_list.cpp](file:///home/ahmed-zubair/mygit/tests/test_commit_list.cpp) (`testCommitListOperations`, `testMoveAndScaleUnderAsan`) |
| Restart persistence & deterministic reload | [test_commit_list.cpp](file:///home/ahmed-zubair/mygit/tests/test_commit_list.cpp), [test_repository.cpp](file:///home/ahmed-zubair/mygit/tests/test_repository.cpp), [test_branching.cpp](file:///home/ahmed-zubair/mygit/tests/test_branching.cpp) |
| Staging add-time isolation & `unstage` | [test_repository.cpp](file:///home/ahmed-zubair/mygit/tests/test_repository.cpp) (`testStagingAddTimeSnapshotAndUnstage`) |
| Empty staging & empty message rejection | [test_repository.cpp](file:///home/ahmed-zubair/mygit/tests/test_repository.cpp) (`testSequentialCommitsAndReloadPersistence`) |
| `log`, `show`, and safe `restore` | [test_repository.cpp](file:///home/ahmed-zubair/mygit/tests/test_repository.cpp) (`testLogAndShow`, `testRestoreAndSafeguards`) |
| `UndoStack`, `LinkedQueue`, `FileTree` DFS | [test_dsa_structures.cpp](file:///home/ahmed-zubair/mygit/tests/test_dsa_structures.cpp) |
| Branching, safe `checkout`, DAG DFS/BFS/LCA | [test_branching.cpp](file:///home/ahmed-zubair/mygit/tests/test_branching.cpp) |
| LCS Diff, clean/fast-forward/conflict merge | [test_diff_merge.cpp](file:///home/ahmed-zubair/mygit/tests/test_diff_merge.cpp) |
| Corrupt metadata & edge-case hardening | [test_commit_list.cpp](file:///home/ahmed-zubair/mygit/tests/test_commit_list.cpp), [test_hardening.cpp](file:///home/ahmed-zubair/mygit/tests/test_hardening.cpp) |

---

## 6. University Viva Q&A Summary

1. **Does the linked list persist data after the program exits?**  
   No. The linked list (`CommitList`) exists only in RAM while the process runs. Permanent storage is handled by ordinary files and directories under `.mygit/` (`commits/*.txt`, `snapshots/*`, `branches/*.txt`, `HEAD.txt`, `config.txt`), and `Repository::load()` reconstructs the linked list deterministically on startup.
2. **How can a singly linked list represent branching and merging?**  
   Each `Commit` stores `firstParentId` and `secondParentId` (`-1` when unused), and branches are lightweight text files mapping `branch_name -> tip_commit_id`. `CommitList` owns all nodes linearly in RAM, while `CommitGraph` follows parent IDs via `CommitList::findById()` to treat history as a logical DAG.
3. **Why copy full snapshots per commit instead of storing deltas?**  
   Full snapshots make `restore`, `checkout`, and `diff` simple, isolated, and less error-prone for an educational project; the trade-off is higher disk usage compared to content-addressed deduplication.
4. **How do you guarantee no memory leaks with raw pointers?**  
   Every raw-pointer structure (`CommitList`, `UndoStack`, `LinkedQueue<T>`, `FileTree`) implements an explicit destructor (iterative for linear lists/stacks/queues so long chains cannot overflow the call stack), deletes copy constructors/assignment operators to forbid shallow copies, implements safe move semantics, and passes all 7 test suites under `-fsanitize=address,undefined`.
5. **How does 3-way merge detect conflicts?**  
   `CommitGraph::findCommonAncestor()` finds the nearest common ancestor (`Base`) of `Ours` and `Theirs`. For each path: if `Ours == Theirs`, both sides agree; if only one side differs from `Base`, take that side; if both sides differ from `Base` and from each other, emit conflict markers and pause merge in `.mygit/MERGE_HEAD.txt` until resolved.
