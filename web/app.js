(() => {
  const state = {
    repo: "",
    data: null,
    selectedStoragePath: null,
    selectedWorkPath: null,
  };

  const els = {
    repoForm: document.getElementById("repo-form"),
    repoInput: document.getElementById("repo-input"),
    refreshBtn: document.getElementById("refresh-btn"),
    badges: document.getElementById("status-badges"),
    cliBranchLabel: document.getElementById("cli-branch-label"),
    cmdForm: document.getElementById("cmd-form"),
    cmdInput: document.getElementById("cmd-input"),
    clearLogBtn: document.getElementById("clear-log-btn"),
    terminal: document.getElementById("terminal-output"),
    workCountLabel: document.getElementById("work-count-label"),
    workingFileList: document.getElementById("working-file-list"),
    fileEditorForm: document.getElementById("file-editor-form"),
    editPath: document.getElementById("edit-path"),
    editContent: document.getElementById("edit-content"),
    stageCurrentBtn: document.getElementById("stage-current-btn"),
    editorStatus: document.getElementById("editor-status"),
    quickSummary: document.getElementById("quick-summary"),
    storageCountLabel: document.getElementById("storage-count-label"),
    storageFileList: document.getElementById("storage-file-list"),
    inspectorTitle: document.getElementById("inspector-title"),
    inspectorSize: document.getElementById("inspector-size"),
    inspectorRole: document.getElementById("inspector-role"),
    inspectorContent: document.getElementById("inspector-content"),
    dagView: document.getElementById("dag-view"),
    tabs: Array.from(document.querySelectorAll('[role="tab"]')),
    panels: Array.from(document.querySelectorAll('[role="tabpanel"]')),
  };

  function explainStoragePath(relPath) {
    if (relPath === "HEAD.txt") {
      return "Stores the active branch name (e.g. main). Managed by BranchManager & Repository.";
    }
    if (relPath === "config.txt") {
      return "Stores repository format version and NEXT_ID monotonic counter for commit IDs (1001, 1002, ...).";
    }
    if (relPath === "staging_index.txt") {
      return "Lists all currently staged repo-relative paths. Managed by StagingArea and consumed by LinkedQueue on commit.";
    }
    if (relPath === "undo.txt") {
      return "Serialized UndoStack (LIFO) storing reversible records for add, unstage, and restore operations.";
    }
    if (relPath === "MERGE_HEAD.txt" || relPath === "MERGE_MSG.txt") {
      return "Active 3-way merge state written by MergeEngine when conflicts occur; cleared on merge --continue or --abort.";
    }
    if (relPath.startsWith("branches/")) {
      return "Branch pointer file storing the latest commit ID (or -1 for an empty branch). Owned by BranchManager.";
    }
    if (relPath.startsWith("commits/")) {
      return "Immutable commit metadata record (ID, message, timestamp, parent1, parent2, snapshot path, file list). Loaded into CommitList & CommitGraph.";
    }
    if (relPath.startsWith("snapshots/")) {
      return "Full-file snapshot copy preserved for a specific commit ID so restore, diff, and checkout are self-contained.";
    }
    if (relPath.startsWith("staging/")) {
      return "Add-time byte copy of a staged file. Editing the working file later does not alter this staged snapshot.";
    }
    return "Internal MyGit repository metadata file inside .mygit/.";
  }

  function makeBadge(text) {
    const span = document.createElement("span");
    span.className = "badge";
    span.textContent = text;
    return span;
  }

  function appendTerminal(command, stdout, stderr, exitCode) {
    const firstPlaceholder = els.terminal.querySelector(".term-muted");
    if (firstPlaceholder && els.terminal.children.length === 1) {
      els.terminal.innerHTML = "";
    }
    const entry = document.createElement("div");
    entry.className = "term-entry";

    const cmdLine = document.createElement("div");
    cmdLine.className = "term-cmd";
    cmdLine.textContent = `$ ${command}  [exit ${exitCode}]`;
    entry.appendChild(cmdLine);

    if (stdout) {
      const out = document.createElement("div");
      out.textContent = stdout;
      entry.appendChild(out);
    }
    if (stderr) {
      const err = document.createElement("div");
      err.className = "term-err";
      err.textContent = stderr;
      entry.appendChild(err);
    }
    els.terminal.appendChild(entry);
    els.terminal.scrollTop = els.terminal.scrollHeight;
  }

  function renderHeaderAndSummary(data) {
    els.badges.innerHTML = "";
    if (!data.exists) {
      els.badges.appendChild(makeBadge("DIR: NOT FOUND"));
      els.cliBranchLabel.textContent = "branch: —";
    } else if (!data.initialized) {
      els.badges.appendChild(makeBadge("UNINITIALIZED (run init)"));
      els.cliBranchLabel.textContent = "branch: none";
    } else {
      const head = data.head || "—";
      const tip = data.branches[head] || "-1";
      els.badges.appendChild(makeBadge(`HEAD: ${head} (#${tip})`));
      els.badges.appendChild(makeBadge(`BRANCHES: ${Object.keys(data.branches).length}`));
      els.badges.appendChild(makeBadge(`COMMITS: ${data.commits.length}`));
      els.badges.appendChild(makeBadge(`STAGED: ${data.stagedFiles.length}`));
      if (data.mergeHead) {
        els.badges.appendChild(makeBadge(`MERGING: #${data.mergeHead}`));
      }
      els.cliBranchLabel.textContent = `branch: ${head}`;
    }

    els.quickSummary.innerHTML = "";
    const items = [
      ["Repository Path", data.repoPath],
      ["Initialized (.mygit/)", data.initialized ? "Yes" : "No"],
      [
        "Branches",
        Object.entries(data.branches || {})
          .map(([k, v]) => `${k} -> #${v}`)
          .join(", ") || "—",
      ],
      [
        "Staged Files",
        data.stagedFiles && data.stagedFiles.length
          ? data.stagedFiles.join(", ")
          : "None",
      ],
    ];
    for (const [k, v] of items) {
      const box = document.createElement("div");
      box.className = "summary-box";
      const keyEl = document.createElement("div");
      keyEl.className = "k";
      keyEl.textContent = k;
      const valEl = document.createElement("div");
      valEl.className = "v";
      valEl.textContent = v;
      box.append(keyEl, valEl);
      els.quickSummary.appendChild(box);
    }
  }

  function renderWorkingFiles(data) {
    els.workingFileList.innerHTML = "";
    const files = data.workingFiles || [];
    els.workCountLabel.textContent = `${files.length} file${files.length === 1 ? "" : "s"}`;

    if (files.length === 0) {
      const li = document.createElement("li");
      li.className = "file-item muted";
      li.textContent = "(empty working tree)";
      els.workingFileList.appendChild(li);
      return;
    }

    for (const f of files) {
      const li = document.createElement("li");
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className =
        "file-item" + (state.selectedWorkPath === f.path ? " is-selected" : "");
      const nameSpan = document.createElement("span");
      nameSpan.textContent = f.path;
      const sizeSpan = document.createElement("span");
      sizeSpan.className = "small";
      sizeSpan.textContent = `${f.size}B`;
      btn.append(nameSpan, sizeSpan);
      btn.addEventListener("click", () => openWorkingFile(f.path));
      li.appendChild(btn);
      els.workingFileList.appendChild(li);
    }
  }

})();
