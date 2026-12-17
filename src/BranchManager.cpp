#include "BranchManager.h"

#include "FileManager.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <system_error>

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

bool parseTipId(const std::string& text, int& outId) {
    if (text.empty()) {
        return false;
    }
    errno = 0;
    char* endPtr = nullptr;
    const long parsed = std::strtol(text.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == text.c_str() || *endPtr != '\0') {
        return false;
    }
    if (parsed < -1 || parsed == 0 || parsed > std::numeric_limits<int>::max()) {
        return false;
    }
    outId = static_cast<int>(parsed);
    return true;
}

fs::path branchFilePath(const fs::path& mygitDir, const std::string& branchName) {
    return mygitDir / "branches" / (branchName + ".txt");
}

}  // namespace

bool BranchManager::isValidBranchName(const std::string& name, std::string& outError) {
    outError.clear();
    if (name.empty()) {
        outError = "Branch name cannot be empty.";
        return false;
    }
    if (name.size() > 64) {
        outError = "Branch name exceeds maximum length of 64 characters.";
        return false;
    }
    if (name == "HEAD") {
        outError = "Branch name cannot be 'HEAD'.";
        return false;
    }
    if (name[0] == '.' || name[0] == '-') {
        outError = "Branch name cannot start with '.' or '-'.";
        return false;
    }
    if (name.find("..") != std::string::npos) {
        outError = "Branch name cannot contain '..'.";
        return false;
    }
    for (char ch : name) {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (!std::isalnum(uch) && ch != '.' && ch != '_' && ch != '-') {
            outError = "Branch name '" + name +
                       "' contains invalid character(s); allowed: [A-Za-z0-9._-].";
            return false;
        }
    }
    return true;
}

bool BranchManager::getCurrentBranch(const fs::path& mygitDir,
                                     std::string& outBranchName,
                                     std::string& outError) {
    outBranchName.clear();
    outError.clear();

    std::string raw;
    if (!FileManager::readFileBinary(mygitDir / "HEAD.txt", raw, outError)) {
        outError = "Failed to read HEAD.txt: " + outError;
        return false;
    }

    const std::string trimmed = trimWhitespace(raw);
    if (trimmed.empty() || trimmed.find('/') != std::string::npos ||
        trimmed.find('\\') != std::string::npos || trimmed.find("..") != std::string::npos) {
        outError = "Corrupt or invalid branch name in HEAD.txt.";
        return false;
    }

    outBranchName = trimmed;
    return true;
}

bool BranchManager::setCurrentBranch(const fs::path& mygitDir,
                                     const std::string& branchName,
                                     std::string& outError) {
    outError.clear();
    if (branchName.empty()) {
        outError = "Branch name cannot be empty.";
        return false;
    }
    return FileManager::writeFileAtomic(mygitDir / "HEAD.txt", branchName + "\n", outError);
}

bool BranchManager::branchExists(const fs::path& mygitDir, const std::string& branchName) {
    if (branchName.empty() || branchName.find('/') != std::string::npos ||
        branchName.find('\\') != std::string::npos || branchName.find("..") != std::string::npos) {
        return false;
    }
    std::error_code ec;
    return fs::is_regular_file(branchFilePath(mygitDir, branchName), ec) && !ec;
}

bool BranchManager::getBranchTip(const fs::path& mygitDir,
                                 const std::string& branchName,
                                 int& outCommitId,
                                 std::string& outError) {
    outError.clear();
    if (!branchExists(mygitDir, branchName)) {
        outError = "Branch does not exist: " + branchName;
        return false;
    }

    std::string raw;
    if (!FileManager::readFileBinary(branchFilePath(mygitDir, branchName), raw, outError)) {
        return false;
    }

    const std::string trimmed = trimWhitespace(raw);
    if (!parseTipId(trimmed, outCommitId)) {
        outError = "Corrupt branch pointer in '" + branchName + ".txt'.";
        return false;
    }
    return true;
}

bool BranchManager::setBranchTip(const fs::path& mygitDir,
                                 const std::string& branchName,
                                 int commitId,
                                 std::string& outError) {
    outError.clear();
    if (commitId < -1 || commitId == 0) {
        outError = "Invalid commit ID for branch tip.";
        return false;
    }
    if (branchName.empty()) {
        outError = "Branch name cannot be empty.";
        return false;
    }
    return FileManager::writeFileAtomic(branchFilePath(mygitDir, branchName),
                                        std::to_string(commitId) + "\n", outError);
}

bool BranchManager::listBranches(const fs::path& mygitDir,
                                 std::vector<std::pair<std::string, int>>& outBranches,
                                 std::string& outError) {
    outBranches.clear();
    outError.clear();

    const fs::path branchesDir = mygitDir / "branches";
    std::error_code ec;
    if (!fs::is_directory(branchesDir, ec) || ec) {
        outError = "Missing .mygit/branches directory.";
        return false;
    }

    for (fs::directory_iterator it(branchesDir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path entryPath = it->path();
        if (entryPath.extension() != ".txt") {
            continue;
        }
        const std::string branchName = entryPath.stem().string();
        if (!isValidBranchName(branchName, outError)) {
            outError = "Malformed branch file '" + entryPath.filename().string() + "': " + outError;
            outBranches.clear();
            return false;
        }
        int tipId = -1;
        if (!getBranchTip(mygitDir, branchName, tipId, outError)) {
            outBranches.clear();
            return false;
        }
        outBranches.emplace_back(branchName, tipId);
    }
    if (ec) {
        outBranches.clear();
        outError = "Failed scanning .mygit/branches: " + ec.message();
        return false;
    }

    std::sort(outBranches.begin(), outBranches.end(),
              [](const std::pair<std::string, int>& a, const std::pair<std::string, int>& b) {
                  return a.first < b.first;
              });
    return true;
}

bool BranchManager::createBranch(const fs::path& mygitDir,
                                 const std::string& branchName,
                                 int tipCommitId,
                                 std::string& outError) {
    outError.clear();
    if (!isValidBranchName(branchName, outError)) {
        return false;
    }
    if (branchExists(mygitDir, branchName)) {
        outError = "Branch '" + branchName + "' already exists.";
        return false;
    }
    if (tipCommitId == -1) {
        outError = "Cannot create branch before the initial commit.";
        return false;
    }
    if (tipCommitId <= 0) {
        outError = "Invalid commit ID for new branch.";
        return false;
    }
    return setBranchTip(mygitDir, branchName, tipCommitId, outError);
}

}  // namespace mygit
