#ifndef MYGIT_DIFF_ENGINE_H
#define MYGIT_DIFF_ENGINE_H

#include "Commit.h"

#include <filesystem>
#include <string>
#include <vector>

namespace mygit {

enum class DiffLineKind {
    UNCHANGED,
    REMOVED,
    ADDED
};

struct DiffLine {
    DiffLineKind kind = DiffLineKind::UNCHANGED;
    int oldLineNum = -1;
    int newLineNum = -1;
    std::string text;
};

/**
 * @brief Compares commit snapshots and computes line-level text diffs via LCS DP.
 */
class DiffEngine {
public:
    static std::vector<std::string> splitLines(const std::string& content);

    // Computes ordered diff lines using Longest Common Subsequence (LCS) dynamic programming.
    // Time: O(m * n), Space: O(m * n) with linear fallback when m * n > 4,000,000.
    static std::vector<DiffLine> computeLineDiff(const std::vector<std::string>& oldLines,
                                                 const std::vector<std::string>& newLines);

    static bool diffCommits(const std::filesystem::path& mygitDir,
                            const Commit& commitA,
                            const Commit& commitB,
                            std::string& outDiff,
                            std::string& outError);
};

}  // namespace mygit

#endif  // MYGIT_DIFF_ENGINE_H
