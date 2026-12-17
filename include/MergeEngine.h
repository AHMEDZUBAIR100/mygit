#ifndef MYGIT_MERGE_ENGINE_H
#define MYGIT_MERGE_ENGINE_H

#include <filesystem>
#include <string>
#include <vector>

namespace mygit {

struct FileVersion {
    bool exists = false;
    std::string content;

    bool operator==(const FileVersion& other) const {
        if (exists != other.exists) {
            return false;
        }
        if (!exists) {
            return true;
        }
        return content == other.content;
    }

    bool operator!=(const FileVersion& other) const {
        return !(*this == other);
    }
};

struct MergeState {
    std::string incomingBranch;
    int incomingCommitId = -1;
    int baseCommitId = -1;
    std::vector<std::string> conflictedFiles;
};

enum class ThreeWayDecision {
    TAKE_OURS,
    TAKE_THEIRS,
    CONFLICT
};

/**
 * @brief Three-way merge decision logic, conflict marker helpers, and MERGE_HEAD persistence.
 */
class MergeEngine {
public:
    static ThreeWayDecision decideThreeWay(const FileVersion& base,
                                           const FileVersion& ours,
                                           const FileVersion& theirs);

    static std::string buildConflictContent(const std::string& currentBranch,
                                            const std::string& oursContent,
                                            const std::string& incomingBranch,
                                            const std::string& theirsContent);

    static bool containsConflictMarkers(const std::string& content);

    static bool hasMergeInProgress(const std::filesystem::path& mygitDir);

    static bool writeMergeState(const std::filesystem::path& mygitDir,
                                const MergeState& state,
                                std::string& outError);

    static bool readMergeState(const std::filesystem::path& mygitDir,
                               MergeState& outState,
                               std::string& outError);

    static bool clearMergeState(const std::filesystem::path& mygitDir,
                                std::string& outError);
};

}  // namespace mygit

#endif  // MYGIT_MERGE_ENGINE_H
