#include "MergeEngine.h"

#include "FileManager.h"

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <system_error>

namespace mygit {

namespace fs = std::filesystem;

namespace {

bool parseMergeInt(const std::string& text, int minAllowed, int& outValue) {
    if (text.empty() || text[0] == ' ' || text[0] == '\t') {
        return false;
    }
    errno = 0;
    char* endPtr = nullptr;
    const long parsed = std::strtol(text.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == text.c_str() || *endPtr != '\0') {
        return false;
    }
    if (parsed < minAllowed || parsed > std::numeric_limits<int>::max()) {
        return false;
    }
    outValue = static_cast<int>(parsed);
    return true;
}

fs::path mergeHeadPath(const fs::path& mygitDir) {
    return mygitDir / "MERGE_HEAD.txt";
}

}  // namespace

ThreeWayDecision MergeEngine::decideThreeWay(const FileVersion& base,
                                             const FileVersion& ours,
                                             const FileVersion& theirs) {
    if (ours == theirs) {
        return ThreeWayDecision::TAKE_OURS;
    }
    if (ours == base && theirs != base) {
        return ThreeWayDecision::TAKE_THEIRS;
    }
    if (theirs == base && ours != base) {
        return ThreeWayDecision::TAKE_OURS;
    }
    return ThreeWayDecision::CONFLICT;
}

std::string MergeEngine::buildConflictContent(const std::string& currentBranch,
                                              const std::string& oursContent,
                                              const std::string& incomingBranch,
                                              const std::string& theirsContent) {
    std::ostringstream oss;
    oss << "<<<<<<< " << currentBranch << "\n"
        << oursContent;
    if (!oursContent.empty() && oursContent.back() != '\n') {
        oss << "\n";
    }
    oss << "=======\n"
        << theirsContent;
    if (!theirsContent.empty() && theirsContent.back() != '\n') {
        oss << "\n";
    }
    oss << ">>>>>>> " << incomingBranch << "\n";
    return oss.str();
}

bool MergeEngine::containsConflictMarkers(const std::string& content) {
    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("<<<<<<< ", 0) == 0 || line == "=======" ||
            line.rfind(">>>>>>> ", 0) == 0) {
            return true;
        }
    }
    return false;
}

bool MergeEngine::hasMergeInProgress(const fs::path& mygitDir) {
    std::error_code ec;
    return fs::is_regular_file(mergeHeadPath(mygitDir), ec) && !ec;
}

bool MergeEngine::writeMergeState(const fs::path& mygitDir,
                                  const MergeState& state,
                                  std::string& outError) {
    outError.clear();
    if (state.incomingBranch.empty() || state.incomingCommitId <= 0 || state.baseCommitId < -1) {
        outError = "Invalid MergeState fields.";
        return false;
    }

    std::ostringstream oss;
    oss << "VERSION=1\n"
        << "INCOMING_BRANCH=" << FileManager::escapeField(state.incomingBranch) << "\n"
        << "INCOMING_ID=" << state.incomingCommitId << "\n"
        << "BASE_ID=" << state.baseCommitId << "\n"
        << "CONFLICT_COUNT=" << state.conflictedFiles.size() << "\n";
    for (const std::string& path : state.conflictedFiles) {
        oss << "CONFLICT=" << FileManager::escapeField(path) << "\n";
    }
    return FileManager::writeFileAtomic(mergeHeadPath(mygitDir), oss.str(), outError);
}

bool MergeEngine::readMergeState(const fs::path& mygitDir,
                                 MergeState& outState,
                                 std::string& outError) {
    outState = MergeState{};
    outError.clear();

    std::string raw;
    if (!FileManager::readFileBinary(mergeHeadPath(mygitDir), raw, outError)) {
        return false;
    }

    bool hasVersion = false;
    bool hasBranch = false;
    bool hasIncomingId = false;
    bool hasBaseId = false;
    bool hasConflictCount = false;
    int version = 0;
    int conflictCount = -1;

    std::istringstream iss(raw);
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
            outError = "Malformed MERGE_HEAD.txt at line " + std::to_string(lineNumber) + ".";
            return false;
        }
        const std::string key = line.substr(0, eqPos);
        const std::string val = line.substr(eqPos + 1);

        if (key == "VERSION") {
            if (hasVersion || !parseMergeInt(val, 1, version) || version != 1) {
                outError = "Invalid VERSION in MERGE_HEAD.txt.";
                return false;
            }
            hasVersion = true;
        } else if (key == "INCOMING_BRANCH") {
            std::string unescaped;
            if (hasBranch || !FileManager::unescapeField(val, unescaped, outError) ||
                unescaped.empty()) {
                if (outError.empty()) {
                    outError = "Invalid INCOMING_BRANCH in MERGE_HEAD.txt.";
                }
                return false;
            }
            outState.incomingBranch = unescaped;
            hasBranch = true;
        } else if (key == "INCOMING_ID") {
            if (hasIncomingId || !parseMergeInt(val, 1, outState.incomingCommitId)) {
                outError = "Invalid INCOMING_ID in MERGE_HEAD.txt.";
                return false;
            }
            hasIncomingId = true;
        } else if (key == "BASE_ID") {
            if (hasBaseId || !parseMergeInt(val, -1, outState.baseCommitId) ||
                outState.baseCommitId == 0) {
                outError = "Invalid BASE_ID in MERGE_HEAD.txt.";
                return false;
            }
            hasBaseId = true;
        } else if (key == "CONFLICT_COUNT") {
            if (hasConflictCount || !parseMergeInt(val, 0, conflictCount)) {
                outError = "Invalid CONFLICT_COUNT in MERGE_HEAD.txt.";
                return false;
            }
            hasConflictCount = true;
        } else if (key == "CONFLICT") {
            std::string path;
            if (!FileManager::unescapeField(val, path, outError) || path.empty()) {
                if (outError.empty()) {
                    outError = "Invalid CONFLICT path in MERGE_HEAD.txt.";
                }
                return false;
            }
            outState.conflictedFiles.push_back(path);
        } else {
            outError = "Unknown key '" + key + "' in MERGE_HEAD.txt.";
            return false;
        }
    }

    if (!hasVersion || !hasBranch || !hasIncomingId || !hasBaseId || !hasConflictCount ||
        outState.conflictedFiles.size() != static_cast<std::size_t>(conflictCount)) {
        outError = "Incomplete or mismatched MERGE_HEAD.txt.";
        return false;
    }

    return true;
}

bool MergeEngine::clearMergeState(const fs::path& mygitDir, std::string& outError) {
    outError.clear();
    std::error_code ec;
    const fs::path p = mergeHeadPath(mygitDir);
    if (fs::exists(p, ec)) {
        fs::remove(p, ec);
        if (ec) {
            outError = "Failed removing MERGE_HEAD.txt: " + ec.message();
            return false;
        }
    }
    return true;
}

}  // namespace mygit
