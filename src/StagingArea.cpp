#include "StagingArea.h"

#include "FileManager.h"

#include <sstream>
#include <system_error>

namespace mygit {

namespace fs = std::filesystem;

namespace {

void removeEmptyParentDirs(const fs::path& stopRoot, fs::path dir) {
    std::error_code ec;
    while (!dir.empty() && dir != stopRoot) {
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

bool StagingArea::load(const fs::path& mygitDir, std::string& outError) {
    outError.clear();
    stagedFiles_.clear();

    const fs::path indexPath = mygitDir / "staging_index.txt";
    std::string content;
    if (!FileManager::readFileBinary(indexPath, content, outError)) {
        return false;
    }

    std::set<std::string> loaded;
    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }

        std::string relPath;
        std::string err;
        if (!FileManager::unescapeField(line, relPath, err) || relPath.empty()) {
            outError = "Corrupt staging_index.txt entry: " + (err.empty() ? "empty path" : err);
            return false;
        }

        const fs::path stagedFile = getStagedFilePath(mygitDir, relPath);
        std::error_code ec;
        if (!fs::is_regular_file(stagedFile, ec) || ec) {
            outError = "Missing staged copy for '" + relPath + "' in .mygit/staging/.";
            return false;
        }

        loaded.insert(relPath);
    }

    stagedFiles_ = std::move(loaded);
    return true;
}

bool StagingArea::saveIndex(const fs::path& mygitDir, std::string& outError) const {
    std::ostringstream oss;
    for (const std::string& relPath : stagedFiles_) {
        oss << FileManager::escapeField(relPath) << "\n";
    }
    return FileManager::writeFileAtomic(mygitDir / "staging_index.txt", oss.str(), outError);
}

bool StagingArea::stageFile(const fs::path& repoRoot,
                            const fs::path& mygitDir,
                            const std::string& relPath,
                            std::string& outError) {
    outError.clear();
    const fs::path workingFile = repoRoot / fs::path(relPath);

    std::error_code ec;
    const fs::file_status st = fs::symlink_status(workingFile, ec);
    if (ec || !fs::exists(st)) {
        outError = "File does not exist: " + relPath;
        return false;
    }
    if (fs::is_symlink(st)) {
        outError = "Symbolic links cannot be staged: " + relPath;
        return false;
    }
    if (!fs::is_regular_file(st)) {
        outError = "Path is not a regular file: " + relPath;
        return false;
    }

    const fs::path stagedDest = getStagedFilePath(mygitDir, relPath);
    if (!FileManager::copyFileAtomic(workingFile, stagedDest, outError)) {
        return false;
    }

    const bool wasAlreadyStaged = isStaged(relPath);
    stagedFiles_.insert(relPath);
    if (!saveIndex(mygitDir, outError)) {
        if (!wasAlreadyStaged) {
            stagedFiles_.erase(relPath);
        }
        return false;
    }
    return true;
}

bool StagingArea::unstageFile(const fs::path& mygitDir,
                              const std::string& relPath,
                              std::string& outError) {
    outError.clear();
    if (!isStaged(relPath)) {
        outError = "File is not currently staged: " + relPath;
        return false;
    }

    const fs::path stagingRoot = mygitDir / "staging";
    const fs::path stagedFile = getStagedFilePath(mygitDir, relPath);
    std::error_code ec;
    if (fs::exists(stagedFile, ec)) {
        fs::remove(stagedFile, ec);
        if (ec) {
            outError = "Failed to remove staged file '" + relPath + "': " + ec.message();
            return false;
        }
        removeEmptyParentDirs(stagingRoot, stagedFile.parent_path());
    }

    stagedFiles_.erase(relPath);
    if (!saveIndex(mygitDir, outError)) {
        return false;
    }
    return true;
}

bool StagingArea::restoreStagedBytes(const fs::path& mygitDir,
                                     const std::string& relPath,
                                     const std::string& content,
                                     std::string& outError) {
    outError.clear();
    const fs::path stagedDest = getStagedFilePath(mygitDir, relPath);
    if (!FileManager::writeFileAtomic(stagedDest, content, outError)) {
        return false;
    }

    const bool wasAlreadyStaged = isStaged(relPath);
    stagedFiles_.insert(relPath);
    if (!saveIndex(mygitDir, outError)) {
        if (!wasAlreadyStaged) {
            stagedFiles_.erase(relPath);
        }
        return false;
    }
    return true;
}

bool StagingArea::clear(const fs::path& mygitDir, std::string& outError) {
    outError.clear();
    const fs::path stagingRoot = mygitDir / "staging";

    std::error_code ec;
    if (fs::exists(stagingRoot, ec)) {
        for (fs::directory_iterator it(stagingRoot, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code rmEc;
            fs::remove_all(it->path(), rmEc);
            if (rmEc) {
                outError = "Failed to clean staging directory: " + rmEc.message();
                return false;
            }
        }
        if (ec) {
            outError = "Failed to inspect staging directory: " + ec.message();
            return false;
        }
    }

    stagedFiles_.clear();
    return saveIndex(mygitDir, outError);
}

void StagingArea::resetInMemory() {
    stagedFiles_.clear();
}

bool StagingArea::isStaged(const std::string& relPath) const {
    return stagedFiles_.find(relPath) != stagedFiles_.end();
}

bool StagingArea::isEmpty() const {
    return stagedFiles_.empty();
}

std::size_t StagingArea::size() const {
    return stagedFiles_.size();
}

std::vector<std::string> StagingArea::getStagedFiles() const {
    return std::vector<std::string>(stagedFiles_.begin(), stagedFiles_.end());
}

fs::path StagingArea::getStagedFilePath(const fs::path& mygitDir, const std::string& relPath) {
    return mygitDir / "staging" / fs::path(relPath);
}

}  // namespace mygit
