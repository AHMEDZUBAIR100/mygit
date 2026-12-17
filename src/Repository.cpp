#include "Repository.h"

#include "BranchManager.h"
#include "CommitGraph.h"
#include "DiffEngine.h"
#include "FileManager.h"
#include "FileTree.h"
#include "LinkedQueue.h"
#include "MergeEngine.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <set>
#include <sstream>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace mygit {

namespace fs = std::filesystem;

namespace {

std::string trimWhitespace(const std::string& input) {
    const std::size_t first = input.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const std::size_t last = input.find_last_not_of(" \t\r\n");
    return input.substr(first, last - first + 1);
}

bool parseStrictPositiveInt(const std::string& text, int& outValue) {
    if (text.empty() || text[0] == ' ' || text[0] == '\t') {
        return false;
    }
    errno = 0;
    char* endPtr = nullptr;
    const long parsed = std::strtol(text.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == text.c_str() || *endPtr != '\0') {
        return false;
    }
    if (parsed <= 0 || parsed > std::numeric_limits<int>::max()) {
        return false;
    }
    outValue = static_cast<int>(parsed);
    return true;
}

bool parseConfigFile(const std::string& content, int& outNextId, std::string& outError) {
    outError.clear();
    bool hasVersion = false;
    bool hasNextId = false;
    int version = 0;
    int nextId = 0;

    std::istringstream iss(content);
    std::string line;
    std::size_t lineNumber = 0;
    while (std::getline(iss, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        const std::size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            outError = "Malformed config.txt at line " + std::to_string(lineNumber) + ": missing '='.";
            return false;
        }
        const std::string key = line.substr(0, eqPos);
        const std::string val = line.substr(eqPos + 1);
        if (key == "VERSION") {
            if (hasVersion || !parseStrictPositiveInt(val, version) || version != 1) {
                outError = "Invalid or unsupported VERSION in config.txt.";
                return false;
            }
            hasVersion = true;
        } else if (key == "NEXT_ID") {
            if (hasNextId || !parseStrictPositiveInt(val, nextId)) {
                outError = "Invalid NEXT_ID in config.txt.";
                return false;
            }
            hasNextId = true;
        } else {
            outError = "Unknown key '" + key + "' in config.txt.";
            return false;
        }
    }

    if (!hasVersion || !hasNextId) {
        outError = "Incomplete config.txt: missing VERSION or NEXT_ID.";
        return false;
    }
    outNextId = nextId;
    return true;
}

struct StagedFileTask {
    std::string relPath;
    fs::path stagedAbsPath;
};

void removeEmptyParentsWithinRoot(const fs::path& rootPath, fs::path dir) {
    std::error_code ec;
    while (!dir.empty() && dir != rootPath) {
        if (!fs::is_directory(dir, ec) || ec) {
            break;
        }
        if (!fs::is_empty(dir, ec) || ec) {
            break;
        }
        fs::remove(dir, ec);
        if (ec) {
            break;
        }
        dir = dir.parent_path();
    }
}

}  // namespace

Repository::Repository(const fs::path& rootPath) {
    std::error_code ec;
    fs::path resolved = fs::weakly_canonical(rootPath, ec);
    rootPath_ = ec ? rootPath.lexically_normal() : resolved;
}

bool Repository::init(std::string& outMessage) {
    outMessage.clear();
    const fs::path mygitDir = getMyGitDir();

    std::error_code ec;
    if (fs::exists(mygitDir, ec) || ec) {
        if (ec) {
            outMessage = "Error inspecting repository directory: " + ec.message();
        } else {
            outMessage = "Repository already initialized in " + mygitDir.string();
        }
        return false;
    }

    auto cleanupOnFailure = [&mygitDir]() {
        std::error_code rmEc;
        fs::remove_all(mygitDir, rmEc);
    };

    std::string err;
    const fs::path dirs[] = {
        mygitDir,
        getCommitsDir(),
        getSnapshotsDir(),
        getBranchesDir(),
        getStagingDir(),
    };
    for (const auto& dir : dirs) {
        if (!FileManager::createDirectory(dir, err)) {
            cleanupOnFailure();
            outMessage = "Initialization failed: " + err;
            return false;
        }
    }

    if (!FileManager::writeFileAtomic(mygitDir / "config.txt",
                                      "VERSION=1\nNEXT_ID=1001\n", err) ||
        !FileManager::writeFileAtomic(mygitDir / "HEAD.txt", "main\n", err) ||
        !FileManager::writeFileAtomic(getBranchesDir() / "main.txt", "-1\n", err) ||
        !FileManager::writeFileAtomic(mygitDir / "staging_index.txt", "", err)) {
        cleanupOnFailure();
        outMessage = "Initialization failed: " + err;
        return false;
    }

    commitList_.clear();
    stagingArea_.resetInMemory();
    undoStack_.clear();
    nextCommitId_ = 1001;
    outMessage = "Initialized empty MyGit repository in " + mygitDir.string();
    return true;
}

bool Repository::load(std::string& outError) {
    outError.clear();
    commitList_.clear();
    stagingArea_.resetInMemory();
    undoStack_.clear();
    nextCommitId_ = 1001;

    if (!isInitialized()) {
        outError = "Not a MyGit repository (missing or incomplete .mygit directory).";
        return false;
    }

    std::string configContent;
    if (!FileManager::readFileBinary(getMyGitDir() / "config.txt", configContent, outError)) {
        return false;
    }

    int parsedNextId = 1001;
    if (!parseConfigFile(configContent, parsedNextId, outError)) {
        return false;
    }

    std::vector<std::pair<int, fs::path>> commitFiles;
    std::error_code ec;
    for (fs::directory_iterator it(getCommitsDir(), ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path entryPath = it->path();
        if (entryPath.extension() != ".txt") {
            continue;
        }
        int fileId = -1;
        if (!parseStrictPositiveInt(entryPath.stem().string(), fileId)) {
            outError = "Malformed commit filename in .mygit/commits: " + entryPath.filename().string();
            return false;
        }
        commitFiles.emplace_back(fileId, entryPath);
    }
    if (ec) {
        outError = "Failed scanning .mygit/commits: " + ec.message();
        return false;
    }

    std::sort(commitFiles.begin(), commitFiles.end(),
              [](const std::pair<int, fs::path>& a, const std::pair<int, fs::path>& b) {
                  return a.first < b.first;
              });

    for (const auto& entry : commitFiles) {
        std::string raw;
        if (!FileManager::readFileBinary(entry.second, raw, outError)) {
            commitList_.clear();
            return false;
        }
        Commit commit;
        if (!deserializeCommit(raw, commit, outError)) {
            commitList_.clear();
            outError = "Corrupt commit file '" + entry.second.filename().string() + "': " + outError;
            return false;
        }
        if (commit.id != entry.first) {
            commitList_.clear();
            outError = "Commit file '" + entry.second.filename().string() +
                       "' has mismatched ID=" + std::to_string(commit.id) + ".";
            return false;
        }
        if (commitList_.contains(commit.id)) {
            commitList_.clear();
            outError = "Duplicate commit ID " + std::to_string(commit.id) + " found on disk.";
            return false;
        }
        commitList_.append(commit);
    }

    std::string activeBranch;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), activeBranch, outError)) {
        commitList_.clear();
        return false;
    }
    int tipId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), activeBranch, tipId, outError)) {
        commitList_.clear();
        return false;
    }
    if (tipId != -1 && !commitList_.contains(tipId)) {
        commitList_.clear();
        outError = "Branch '" + activeBranch + "' points to missing commit ID " +
                   std::to_string(tipId) + ".";
        return false;
    }

    std::vector<std::pair<std::string, int>> allBranches;
    if (!BranchManager::listBranches(getMyGitDir(), allBranches, outError)) {
        commitList_.clear();
        return false;
    }
    for (const auto& branchPair : allBranches) {
        if (branchPair.second != -1 && !commitList_.contains(branchPair.second)) {
            commitList_.clear();
            outError = "Branch '" + branchPair.first + "' points to missing commit ID " +
                       std::to_string(branchPair.second) + ".";
            return false;
        }
    }

    if (!stagingArea_.load(getMyGitDir(), outError)) {
        commitList_.clear();
        stagingArea_.resetInMemory();
        return false;
    }

    if (!undoStack_.loadFromFile(getUndoFilePath(), outError)) {
        commitList_.clear();
        stagingArea_.resetInMemory();
        undoStack_.clear();
        return false;
    }

    const int maxLoadedId = commitList_.getMaxId();
    nextCommitId_ = (maxLoadedId >= parsedNextId) ? (maxLoadedId + 1) : parsedNextId;
    return true;
}

bool Repository::isInitialized() const {
    std::error_code ec;
    const fs::path mygitDir = getMyGitDir();
    if (!fs::is_directory(mygitDir, ec) || ec) {
        return false;
    }

    const fs::path requiredDirs[] = {
        getCommitsDir(),
        getSnapshotsDir(),
        getBranchesDir(),
        getStagingDir(),
    };
    for (const auto& dir : requiredDirs) {
        if (!fs::is_directory(dir, ec) || ec) {
            return false;
        }
    }

    const fs::path requiredFiles[] = {
        mygitDir / "config.txt",
        mygitDir / "HEAD.txt",
        mygitDir / "staging_index.txt",
    };
    for (const auto& file : requiredFiles) {
        if (!fs::is_regular_file(file, ec) || ec) {
            return false;
        }
    }
    return true;
}

std::string Repository::getCurrentBranchDisplay() const {
    if (!isInitialized()) {
        return "";
    }
    std::string content;
    std::string err;
    if (!FileManager::readFileBinary(getMyGitDir() / "HEAD.txt", content, err)) {
        return "";
    }
    return trimWhitespace(content);
}

bool Repository::addFile(const std::string& inputPath, std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    std::string relPath;
    if (!FileManager::normalizeRelativePath(rootPath_, inputPath, relPath, outMessage)) {
        return false;
    }

    FileUndoEntry entry;
    entry.relPath = relPath;
    entry.existedBefore = stagingArea_.isStaged(relPath);
    if (entry.existedBefore) {
        std::string readErr;
        if (!FileManager::readFileBinary(
                StagingArea::getStagedFilePath(getMyGitDir(), relPath), entry.oldContent, readErr)) {
            outMessage = readErr;
            return false;
        }
    }

    if (!stagingArea_.stageFile(rootPath_, getMyGitDir(), relPath, outMessage)) {
        return false;
    }

    std::string readNewErr;
    if (FileManager::readFileBinary(
            StagingArea::getStagedFilePath(getMyGitDir(), relPath), entry.newContent, readNewErr)) {
        UndoOperation op;
        op.kind = UndoKind::STAGE_ADD;
        op.description = "add " + relPath;
        op.entries.push_back(std::move(entry));
        undoStack_.push(op);
        std::string saveErr;
        if (!undoStack_.saveToFile(getUndoFilePath(), saveErr)) {
            outMessage = "Staged '" + relPath + "', but failed persisting undo history: " + saveErr;
            return false;
        }
    }

    outMessage = "Staged '" + relPath + "'.";
    return true;
}

bool Repository::unstageFile(const std::string& inputPath, std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    std::string relPath;
    if (!FileManager::normalizeRelativePath(rootPath_, inputPath, relPath, outMessage)) {
        return false;
    }

    FileUndoEntry entry;
    entry.relPath = relPath;
    entry.existedBefore = stagingArea_.isStaged(relPath);
    if (entry.existedBefore) {
        std::string readErr;
        if (!FileManager::readFileBinary(
                StagingArea::getStagedFilePath(getMyGitDir(), relPath), entry.oldContent, readErr)) {
            outMessage = readErr;
            return false;
        }
    }

    if (!stagingArea_.unstageFile(getMyGitDir(), relPath, outMessage)) {
        return false;
    }

    UndoOperation op;
    op.kind = UndoKind::STAGE_REMOVE;
    op.description = "unstage " + relPath;
    op.entries.push_back(std::move(entry));
    undoStack_.push(op);
    std::string saveErr;
    if (!undoStack_.saveToFile(getUndoFilePath(), saveErr)) {
        outMessage = "Unstaged '" + relPath + "', but failed persisting undo history: " + saveErr;
        return false;
    }

    outMessage = "Unstaged '" + relPath + "'.";
    return true;
}

bool Repository::getStatus(std::string& outReport, std::string& outError) const {
    outReport.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    std::string branch;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), branch, outError)) {
        return false;
    }
    int tipId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), branch, tipId, outError)) {
        return false;
    }

    const Commit* tipCommit = (tipId == -1) ? nullptr : commitList_.findById(tipId);
    if (tipId != -1 && tipCommit == nullptr) {
        outError = "Branch tip commit #" + std::to_string(tipId) + " is missing from CommitList.";
        return false;
    }

    std::set<std::string> trackedSet;
    if (tipCommit != nullptr) {
        trackedSet.insert(tipCommit->files.begin(), tipCommit->files.end());
    }

    std::vector<std::string> stagedEntries;
    for (const std::string& relPath : stagingArea_.getStagedFiles()) {
        if (trackedSet.count(relPath) > 0) {
            stagedEntries.push_back("modified: " + relPath);
        } else {
            stagedEntries.push_back("new file: " + relPath);
        }
    }

    std::set<std::string> candidatePaths = trackedSet;
    for (const std::string& relPath : stagingArea_.getStagedFiles()) {
        candidatePaths.insert(relPath);
    }

    std::vector<std::string> unstagedEntries;
    for (const std::string& relPath : candidatePaths) {
        const fs::path workingPath = rootPath_ / fs::path(relPath);
        const fs::path refPath = stagingArea_.isStaged(relPath)
                                     ? StagingArea::getStagedFilePath(getMyGitDir(), relPath)
                                     : (getMyGitDir() / fs::path(tipCommit->snapshotDirectory) /
                                        fs::path(relPath));

        std::error_code ec;
        const fs::file_status st = fs::symlink_status(workingPath, ec);
        if (ec || !fs::exists(st)) {
            unstagedEntries.push_back("deleted:  " + relPath);
            continue;
        }
        if (fs::is_symlink(st) || !fs::is_regular_file(st)) {
            unstagedEntries.push_back("modified: " + relPath);
            continue;
        }

        std::string workingBytes;
        std::string refBytes;
        std::string readErr;
        if (!FileManager::readFileBinary(workingPath, workingBytes, readErr) ||
            !FileManager::readFileBinary(refPath, refBytes, readErr)) {
            outError = readErr;
            return false;
        }
        if (workingBytes != refBytes) {
            unstagedEntries.push_back("modified: " + relPath);
        }
    }

    std::vector<std::string> untrackedEntries;
    std::error_code walkEc;
    for (fs::recursive_directory_iterator it(rootPath_, walkEc), end; !walkEc && it != end;
         it.increment(walkEc)) {
        const fs::path entryPath = it->path();
        if (entryPath.filename() == ".mygit") {
            it.disable_recursion_pending();
            continue;
        }
        std::error_code stEc;
        const fs::file_status st = fs::symlink_status(entryPath, stEc);
        if (stEc || fs::is_symlink(st)) {
            if (fs::is_directory(st)) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!fs::is_regular_file(st)) {
            continue;
        }

        const std::string relPath = entryPath.lexically_relative(rootPath_).generic_string();
        if (trackedSet.count(relPath) == 0 && !stagingArea_.isStaged(relPath)) {
            untrackedEntries.push_back(relPath);
        }
    }
    if (walkEc) {
        outError = "Failed scanning working directory: " + walkEc.message();
        return false;
    }
    std::sort(untrackedEntries.begin(), untrackedEntries.end());

    std::ostringstream oss;
    oss << "On branch " << branch;
    if (tipId == -1) {
        oss << " (no commits yet)\n";
    } else {
        oss << " (at commit #" << tipId << ")\n";
    }

    if (MergeEngine::hasMergeInProgress(getMyGitDir())) {
        MergeState mergeState;
        std::string mergeErr;
        if (!MergeEngine::readMergeState(getMyGitDir(), mergeState, mergeErr)) {
            outError = mergeErr;
            return false;
        }
        oss << "Merge in progress (incoming branch '" << mergeState.incomingBranch
            << "' #" << mergeState.incomingCommitId << ")\n";
        if (!mergeState.conflictedFiles.empty()) {
            oss << "\nConflicted paths:\n";
            for (const std::string& conflictPath : mergeState.conflictedFiles) {
                oss << "  both modified: " << conflictPath
                    << (stagingArea_.isStaged(conflictPath) ? " (staged)" : " (unresolved)")
                    << "\n";
            }
        }
    }

    if (!MergeEngine::hasMergeInProgress(getMyGitDir()) && stagedEntries.empty() &&
        unstagedEntries.empty() && untrackedEntries.empty()) {
        oss << "nothing to commit, working tree clean\n";
        outReport = oss.str();
        return true;
    }

    if (!stagedEntries.empty()) {
        oss << "\nChanges staged for commit:\n";
        for (const std::string& item : stagedEntries) {
            oss << "  " << item << "\n";
        }
    }
    if (!unstagedEntries.empty()) {
        oss << "\nChanges not staged for commit:\n";
        for (const std::string& item : unstagedEntries) {
            oss << "  " << item << "\n";
        }
    }
    if (!untrackedEntries.empty()) {
        oss << "\nUntracked files:\n";
        for (const std::string& item : untrackedEntries) {
            oss << "  " << item << "\n";
        }
    }

    outReport = oss.str();
    return true;
}

bool Repository::createCommit(const std::string& message,
                              int& outCommitId,
                              std::string& outMessage) {
    outCommitId = -1;
    outMessage.clear();

    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }
    if (MergeEngine::hasMergeInProgress(getMyGitDir())) {
        outMessage = "Merge is in progress. Resolve conflicts, stage resolved files, and run "
                     "'mygit merge --continue' (or 'mygit merge --abort').";
        return false;
    }
    if (trimWhitespace(message).empty()) {
        outMessage = "Commit message cannot be empty.";
        return false;
    }
    if (stagingArea_.isEmpty()) {
        outMessage = "Nothing staged to commit. Use 'mygit add <path>' first.";
        return false;
    }

    std::string branch;
    std::string err;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), branch, err)) {
        outMessage = err;
        return false;
    }

    int parent1 = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), branch, parent1, err)) {
        outMessage = err;
        return false;
    }

    const Commit* parentCommit = nullptr;
    if (parent1 != -1) {
        parentCommit = commitList_.findById(parent1);
        if (parentCommit == nullptr) {
            outMessage = "Parent commit #" + std::to_string(parent1) + " not found.";
            return false;
        }
    }

    const int newId = nextCommitId_;
    const fs::path tmpSnapDir = getSnapshotsDir() / (".tmp_" + std::to_string(newId));
    const fs::path finalSnapDir = getSnapshotsDir() / std::to_string(newId);

    std::error_code rmEc;
    fs::remove_all(tmpSnapDir, rmEc);
    if (fs::exists(finalSnapDir, rmEc)) {
        outMessage = "Snapshot directory already exists for commit #" + std::to_string(newId);
        return false;
    }

    auto cleanupTmp = [&tmpSnapDir]() {
        std::error_code cleanEc;
        fs::remove_all(tmpSnapDir, cleanEc);
    };

    if (!FileManager::createDirectory(tmpSnapDir, err)) {
        outMessage = "Failed to prepare snapshot directory: " + err;
        return false;
    }

    std::set<std::string> snapshotFiles;

    if (parentCommit != nullptr) {
        const fs::path parentSnapRoot = getMyGitDir() / fs::path(parentCommit->snapshotDirectory);
        for (const std::string& relPath : parentCommit->files) {
            const fs::path srcFile = parentSnapRoot / fs::path(relPath);
            const fs::path dstFile = tmpSnapDir / fs::path(relPath);
            if (!FileManager::copyFileAtomic(srcFile, dstFile, err)) {
                cleanupTmp();
                outMessage = "Failed copying parent snapshot file '" + relPath + "': " + err;
                return false;
            }
            snapshotFiles.insert(relPath);
        }
    }

    // Process staged files in FIFO order using custom LinkedQueue.
    LinkedQueue<StagedFileTask> stagedQueue;
    for (const std::string& relPath : stagingArea_.getStagedFiles()) {
        stagedQueue.enqueue(
            StagedFileTask{relPath, StagingArea::getStagedFilePath(getMyGitDir(), relPath)});
    }

    StagedFileTask task;
    while (stagedQueue.dequeue(task)) {
        const fs::path dstFile = tmpSnapDir / fs::path(task.relPath);
        if (!FileManager::copyFileAtomic(task.stagedAbsPath, dstFile, err)) {
            cleanupTmp();
            outMessage = "Failed copying staged file '" + task.relPath + "': " + err;
            return false;
        }
        snapshotFiles.insert(task.relPath);
    }

    std::error_code renameEc;
    fs::rename(tmpSnapDir, finalSnapDir, renameEc);
    if (renameEc) {
        cleanupTmp();
        outMessage = "Failed finalizing snapshot directory: " + renameEc.message();
        return false;
    }

    Commit commit;
    commit.id = newId;
    commit.message = message;
    commit.timestamp = FileManager::currentIsoTimestamp();
    commit.firstParentId = parent1;
    commit.secondParentId = -1;
    commit.snapshotDirectory = "snapshots/" + std::to_string(newId);
    commit.files.assign(snapshotFiles.begin(), snapshotFiles.end());

    if (!persistCommitMetadata(commit, err)) {
        outMessage = "Failed saving commit metadata: " + err;
        return false;
    }

    if (!BranchManager::setBranchTip(getMyGitDir(), branch, newId, err)) {
        outMessage = "Failed updating branch pointer '" + branch + "': " + err;
        return false;
    }

    commitList_.append(commit);

    if (!stagingArea_.clear(getMyGitDir(), err)) {
        outMessage = "Commit #" + std::to_string(newId) +
                     " created, but failed to clear staging area: " + err;
        return false;
    }

    outCommitId = newId;
    outMessage = "[" + branch + " " + std::to_string(newId) + "] " + commit.message;
    return true;
}

bool Repository::getLog(std::string& outLog, std::string& outError, LogMode mode) const {
    outLog.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    if (mode == LogMode::ALL) {
        if (commitList_.empty()) {
            outLog = "No commits in repository.\n";
            return true;
        }
        std::ostringstream oss;
        commitList_.displayAll(oss);
        outLog = oss.str();
        return true;
    }

    std::string branch;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), branch, outError)) {
        return false;
    }
    int tipId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), branch, tipId, outError)) {
        return false;
    }

    if (tipId == -1) {
        outLog = "No commits yet on branch '" + branch + "'.\n";
        return true;
    }

    auto appendFormattedCommit = [&](std::ostringstream& oss, const Commit& c, int depth) {
        oss << "Commit #" << c.id;
        if (c.id == tipId) {
            oss << " (HEAD -> " << branch << ")";
        }
        if (depth >= 0) {
            oss << " [depth " << depth << "]";
        }
        oss << "\n"
            << "Date:    " << c.timestamp << "\n"
            << "Parents: ";
        if (c.firstParentId == -1 && c.secondParentId == -1) {
            oss << "none (initial)";
        } else if (c.secondParentId == -1) {
            oss << "#" << c.firstParentId;
        } else {
            oss << "#" << c.firstParentId << ", #" << c.secondParentId << " (merge)";
        }
        oss << "\n"
            << "Message: " << c.message << "\n";
    };

    std::ostringstream oss;
    if (mode == LogMode::FIRST_PARENT) {
        std::unordered_set<int> visited;
        int currId = tipId;
        while (currId != -1) {
            if (!visited.insert(currId).second) {
                outError =
                    "Cycle detected in commit history at commit #" + std::to_string(currId) + ".";
                return false;
            }
            const Commit* c = commitList_.findById(currId);
            if (c == nullptr) {
                outError =
                    "Commit #" + std::to_string(currId) + " referenced in history was not found.";
                return false;
            }
            appendFormattedCommit(oss, *c, -1);
            currId = c->firstParentId;
            if (currId != -1) {
                oss << "\n";
            }
        }
    } else if (mode == LogMode::DFS) {
        const CommitGraph graph(commitList_);
        const std::vector<int> order = graph.dfsAncestors(tipId);
        for (std::size_t i = 0; i < order.size(); ++i) {
            const Commit* c = commitList_.findById(order[i]);
            if (c != nullptr) {
                appendFormattedCommit(oss, *c, -1);
                if (i + 1 < order.size()) {
                    oss << "\n";
                }
            }
        }
    } else if (mode == LogMode::BFS) {
        const CommitGraph graph(commitList_);
        const std::vector<std::pair<int, int>> levels = graph.bfsLevels(tipId);
        for (std::size_t i = 0; i < levels.size(); ++i) {
            const Commit* c = commitList_.findById(levels[i].first);
            if (c != nullptr) {
                appendFormattedCommit(oss, *c, levels[i].second);
                if (i + 1 < levels.size()) {
                    oss << "\n";
                }
            }
        }
    }

    outLog = oss.str();
    return true;
}

bool Repository::showCommit(int commitId, std::string& outDetails, std::string& outError) const {
    outDetails.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    const Commit* c = commitList_.findById(commitId);
    if (c == nullptr) {
        outError = "Commit #" + std::to_string(commitId) + " not found.";
        return false;
    }

    std::vector<std::string> sortedFiles = c->files;
    std::sort(sortedFiles.begin(), sortedFiles.end());

    std::ostringstream oss;
    oss << "Commit #" << c->id << "\n"
        << "Timestamp:    " << c->timestamp << "\n"
        << "FirstParent:  " << c->firstParentId << "\n";
    if (c->secondParentId != -1) {
        oss << "SecondParent: " << c->secondParentId << "\n";
    }
    oss << "Snapshot:     " << c->snapshotDirectory << "\n"
        << "Message:      " << c->message << "\n"
        << "Files (" << sortedFiles.size() << "):\n";

    const fs::path snapRoot = getMyGitDir() / fs::path(c->snapshotDirectory);
    std::error_code ec;
    for (const std::string& relPath : sortedFiles) {
        const fs::path snapFile = snapRoot / fs::path(relPath);
        if (fs::is_regular_file(snapFile, ec) && !ec) {
            const auto sz = fs::file_size(snapFile, ec);
            oss << "  " << relPath << " (" << (ec ? 0ULL : static_cast<unsigned long long>(sz))
                << " bytes)\n";
        } else {
            oss << "  " << relPath << " [missing]\n";
        }
    }

    outDetails = oss.str();
    return true;
}

bool Repository::checkUncommittedChanges(bool& outIsDirty,
                                         std::vector<std::string>& outReasons,
                                         std::string& outError) const {
    outIsDirty = false;
    outReasons.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    for (const std::string& staged : stagingArea_.getStagedFiles()) {
        outReasons.push_back("staged: " + staged);
    }

    std::string branch;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), branch, outError)) {
        return false;
    }
    int tipId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), branch, tipId, outError)) {
        return false;
    }

    if (tipId != -1) {
        const Commit* tipCommit = commitList_.findById(tipId);
        if (tipCommit == nullptr) {
            outError = "Branch tip commit #" + std::to_string(tipId) + " is missing.";
            return false;
        }
        const fs::path snapRoot = getMyGitDir() / fs::path(tipCommit->snapshotDirectory);
        for (const std::string& relPath : tipCommit->files) {
            const fs::path workingFile = rootPath_ / fs::path(relPath);
            std::error_code ec;
            const fs::file_status st = fs::symlink_status(workingFile, ec);
            if (ec || !fs::exists(st)) {
                outReasons.push_back("deleted: " + relPath);
                continue;
            }
            if (fs::is_symlink(st) || !fs::is_regular_file(st)) {
                outReasons.push_back("modified: " + relPath);
                continue;
            }
            std::string workingBytes;
            std::string snapBytes;
            if (!FileManager::readFileBinary(workingFile, workingBytes, outError) ||
                !FileManager::readFileBinary(snapRoot / fs::path(relPath), snapBytes, outError)) {
                return false;
            }
            if (workingBytes != snapBytes) {
                outReasons.push_back("modified: " + relPath);
            }
        }
    }

    outIsDirty = !outReasons.empty();
    return true;
}

bool Repository::restoreCommit(int commitId, bool force, std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    const Commit* target = commitList_.findById(commitId);
    if (target == nullptr) {
        outMessage = "Commit #" + std::to_string(commitId) + " not found.";
        return false;
    }

    const fs::path targetSnapRoot = getMyGitDir() / fs::path(target->snapshotDirectory);

    // Pre-flight validation before touching any working file.
    for (const std::string& relPath : target->files) {
        std::string normalized;
        std::string pathErr;
        if (!FileManager::normalizeRelativePath(rootPath_, relPath, normalized, pathErr) ||
            normalized != relPath) {
            outMessage = "Unsafe path in snapshot #" + std::to_string(commitId) + ": " + relPath;
            return false;
        }
        std::error_code ec;
        if (!fs::is_regular_file(targetSnapRoot / fs::path(relPath), ec) || ec) {
            outMessage = "Snapshot file missing for commit #" + std::to_string(commitId) +
                         ": " + relPath;
            return false;
        }
    }

    if (!force) {
        bool isDirty = false;
        std::vector<std::string> reasons;
        std::string err;
        if (!checkUncommittedChanges(isDirty, reasons, err)) {
            outMessage = err;
            return false;
        }

        // Also check if restoring would overwrite an untracked file in working directory.
        std::set<std::string> tipTracked;
        std::string branch;
        int tipId = -1;
        if (BranchManager::getCurrentBranch(getMyGitDir(), branch, err) &&
            BranchManager::getBranchTip(getMyGitDir(), branch, tipId, err) && tipId != -1) {
            const Commit* tipCommit = commitList_.findById(tipId);
            if (tipCommit != nullptr) {
                tipTracked.insert(tipCommit->files.begin(), tipCommit->files.end());
            }
        }

        for (const std::string& relPath : target->files) {
            if (tipTracked.count(relPath) > 0) {
                continue;
            }
            const fs::path workingFile = rootPath_ / fs::path(relPath);
            std::error_code ec;
            const fs::file_status st = fs::symlink_status(workingFile, ec);
            if (!ec && fs::exists(st)) {
                bool differs = true;
                if (!fs::is_symlink(st) && fs::is_regular_file(st)) {
                    std::string workingBytes;
                    std::string snapBytes;
                    if (FileManager::readFileBinary(workingFile, workingBytes, err) &&
                        FileManager::readFileBinary(targetSnapRoot / fs::path(relPath), snapBytes,
                                                    err)) {
                        differs = (workingBytes != snapBytes);
                    }
                }
                if (differs) {
                    reasons.push_back("untracked overwrite: " + relPath);
                    isDirty = true;
                }
            }
        }

        if (isDirty) {
            std::ostringstream warn;
            warn << "Refusing to restore commit #" << commitId
                 << " because uncommitted or untracked changes would be overwritten:\n";
            for (const std::string& r : reasons) {
                warn << "  - " << r << "\n";
            }
            warn << "Commit your changes or re-run with 'restore " << commitId << " --force'.";
            outMessage = warn.str();
            return false;
        }
    }

    // Capture prior working-tree file contents for undo before overwriting.
    std::vector<FileUndoEntry> restoreEntries;
    restoreEntries.reserve(target->files.size());
    std::string captureErr;
    for (const std::string& relPath : target->files) {
        FileUndoEntry entry;
        entry.relPath = relPath;
        const fs::path workingFile = rootPath_ / fs::path(relPath);
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(workingFile, ec);
        if (!ec && fs::exists(st) && fs::is_regular_file(st)) {
            entry.existedBefore = true;
            if (!FileManager::readFileBinary(workingFile, entry.oldContent, captureErr)) {
                outMessage = "Failed reading working file before restore: " + captureErr;
                return false;
            }
        } else {
            entry.existedBefore = false;
        }
        if (!FileManager::readFileBinary(
                targetSnapRoot / fs::path(relPath), entry.newContent, captureErr)) {
            outMessage = "Failed reading snapshot file before restore: " + captureErr;
            return false;
        }
        restoreEntries.push_back(std::move(entry));
    }

    std::string copyErr;
    for (const std::string& relPath : target->files) {
        if (!FileManager::copyFileAtomic(targetSnapRoot / fs::path(relPath),
                                         rootPath_ / fs::path(relPath), copyErr)) {
            outMessage = "Failed restoring '" + relPath + "': " + copyErr;
            return false;
        }
    }

    UndoOperation restoreOp;
    restoreOp.kind = UndoKind::WORKING_RESTORE;
    restoreOp.description = "restore #" + std::to_string(commitId);
    restoreOp.entries = std::move(restoreEntries);
    undoStack_.push(restoreOp);
    std::string saveErr;
    if (!undoStack_.saveToFile(getUndoFilePath(), saveErr)) {
        outMessage = "Restored commit #" + std::to_string(commitId) +
                     ", but failed saving undo history: " + saveErr;
        return false;
    }

    std::ostringstream ok;
    ok << "Restored " << target->files.size() << " file(s) from commit #" << commitId
       << " into working directory (branch pointer unchanged).";
    outMessage = ok.str();
    return true;
}

bool Repository::undoLastOperation(std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    const UndoOperation* top = undoStack_.peek();
    if (top == nullptr) {
        outMessage = "Nothing to undo.";
        return false;
    }

    std::string err;
    for (const FileUndoEntry& entry : top->entries) {
        std::string normalized;
        if (!FileManager::normalizeRelativePath(rootPath_, entry.relPath, normalized, err) ||
            normalized != entry.relPath) {
            outMessage = "Refusing undo on unsafe path: " + entry.relPath;
            return false;
        }
    }

    if (top->kind == UndoKind::STAGE_ADD) {
        for (const FileUndoEntry& entry : top->entries) {
            if (entry.existedBefore) {
                if (!stagingArea_.restoreStagedBytes(getMyGitDir(), entry.relPath,
                                                     entry.oldContent, err)) {
                    outMessage = "Failed undoing add for '" + entry.relPath + "': " + err;
                    return false;
                }
            } else if (stagingArea_.isStaged(entry.relPath)) {
                if (!stagingArea_.unstageFile(getMyGitDir(), entry.relPath, err)) {
                    outMessage = "Failed undoing add for '" + entry.relPath + "': " + err;
                    return false;
                }
            }
        }
    } else if (top->kind == UndoKind::STAGE_REMOVE) {
        for (const FileUndoEntry& entry : top->entries) {
            if (!stagingArea_.restoreStagedBytes(getMyGitDir(), entry.relPath,
                                                 entry.oldContent, err)) {
                outMessage = "Failed undoing unstage for '" + entry.relPath + "': " + err;
                return false;
            }
        }
    } else if (top->kind == UndoKind::WORKING_RESTORE) {
        for (const FileUndoEntry& entry : top->entries) {
            const fs::path workingFile = rootPath_ / fs::path(entry.relPath);
            if (entry.existedBefore) {
                if (!FileManager::writeFileAtomic(workingFile, entry.oldContent, err)) {
                    outMessage = "Failed reverting '" + entry.relPath + "': " + err;
                    return false;
                }
            } else {
                std::error_code rmEc;
                if (fs::exists(workingFile, rmEc)) {
                    fs::remove(workingFile, rmEc);
                    if (rmEc) {
                        outMessage = "Failed removing '" + entry.relPath + "': " + rmEc.message();
                        return false;
                    }
                    removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
                }
            }
        }
    }

    UndoOperation popped;
    undoStack_.pop(popped);
    if (!undoStack_.saveToFile(getUndoFilePath(), err)) {
        outMessage = "Undid '" + popped.description + "', but failed updating undo file: " + err;
        return false;
    }

    outMessage = "Undid operation: " + popped.description;
    return true;
}

bool Repository::listBranches(std::string& outList, std::string& outError) const {
    outList.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    std::string currentBranch;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), currentBranch, outError)) {
        return false;
    }

    std::vector<std::pair<std::string, int>> branches;
    if (!BranchManager::listBranches(getMyGitDir(), branches, outError)) {
        return false;
    }

    std::ostringstream oss;
    for (const auto& entry : branches) {
        oss << (entry.first == currentBranch ? "* " : "  ") << entry.first;
        if (entry.second == -1) {
            oss << " (no commits)";
        } else {
            oss << " -> #" << entry.second;
        }
        oss << "\n";
    }
    outList = oss.str();
    return true;
}

bool Repository::createBranch(const std::string& branchName, std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    std::string currentBranch;
    std::string err;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), currentBranch, err)) {
        outMessage = err;
        return false;
    }

    int tipId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), currentBranch, tipId, err)) {
        outMessage = err;
        return false;
    }

    if (!BranchManager::createBranch(getMyGitDir(), branchName, tipId, outMessage)) {
        return false;
    }

    outMessage = "Created branch '" + branchName + "' at commit #" + std::to_string(tipId) + ".";
    return true;
}

bool Repository::checkoutBranch(const std::string& targetBranch, std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    std::error_code mergeEc;
    if (fs::exists(getMyGitDir() / "MERGE_HEAD.txt", mergeEc)) {
        outMessage =
            "Cannot checkout while a merge is in progress. Resolve or abort the merge first.";
        return false;
    }

    if (!BranchManager::branchExists(getMyGitDir(), targetBranch)) {
        outMessage = "Branch '" + targetBranch + "' does not exist.";
        return false;
    }

    std::string currentBranch;
    std::string err;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), currentBranch, err)) {
        outMessage = err;
        return false;
    }

    if (targetBranch == currentBranch) {
        outMessage = "Already on branch '" + targetBranch + "'.";
        return true;
    }

    bool isDirty = false;
    std::vector<std::string> reasons;
    if (!checkUncommittedChanges(isDirty, reasons, err)) {
        outMessage = err;
        return false;
    }
    if (isDirty) {
        std::ostringstream warn;
        warn << "Refusing to checkout '" << targetBranch
             << "' because there are uncommitted changes:\n";
        for (const std::string& r : reasons) {
            warn << "  - " << r << "\n";
        }
        warn << "Commit or unstage your changes before switching branches.";
        outMessage = warn.str();
        return false;
    }

    int currentTipId = -1;
    int targetTipId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), currentBranch, currentTipId, err) ||
        !BranchManager::getBranchTip(getMyGitDir(), targetBranch, targetTipId, err)) {
        outMessage = err;
        return false;
    }

    const Commit* currentCommit =
        (currentTipId == -1) ? nullptr : commitList_.findById(currentTipId);
    if (currentTipId != -1 && currentCommit == nullptr) {
        outMessage = "Current branch tip commit #" + std::to_string(currentTipId) + " not found.";
        return false;
    }

    const Commit* targetCommit =
        (targetTipId == -1) ? nullptr : commitList_.findById(targetTipId);
    if (targetTipId != -1 && targetCommit == nullptr) {
        outMessage = "Target branch tip commit #" + std::to_string(targetTipId) + " not found.";
        return false;
    }

    std::set<std::string> currentTracked;
    if (currentCommit != nullptr) {
        currentTracked.insert(currentCommit->files.begin(), currentCommit->files.end());
    }

    std::set<std::string> targetTracked;
    if (targetCommit != nullptr) {
        const fs::path targetSnapRoot =
            getMyGitDir() / fs::path(targetCommit->snapshotDirectory);
        for (const std::string& relPath : targetCommit->files) {
            std::string normalized;
            if (!FileManager::normalizeRelativePath(rootPath_, relPath, normalized, err) ||
                normalized != relPath) {
                outMessage = "Unsafe path in target snapshot: " + relPath;
                return false;
            }
            std::error_code ec;
            if (!fs::is_regular_file(targetSnapRoot / fs::path(relPath), ec) || ec) {
                outMessage = "Missing file in target branch snapshot: " + relPath;
                return false;
            }

            // Refuse if an untracked working file would be overwritten with different contents.
            if (currentTracked.count(relPath) == 0) {
                const fs::path workingFile = rootPath_ / fs::path(relPath);
                const fs::file_status st = fs::symlink_status(workingFile, ec);
                if (!ec && fs::exists(st)) {
                    bool differs = true;
                    if (!fs::is_symlink(st) && fs::is_regular_file(st)) {
                        std::string workingBytes;
                        std::string snapBytes;
                        if (FileManager::readFileBinary(workingFile, workingBytes, err) &&
                            FileManager::readFileBinary(
                                targetSnapRoot / fs::path(relPath), snapBytes, err)) {
                            differs = (workingBytes != snapBytes);
                        }
                    }
                    if (differs) {
                        outMessage = "Refusing to checkout '" + targetBranch +
                                     "': untracked working file '" + relPath +
                                     "' would be overwritten.";
                        return false;
                    }
                }
            }

            targetTracked.insert(relPath);
        }
    }

    // Remove tracked files from current snapshot that are absent in target snapshot.
    for (const std::string& relPath : currentTracked) {
        if (targetTracked.count(relPath) > 0) {
            continue;
        }
        const fs::path workingFile = rootPath_ / fs::path(relPath);
        std::error_code rmEc;
        if (fs::exists(workingFile, rmEc)) {
            fs::remove(workingFile, rmEc);
            if (rmEc) {
                outMessage = "Failed removing tracked file '" + relPath + "': " + rmEc.message();
                return false;
            }
            removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
        }
    }

    // Materialize target branch snapshot files.
    if (targetCommit != nullptr) {
        const fs::path targetSnapRoot =
            getMyGitDir() / fs::path(targetCommit->snapshotDirectory);
        for (const std::string& relPath : targetCommit->files) {
            if (!FileManager::copyFileAtomic(targetSnapRoot / fs::path(relPath),
                                             rootPath_ / fs::path(relPath), err)) {
                outMessage = "Failed restoring '" + relPath + "': " + err;
                return false;
            }
        }
    }

    if (!BranchManager::setCurrentBranch(getMyGitDir(), targetBranch, err)) {
        outMessage = "Restored working files, but failed updating HEAD.txt: " + err;
        return false;
    }

    if (targetTipId == -1) {
        outMessage = "Switched to branch '" + targetBranch + "' (no commits yet).";
    } else {
        outMessage = "Switched to branch '" + targetBranch + "' (at commit #" +
                     std::to_string(targetTipId) + ").";
    }
    return true;
}

bool Repository::diffCommits(int id1, int id2, std::string& outDiff, std::string& outError) const {
    outDiff.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    const Commit* c1 = commitList_.findById(id1);
    if (c1 == nullptr) {
        outError = "Commit #" + std::to_string(id1) + " not found.";
        return false;
    }
    const Commit* c2 = commitList_.findById(id2);
    if (c2 == nullptr) {
        outError = "Commit #" + std::to_string(id2) + " not found.";
        return false;
    }

    return DiffEngine::diffCommits(getMyGitDir(), *c1, *c2, outDiff, outError);
}

bool Repository::mergeBranch(const std::string& targetBranch, std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }
    if (MergeEngine::hasMergeInProgress(getMyGitDir())) {
        outMessage = "A merge is already in progress. Run 'mygit merge --continue' after "
                     "resolving conflicts or 'mygit merge --abort'.";
        return false;
    }

    std::string currentBranch;
    std::string err;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), currentBranch, err)) {
        outMessage = err;
        return false;
    }
    if (!BranchManager::branchExists(getMyGitDir(), targetBranch)) {
        outMessage = "Branch '" + targetBranch + "' does not exist.";
        return false;
    }
    if (targetBranch == currentBranch) {
        outMessage = "Cannot merge branch '" + targetBranch + "' into itself.";
        return false;
    }

    bool isDirty = false;
    std::vector<std::string> dirtyReasons;
    if (!checkUncommittedChanges(isDirty, dirtyReasons, err)) {
        outMessage = err;
        return false;
    }
    if (isDirty) {
        std::ostringstream warn;
        warn << "Refusing to merge '" << targetBranch
             << "' because there are uncommitted changes:\n";
        for (const std::string& r : dirtyReasons) {
            warn << "  - " << r << "\n";
        }
        outMessage = warn.str();
        return false;
    }

    int oursId = -1;
    int theirsId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), currentBranch, oursId, err) ||
        !BranchManager::getBranchTip(getMyGitDir(), targetBranch, theirsId, err)) {
        outMessage = err;
        return false;
    }
    if (oursId == -1 || theirsId == -1) {
        outMessage = "Cannot merge when either branch has no commits.";
        return false;
    }

    const Commit* oursCommit = commitList_.findById(oursId);
    const Commit* theirsCommit = commitList_.findById(theirsId);
    if (oursCommit == nullptr || theirsCommit == nullptr) {
        outMessage = "Branch tip commit missing from CommitList.";
        return false;
    }

    const CommitGraph graph(commitList_);
    const int baseId = graph.findCommonAncestor(oursId, theirsId);

    if (oursId == theirsId || baseId == theirsId) {
        outMessage = "Already up to date.";
        return true;
    }

    auto loadVersion = [&](const Commit* commit, const std::string& relPath,
                           FileVersion& outVer) -> bool {
        outVer = FileVersion{};
        if (commit == nullptr) {
            return true;
        }
        if (std::find(commit->files.begin(), commit->files.end(), relPath) == commit->files.end()) {
            return true;
        }
        const fs::path snapFile =
            getMyGitDir() / fs::path(commit->snapshotDirectory) / fs::path(relPath);
        if (!FileManager::readFileBinary(snapFile, outVer.content, err)) {
            return false;
        }
        outVer.exists = true;
        return true;
    };

    const std::set<std::string> oursSet(oursCommit->files.begin(), oursCommit->files.end());
    const std::set<std::string> theirsSet(theirsCommit->files.begin(), theirsCommit->files.end());

    // Fast-forward merge when current branch tip is a direct ancestor of incoming branch.
    if (baseId == oursId) {
        const fs::path theirsSnapRoot =
            getMyGitDir() / fs::path(theirsCommit->snapshotDirectory);
        for (const std::string& relPath : theirsCommit->files) {
            std::string normalized;
            if (!FileManager::normalizeRelativePath(rootPath_, relPath, normalized, err) ||
                normalized != relPath) {
                outMessage = "Unsafe path in incoming snapshot: " + relPath;
                return false;
            }
            std::error_code ec;
            if (!fs::is_regular_file(theirsSnapRoot / fs::path(relPath), ec) || ec) {
                outMessage = "Missing file in incoming snapshot: " + relPath;
                return false;
            }
            if (oursSet.count(relPath) == 0) {
                const fs::path workingFile = rootPath_ / fs::path(relPath);
                const fs::file_status st = fs::symlink_status(workingFile, ec);
                if (!ec && fs::exists(st)) {
                    bool differs = true;
                    if (!fs::is_symlink(st) && fs::is_regular_file(st)) {
                        std::string workingBytes;
                        std::string snapBytes;
                        if (FileManager::readFileBinary(workingFile, workingBytes, err) &&
                            FileManager::readFileBinary(
                                theirsSnapRoot / fs::path(relPath), snapBytes, err)) {
                            differs = (workingBytes != snapBytes);
                        }
                    }
                    if (differs) {
                        outMessage = "Refusing fast-forward merge: untracked working file '" +
                                     relPath + "' would be overwritten.";
                        return false;
                    }
                }
            }
        }

        for (const std::string& relPath : oursSet) {
            if (theirsSet.count(relPath) == 0) {
                const fs::path workingFile = rootPath_ / fs::path(relPath);
                std::error_code rmEc;
                if (fs::exists(workingFile, rmEc)) {
                    fs::remove(workingFile, rmEc);
                    if (rmEc) {
                        outMessage = "Failed removing '" + relPath + "': " + rmEc.message();
                        return false;
                    }
                    removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
                }
            }
        }

        for (const std::string& relPath : theirsCommit->files) {
            if (!FileManager::copyFileAtomic(theirsSnapRoot / fs::path(relPath),
                                             rootPath_ / fs::path(relPath), err)) {
                outMessage = "Failed fast-forwarding '" + relPath + "': " + err;
                return false;
            }
        }

        if (!BranchManager::setBranchTip(getMyGitDir(), currentBranch, theirsId, err)) {
            outMessage = "Failed advancing branch pointer: " + err;
            return false;
        }

        outMessage = "Fast-forward merged '" + targetBranch + "' into '" + currentBranch +
                     "' (now at commit #" + std::to_string(theirsId) + ").";
        return true;
    }

    // Diverged three-way merge.
    const Commit* baseCommit = (baseId == -1) ? nullptr : commitList_.findById(baseId);
    if (baseId != -1 && baseCommit == nullptr) {
        outMessage = "Common ancestor commit #" + std::to_string(baseId) + " missing.";
        return false;
    }

    std::set<std::string> allPaths;
    if (baseCommit != nullptr) {
        allPaths.insert(baseCommit->files.begin(), baseCommit->files.end());
    }
    allPaths.insert(oursSet.begin(), oursSet.end());
    allPaths.insert(theirsSet.begin(), theirsSet.end());

    struct ResolvedEntry {
        std::string relPath;
        ThreeWayDecision decision = ThreeWayDecision::TAKE_OURS;
        FileVersion oursVer;
        FileVersion theirsVer;
        FileVersion resolvedVer;
    };

    std::vector<ResolvedEntry> entries;
    entries.reserve(allPaths.size());
    std::vector<std::string> conflictedFiles;

    for (const std::string& relPath : allPaths) {
        std::string normalized;
        if (!FileManager::normalizeRelativePath(rootPath_, relPath, normalized, err) ||
            normalized != relPath) {
            outMessage = "Unsafe path during merge: " + relPath;
            return false;
        }

        FileVersion baseVer;
        FileVersion oursVer;
        FileVersion theirsVer;
        if (!loadVersion(baseCommit, relPath, baseVer) ||
            !loadVersion(oursCommit, relPath, oursVer) ||
            !loadVersion(theirsCommit, relPath, theirsVer)) {
            outMessage = err;
            return false;
        }

        const ThreeWayDecision decision =
            MergeEngine::decideThreeWay(baseVer, oursVer, theirsVer);

        ResolvedEntry entry;
        entry.relPath = relPath;
        entry.decision = decision;
        entry.oursVer = std::move(oursVer);
        entry.theirsVer = std::move(theirsVer);

        if (decision == ThreeWayDecision::TAKE_OURS) {
            entry.resolvedVer = entry.oursVer;
        } else if (decision == ThreeWayDecision::TAKE_THEIRS) {
            entry.resolvedVer = entry.theirsVer;
        } else {
            conflictedFiles.push_back(relPath);
        }

        // Pre-flight check untracked collisions for paths not currently tracked by ours.
        if (!entry.oursVer.exists) {
            const fs::path workingFile = rootPath_ / fs::path(relPath);
            std::error_code ec;
            const fs::file_status st = fs::symlink_status(workingFile, ec);
            if (!ec && fs::exists(st)) {
                bool differs = true;
                if (!fs::is_symlink(st) && fs::is_regular_file(st) &&
                    decision != ThreeWayDecision::CONFLICT && entry.resolvedVer.exists) {
                    std::string workingBytes;
                    if (FileManager::readFileBinary(workingFile, workingBytes, err)) {
                        differs = (workingBytes != entry.resolvedVer.content);
                    }
                }
                if (differs) {
                    outMessage = "Refusing merge: untracked working file '" + relPath +
                                 "' would be overwritten.";
                    return false;
                }
            }
        }

        entries.push_back(std::move(entry));
    }

    if (conflictedFiles.empty()) {
        const int newId = nextCommitId_;
        const fs::path tmpSnapDir = getSnapshotsDir() / (".tmp_" + std::to_string(newId));
        const fs::path finalSnapDir = getSnapshotsDir() / std::to_string(newId);

        std::error_code rmEc;
        fs::remove_all(tmpSnapDir, rmEc);
        if (fs::exists(finalSnapDir, rmEc)) {
            outMessage = "Snapshot directory already exists for commit #" + std::to_string(newId);
            return false;
        }

        auto cleanupTmp = [&tmpSnapDir]() {
            std::error_code cleanEc;
            fs::remove_all(tmpSnapDir, cleanEc);
        };

        if (!FileManager::createDirectory(tmpSnapDir, err)) {
            outMessage = "Failed preparing merge snapshot: " + err;
            return false;
        }

        std::vector<std::string> snapshotFiles;
        for (const ResolvedEntry& entry : entries) {
            if (!entry.resolvedVer.exists) {
                continue;
            }
            if (!FileManager::writeFileAtomic(
                    tmpSnapDir / fs::path(entry.relPath), entry.resolvedVer.content, err)) {
                cleanupTmp();
                outMessage = "Failed writing merge snapshot file '" + entry.relPath + "': " + err;
                return false;
            }
            snapshotFiles.push_back(entry.relPath);
        }

        std::error_code renameEc;
        fs::rename(tmpSnapDir, finalSnapDir, renameEc);
        if (renameEc) {
            cleanupTmp();
            outMessage = "Failed finalizing merge snapshot: " + renameEc.message();
            return false;
        }

        Commit mergeCommit;
        mergeCommit.id = newId;
        mergeCommit.message = "Merge branch '" + targetBranch + "' into " + currentBranch;
        mergeCommit.timestamp = FileManager::currentIsoTimestamp();
        mergeCommit.firstParentId = oursId;
        mergeCommit.secondParentId = theirsId;
        mergeCommit.snapshotDirectory = "snapshots/" + std::to_string(newId);
        mergeCommit.files = std::move(snapshotFiles);

        if (!persistCommitMetadata(mergeCommit, err)) {
            outMessage = "Failed saving merge commit metadata: " + err;
            return false;
        }
        if (!BranchManager::setBranchTip(getMyGitDir(), currentBranch, newId, err)) {
            outMessage = "Failed updating branch tip for merge: " + err;
            return false;
        }
        commitList_.append(mergeCommit);

        // Apply clean merge changes to working tree.
        for (const ResolvedEntry& entry : entries) {
            const fs::path workingFile = rootPath_ / fs::path(entry.relPath);
            if (!entry.resolvedVer.exists) {
                if (entry.oursVer.exists) {
                    std::error_code delEc;
                    if (fs::exists(workingFile, delEc)) {
                        fs::remove(workingFile, delEc);
                        if (delEc) {
                            outMessage = "Merge commit #" + std::to_string(newId) +
                                         " created, but failed removing '" + entry.relPath +
                                         "': " + delEc.message();
                            return false;
                        }
                        removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
                    }
                }
            } else if (!entry.oursVer.exists ||
                       entry.oursVer.content != entry.resolvedVer.content) {
                if (!FileManager::writeFileAtomic(workingFile, entry.resolvedVer.content, err)) {
                    outMessage = "Merge commit #" + std::to_string(newId) +
                                 " created, but failed updating working file '" + entry.relPath +
                                 "': " + err;
                    return false;
                }
            }
        }

        outMessage = "Merged branch '" + targetBranch + "' into '" + currentBranch +
                     "' (merge commit #" + std::to_string(newId) + ").";
        return true;
    }

    // Conflicts detected: materialize cleanly merged changes + conflict markers, and save MERGE_HEAD.
    for (const ResolvedEntry& entry : entries) {
        const fs::path workingFile = rootPath_ / fs::path(entry.relPath);
        if (entry.decision == ThreeWayDecision::TAKE_THEIRS) {
            if (!entry.resolvedVer.exists) {
                std::error_code delEc;
                if (fs::exists(workingFile, delEc)) {
                    fs::remove(workingFile, delEc);
                    removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
                }
            } else {
                if (!FileManager::writeFileAtomic(workingFile, entry.resolvedVer.content, err) ||
                    !stagingArea_.stageFile(rootPath_, getMyGitDir(), entry.relPath, err)) {
                    outMessage = "Failed applying clean merge file '" + entry.relPath + "': " + err;
                    return false;
                }
            }
        } else if (entry.decision == ThreeWayDecision::CONFLICT) {
            if (entry.oursVer.exists && entry.theirsVer.exists &&
                !FileManager::isBinaryContent(entry.oursVer.content) &&
                !FileManager::isBinaryContent(entry.theirsVer.content)) {
                const std::string marked = MergeEngine::buildConflictContent(
                    currentBranch, entry.oursVer.content, targetBranch, entry.theirsVer.content);
                if (!FileManager::writeFileAtomic(workingFile, marked, err)) {
                    outMessage =
                        "Failed writing conflict markers to '" + entry.relPath + "': " + err;
                    return false;
                }
            } else if (!entry.oursVer.exists && entry.theirsVer.exists) {
                if (!FileManager::writeFileAtomic(workingFile, entry.theirsVer.content, err)) {
                    outMessage =
                        "Failed writing incoming conflicted file '" + entry.relPath + "': " + err;
                    return false;
                }
            }
        }
    }

    MergeState state;
    state.incomingBranch = targetBranch;
    state.incomingCommitId = theirsId;
    state.baseCommitId = baseId;
    state.conflictedFiles = conflictedFiles;
    if (!MergeEngine::writeMergeState(getMyGitDir(), state, err)) {
        outMessage = "Failed saving merge state: " + err;
        return false;
    }

    std::ostringstream oss;
    oss << "Merge conflict detected while merging '" << targetBranch << "' into '" << currentBranch
        << "'.\nConflicted file(s):\n";
    for (const std::string& p : conflictedFiles) {
        oss << "  - " << p << "\n";
    }
    oss << "Edit the conflicted file(s) manually, stage them with 'mygit add <path>', and run "
        << "'mygit merge --continue' (or 'mygit merge --abort' to cancel).";
    outMessage = oss.str();
    return false;
}

bool Repository::mergeContinue(std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }
    if (!MergeEngine::hasMergeInProgress(getMyGitDir())) {
        outMessage = "No merge in progress.";
        return false;
    }

    MergeState state;
    std::string err;
    if (!MergeEngine::readMergeState(getMyGitDir(), state, err)) {
        outMessage = err;
        return false;
    }

    std::string currentBranch;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), currentBranch, err)) {
        outMessage = err;
        return false;
    }

    int oursId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), currentBranch, oursId, err)) {
        outMessage = err;
        return false;
    }

    const Commit* oursCommit = commitList_.findById(oursId);
    const Commit* incomingCommit = commitList_.findById(state.incomingCommitId);
    if (oursCommit == nullptr || incomingCommit == nullptr) {
        outMessage = "Parent commit referenced by MERGE_HEAD.txt not found.";
        return false;
    }

    // Verify all conflicted files are staged and contain no leftover conflict markers.
    for (const std::string& conflictPath : state.conflictedFiles) {
        if (!stagingArea_.isStaged(conflictPath)) {
            outMessage = "Conflicted file '" + conflictPath +
                         "' has not been staged. Resolve it and run 'mygit add " + conflictPath +
                         "'.";
            return false;
        }
        std::string stagedBytes;
        if (!FileManager::readFileBinary(
                StagingArea::getStagedFilePath(getMyGitDir(), conflictPath), stagedBytes, err)) {
            outMessage = err;
            return false;
        }
        if (MergeEngine::containsConflictMarkers(stagedBytes)) {
            outMessage = "Conflicted file '" + conflictPath +
                         "' still contains conflict markers (<<<<<<< / ======= / >>>>>>>).";
            return false;
        }
    }

    const int newId = nextCommitId_;
    const fs::path tmpSnapDir = getSnapshotsDir() / (".tmp_" + std::to_string(newId));
    const fs::path finalSnapDir = getSnapshotsDir() / std::to_string(newId);

    std::error_code rmEc;
    fs::remove_all(tmpSnapDir, rmEc);
    if (fs::exists(finalSnapDir, rmEc)) {
        outMessage = "Snapshot directory already exists for commit #" + std::to_string(newId);
        return false;
    }

    auto cleanupTmp = [&tmpSnapDir]() {
        std::error_code cleanEc;
        fs::remove_all(tmpSnapDir, cleanEc);
    };

    if (!FileManager::createDirectory(tmpSnapDir, err)) {
        outMessage = "Failed preparing merge snapshot: " + err;
        return false;
    }

    std::set<std::string> snapshotFiles;
    const fs::path oursSnapRoot = getMyGitDir() / fs::path(oursCommit->snapshotDirectory);
    for (const std::string& relPath : oursCommit->files) {
        if (stagingArea_.isStaged(relPath)) {
            continue;
        }
        std::error_code exEc;
        if (!fs::is_regular_file(rootPath_ / fs::path(relPath), exEc) || exEc) {
            // File was cleanly deleted by the incoming merge branch.
            continue;
        }
        if (!FileManager::copyFileAtomic(
                oursSnapRoot / fs::path(relPath), tmpSnapDir / fs::path(relPath), err)) {
            cleanupTmp();
            outMessage = "Failed copying file '" + relPath + "': " + err;
            return false;
        }
        snapshotFiles.insert(relPath);
    }

    LinkedQueue<StagedFileTask> stagedQueue;
    for (const std::string& relPath : stagingArea_.getStagedFiles()) {
        stagedQueue.enqueue(
            StagedFileTask{relPath, StagingArea::getStagedFilePath(getMyGitDir(), relPath)});
    }
    StagedFileTask task;
    while (stagedQueue.dequeue(task)) {
        if (!FileManager::copyFileAtomic(
                task.stagedAbsPath, tmpSnapDir / fs::path(task.relPath), err)) {
            cleanupTmp();
            outMessage = "Failed copying staged file '" + task.relPath + "': " + err;
            return false;
        }
        snapshotFiles.insert(task.relPath);
    }

    std::error_code renameEc;
    fs::rename(tmpSnapDir, finalSnapDir, renameEc);
    if (renameEc) {
        cleanupTmp();
        outMessage = "Failed finalizing merge snapshot: " + renameEc.message();
        return false;
    }

    Commit mergeCommit;
    mergeCommit.id = newId;
    mergeCommit.message = "Merge branch '" + state.incomingBranch + "' into " + currentBranch;
    mergeCommit.timestamp = FileManager::currentIsoTimestamp();
    mergeCommit.firstParentId = oursId;
    mergeCommit.secondParentId = state.incomingCommitId;
    mergeCommit.snapshotDirectory = "snapshots/" + std::to_string(newId);
    mergeCommit.files.assign(snapshotFiles.begin(), snapshotFiles.end());

    if (!persistCommitMetadata(mergeCommit, err)) {
        outMessage = "Failed saving merge commit metadata: " + err;
        return false;
    }
    if (!BranchManager::setBranchTip(getMyGitDir(), currentBranch, newId, err)) {
        outMessage = "Failed updating branch tip: " + err;
        return false;
    }

    commitList_.append(mergeCommit);

    if (!stagingArea_.clear(getMyGitDir(), err)) {
        outMessage = "Merge commit #" + std::to_string(newId) +
                     " created, but failed clearing staging: " + err;
        return false;
    }
    if (!MergeEngine::clearMergeState(getMyGitDir(), err)) {
        outMessage = "Merge commit #" + std::to_string(newId) +
                     " created, but failed removing MERGE_HEAD.txt: " + err;
        return false;
    }

    outMessage = "Completed merge of '" + state.incomingBranch + "' into '" + currentBranch +
                 "' (merge commit #" + std::to_string(newId) + ").";
    return true;
}

bool Repository::mergeAbort(std::string& outMessage) {
    outMessage.clear();
    if (!isInitialized()) {
        outMessage = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }
    if (!MergeEngine::hasMergeInProgress(getMyGitDir())) {
        outMessage = "No merge in progress to abort.";
        return false;
    }

    std::string currentBranch;
    std::string err;
    if (!BranchManager::getCurrentBranch(getMyGitDir(), currentBranch, err)) {
        outMessage = err;
        return false;
    }
    int oursId = -1;
    if (!BranchManager::getBranchTip(getMyGitDir(), currentBranch, oursId, err)) {
        outMessage = err;
        return false;
    }
    const Commit* oursCommit = (oursId == -1) ? nullptr : commitList_.findById(oursId);
    if (oursCommit == nullptr) {
        outMessage = "Current branch tip commit missing; cannot abort cleanly.";
        return false;
    }

    const std::set<std::string> oursTracked(oursCommit->files.begin(), oursCommit->files.end());

    // Remove newly added incoming files that were staged during the aborted merge.
    for (const std::string& stagedPath : stagingArea_.getStagedFiles()) {
        if (oursTracked.count(stagedPath) == 0) {
            const fs::path workingFile = rootPath_ / fs::path(stagedPath);
            std::error_code rmEc;
            if (fs::exists(workingFile, rmEc)) {
                fs::remove(workingFile, rmEc);
                if (rmEc) {
                    outMessage = "Failed removing staged incoming file '" + stagedPath +
                                 "': " + rmEc.message();
                    return false;
                }
                removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
            }
        }
    }

    // Also remove any incoming conflicted added file not in oursCommit (even if unstaged).
    MergeState state;
    if (MergeEngine::readMergeState(getMyGitDir(), state, err)) {
        for (const std::string& conflictPath : state.conflictedFiles) {
            if (oursTracked.count(conflictPath) == 0) {
                const fs::path workingFile = rootPath_ / fs::path(conflictPath);
                std::error_code rmEc;
                if (fs::exists(workingFile, rmEc)) {
                    fs::remove(workingFile, rmEc);
                    removeEmptyParentsWithinRoot(rootPath_, workingFile.parent_path());
                }
            }
        }
    }

    const fs::path oursSnapRoot = getMyGitDir() / fs::path(oursCommit->snapshotDirectory);
    for (const std::string& relPath : oursCommit->files) {
        if (!FileManager::copyFileAtomic(
                oursSnapRoot / fs::path(relPath), rootPath_ / fs::path(relPath), err)) {
            outMessage = "Failed restoring '" + relPath + "' during merge abort: " + err;
            return false;
        }
    }

    if (!stagingArea_.clear(getMyGitDir(), err)) {
        outMessage = "Restored working files, but failed clearing staging: " + err;
        return false;
    }
    if (!MergeEngine::clearMergeState(getMyGitDir(), err)) {
        outMessage = "Restored working files, but failed removing MERGE_HEAD.txt: " + err;
        return false;
    }

    outMessage = "Aborted merge and restored working tree to '" + currentBranch +
                 "' (commit #" + std::to_string(oursId) + ").";
    return true;
}

bool Repository::renderFileTree(std::string& outTree, std::string& outError) const {
    outTree.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }

    FileTree tree;
    if (!tree.buildFromDirectory(rootPath_, outError)) {
        return false;
    }

    std::ostringstream oss;
    tree.printTree(oss);
    outTree = oss.str();
    return true;
}

bool Repository::findInFileTree(const std::string& targetName,
                                std::string& outResult,
                                std::string& outError) const {
    outResult.clear();
    outError.clear();

    if (!isInitialized()) {
        outError = "Not a MyGit repository. Run 'mygit init' first.";
        return false;
    }
    if (targetName.empty()) {
        outError = "Search name cannot be empty.";
        return false;
    }

    FileTree tree;
    if (!tree.buildFromDirectory(rootPath_, outError)) {
        return false;
    }

    const std::vector<std::string> matches = tree.findByName(targetName);
    if (matches.empty()) {
        outResult = "No matching file or directory named '" + targetName + "' found.\n";
        return true;
    }

    std::ostringstream oss;
    oss << "Found " << matches.size() << " match(es) for '" << targetName << "':\n";
    for (const std::string& path : matches) {
        oss << "  " << path << "\n";
    }
    outResult = oss.str();
    return true;
}

bool Repository::persistCommitMetadata(const Commit& commit, std::string& outError) {
    outError.clear();
    if (!isInitialized()) {
        outError = "Repository is not initialized.";
        return false;
    }
    if (commit.id <= 0) {
        outError = "Cannot persist commit with non-positive ID.";
        return false;
    }

    const fs::path commitFile = getCommitsDir() / (std::to_string(commit.id) + ".txt");
    if (!FileManager::writeFileAtomic(commitFile, serializeCommit(commit), outError)) {
        return false;
    }

    const int updatedNextId = std::max(nextCommitId_, commit.id + 1);
    const std::string configContent =
        "VERSION=1\nNEXT_ID=" + std::to_string(updatedNextId) + "\n";
    if (!FileManager::writeFileAtomic(getMyGitDir() / "config.txt", configContent, outError)) {
        return false;
    }

    nextCommitId_ = updatedNextId;
    return true;
}

bool Repository::recordCommit(const Commit& commit, std::string& outError) {
    outError.clear();
    if (!isInitialized()) {
        outError = "Repository is not initialized.";
        return false;
    }
    if (commit.id <= 0) {
        outError = "Commit ID must be positive.";
        return false;
    }
    if (commitList_.contains(commit.id)) {
        outError = "Duplicate commit ID: " + std::to_string(commit.id);
        return false;
    }
    if (!persistCommitMetadata(commit, outError)) {
        return false;
    }
    commitList_.append(commit);
    return true;
}

const CommitList& Repository::getCommitList() const {
    return commitList_;
}

const StagingArea& Repository::getStagingArea() const {
    return stagingArea_;
}

const UndoStack& Repository::getUndoStack() const {
    return undoStack_;
}

int Repository::getNextCommitId() const {
    return nextCommitId_;
}

const fs::path& Repository::getRootPath() const {
    return rootPath_;
}

fs::path Repository::getMyGitDir() const {
    return rootPath_ / ".mygit";
}

fs::path Repository::getCommitsDir() const {
    return getMyGitDir() / "commits";
}

fs::path Repository::getSnapshotsDir() const {
    return getMyGitDir() / "snapshots";
}

fs::path Repository::getBranchesDir() const {
    return getMyGitDir() / "branches";
}

fs::path Repository::getStagingDir() const {
    return getMyGitDir() / "staging";
}

fs::path Repository::getUndoFilePath() const {
    return getMyGitDir() / "undo.txt";
}

}  // namespace mygit
