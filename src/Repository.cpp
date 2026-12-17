#include "Repository.h"

#include "FileManager.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <system_error>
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
    nextCommitId_ = 1001;
    outMessage = "Initialized empty MyGit repository in " + mygitDir.string();
    return true;
}

bool Repository::load(std::string& outError) {
    outError.clear();
    commitList_.clear();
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

}  // namespace mygit
