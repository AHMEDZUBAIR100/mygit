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

  function renderStorageTree(data) {
    els.storageFileList.innerHTML = "";
    const files = data.storageTree || [];
    els.storageCountLabel.textContent = `${files.length} stored files`;

    if (!data.initialized) {
      const li = document.createElement("li");
      li.className = "file-item muted";
      li.textContent = ".mygit/ not initialized yet";
      els.storageFileList.appendChild(li);
      return;
    }

    for (const f of files) {
      const li = document.createElement("li");
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className =
        "file-item" + (state.selectedStoragePath === f.path ? " is-selected" : "");
      const nameSpan = document.createElement("span");
      nameSpan.textContent = f.path;
      const sizeSpan = document.createElement("span");
      sizeSpan.className = "small";
      sizeSpan.textContent = `${f.size}B`;
      btn.append(nameSpan, sizeSpan);
      btn.addEventListener("click", () => openStorageFile(f.path));
      li.appendChild(btn);
      els.storageFileList.appendChild(li);
    }
  }

  function renderDag(data) {
    els.dagView.innerHTML = "";
    const commits = [...(data.commits || [])].reverse();
    if (commits.length === 0) {
      const empty = document.createElement("div");
      empty.className = "muted mono";
      empty.textContent = "No commits yet. Initialize and commit files to inspect the DAG.";
      els.dagView.appendChild(empty);
      return;
    }

    const headBranch = data.head;
    const headId = data.branches[headBranch];

    for (const c of commits) {
      const node = document.createElement("div");
      const isHead = c.id === headId;
      node.className = "dag-node" + (isHead ? " is-head" : "");

      const idEl = document.createElement("div");
      idEl.className = "dag-id";
      idEl.textContent = `#${c.id}`;

      const infoEl = document.createElement("div");
      const msgEl = document.createElement("div");
      msgEl.className = "dag-msg";
      msgEl.textContent = c.message;

      const metaEl = document.createElement("div");
      metaEl.className = "dag-meta";
      const p1 = c.parent1 === "-1" ? "none" : `#${c.parent1}`;
      const p2 = c.parent2 === "-1" ? "" : `, #${c.parent2} (merge)`;
      metaEl.textContent = `parents: ${p1}${p2}  |  time: ${c.timestamp}  |  files: ${c.files.join(", ") || "none"}`;
      infoEl.append(msgEl, metaEl);

      const tagsEl = document.createElement("div");
      tagsEl.className = "dag-tags";
      for (const [bName, bTip] of Object.entries(data.branches || {})) {
        if (bTip === c.id) {
          const tag = document.createElement("span");
          tag.className = "tag" + (bName === headBranch ? " tag-solid" : "");
          tag.textContent = bName === headBranch ? `HEAD -> ${bName}` : bName;
          tagsEl.appendChild(tag);
        }
      }

      node.append(idEl, infoEl, tagsEl);
      els.dagView.appendChild(node);
    }
  }

  async function loadState(repoOverride) {
    const query = repoOverride ? `?repo=${encodeURIComponent(repoOverride)}` : "";
    const res = await fetch(`/api/state${query}`);
    const data = await res.json();
    state.repo = data.repoPath;
    state.data = data;
    els.repoInput.value = data.repoPath;

    renderHeaderAndSummary(data);
    renderWorkingFiles(data);
    renderStorageTree(data);
    renderDag(data);

    if (
      state.selectedStoragePath &&
      data.storageTree.some((f) => f.path === state.selectedStoragePath)
    ) {
      await openStorageFile(state.selectedStoragePath, true);
    } else if (data.initialized && data.storageTree.length > 0 && !state.selectedStoragePath) {
      await openStorageFile("HEAD.txt", true);
    }
  }

  async function openWorkingFile(relPath) {
    state.selectedWorkPath = relPath;
    renderWorkingFiles(state.data);
    const res = await fetch(
      `/api/file?repo=${encodeURIComponent(state.repo)}&scope=work&path=${encodeURIComponent(relPath)}`
    );
    const file = await res.json();
    els.editPath.value = relPath;
    els.editContent.value = file.content || "";
    els.editorStatus.textContent = `Loaded ${relPath} (${file.size || 0} bytes)`;
  }

  async function openStorageFile(relPath, skipListRerender = false) {
    state.selectedStoragePath = relPath;
    if (!skipListRerender && state.data) {
      renderStorageTree(state.data);
    }
    const res = await fetch(
      `/api/file?repo=${encodeURIComponent(state.repo)}&scope=mygit&path=${encodeURIComponent(relPath)}`
    );
    const file = await res.json();
    els.inspectorTitle.textContent = `.mygit/${relPath}`;
    els.inspectorSize.textContent = `${file.size || 0} bytes`;
    els.inspectorRole.textContent = explainStoragePath(relPath);
    els.inspectorContent.textContent = file.exists ? file.content : "(file not found)";
  }

  async function runCommand(cmdText) {
    const res = await fetch("/api/exec", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ repo: state.repo, command: cmdText }),
    });
    const out = await res.json();
    if (out.error) {
      appendTerminal(cmdText, "", out.error, 1);
      return;
    }
    appendTerminal(out.command, out.stdout, out.stderr, out.exitCode);
    if (out.state) {
      state.data = out.state;
      renderHeaderAndSummary(out.state);
      renderWorkingFiles(out.state);
      renderStorageTree(out.state);
      renderDag(out.state);
    }
  }

  function activateTab(tabEl) {
    const targetId = tabEl.getAttribute("aria-controls");
    for (const t of els.tabs) {
      const active = t === tabEl;
      t.classList.toggle("is-active", active);
      t.setAttribute("aria-selected", String(active));
    }
    for (const p of els.panels) {
      const active = p.id === targetId;
      p.hidden = !active;
      p.classList.toggle("is-active", active);
    }
  }

  els.tabs.forEach((tab, idx) => {
    tab.addEventListener("click", () => activateTab(tab));
    tab.addEventListener("keydown", (e) => {
      if (e.key === "ArrowRight" || e.key === "ArrowLeft") {
        const next =
          e.key === "ArrowRight"
            ? (idx + 1) % els.tabs.length
            : (idx - 1 + els.tabs.length) % els.tabs.length;
        els.tabs[next].focus();
        activateTab(els.tabs[next]);
      }
    });
  });

  els.repoForm.addEventListener("submit", (e) => {
    e.preventDefault();
    state.selectedStoragePath = null;
    state.selectedWorkPath = null;
    loadState(els.repoInput.value.trim());
  });

  els.refreshBtn.addEventListener("click", () => loadState(state.repo));

  els.cmdForm.addEventListener("submit", (e) => {
    e.preventDefault();
    const cmd = els.cmdInput.value.trim();
    if (!cmd) return;
    els.cmdInput.value = "";
    runCommand(cmd);
  });

  document.querySelectorAll(".chip[data-cmd]").forEach((chip) => {
    chip.addEventListener("click", () => runCommand(chip.dataset.cmd));
  });

  els.clearLogBtn.addEventListener("click", () => {
    els.terminal.innerHTML = '<div class="term-muted">Cleared.</div>';
  });

  els.fileEditorForm.addEventListener("submit", async (e) => {
    e.preventDefault();
    const relPath = els.editPath.value.trim();
    if (!relPath) {
      els.editorStatus.textContent = "Enter a filename first.";
      return;
    }
    const res = await fetch("/api/write-file", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        repo: state.repo,
        path: relPath,
        content: els.editContent.value,
      }),
    });
    const out = await res.json();
    if (out.error) {
      els.editorStatus.textContent = out.error;
      return;
    }
    state.selectedWorkPath = relPath;
    state.data = out.state;
    renderHeaderAndSummary(out.state);
    renderWorkingFiles(out.state);
    els.editorStatus.textContent = `Saved ${relPath}. Click "mygit add" to stage it.`;
  });

  els.stageCurrentBtn.addEventListener("click", () => {
    const relPath = els.editPath.value.trim();
    if (!relPath) {
      els.editorStatus.textContent = "Select or enter a filename to stage.";
      return;
    }
    runCommand(`add ${JSON.stringify(relPath)}`);
  });

  loadState();
})();
