#include "DiffEngine.h"

#include "FileManager.h"

#include <algorithm>
#include <set>
#include <sstream>

namespace mygit {

namespace fs = std::filesystem;

std::vector<std::string> DiffEngine::splitLines(const std::string& content) {
    std::vector<std::string> lines;
    if (content.empty()) {
        return lines;
    }

    std::size_t start = 0;
    while (start < content.size()) {
        const std::size_t nlPos = content.find('\n', start);
        std::string line = (nlPos == std::string::npos)
                               ? content.substr(start)
                               : content.substr(start, nlPos - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        if (nlPos == std::string::npos) {
            break;
        }
        start = nlPos + 1;
    }
    return lines;
}

std::vector<DiffLine> DiffEngine::computeLineDiff(const std::vector<std::string>& oldLines,
                                                  const std::vector<std::string>& newLines) {
    std::vector<DiffLine> result;
    const std::size_t m = oldLines.size();
    const std::size_t n = newLines.size();

    constexpr std::size_t kMaxCells = 4000000ULL;
    if (m > 0 && n > 0 && m > kMaxCells / n) {
        // Fallback for extremely large files to avoid excessive DP table memory.
        result.reserve(m + n);
        for (std::size_t i = 0; i < m; ++i) {
            result.push_back(DiffLine{DiffLineKind::REMOVED, static_cast<int>(i + 1), -1, oldLines[i]});
        }
        for (std::size_t j = 0; j < n; ++j) {
            result.push_back(DiffLine{DiffLineKind::ADDED, -1, static_cast<int>(j + 1), newLines[j]});
        }
        return result;
    }

    const std::size_t stride = n + 1;
    std::vector<int> dp((m + 1) * stride, 0);

    for (std::size_t i = m; i-- > 0;) {
        for (std::size_t j = n; j-- > 0;) {
            if (oldLines[i] == newLines[j]) {
                dp[i * stride + j] = dp[(i + 1) * stride + (j + 1)] + 1;
            } else {
                const int down = dp[(i + 1) * stride + j];
                const int right = dp[i * stride + (j + 1)];
                dp[i * stride + j] = std::max(down, right);
            }
        }
    }

    std::size_t i = 0;
    std::size_t j = 0;
    while (i < m && j < n) {
        if (oldLines[i] == newLines[j]) {
            result.push_back(DiffLine{DiffLineKind::UNCHANGED,
                                      static_cast<int>(i + 1),
                                      static_cast<int>(j + 1),
                                      oldLines[i]});
            ++i;
            ++j;
        } else if (dp[(i + 1) * stride + j] >= dp[i * stride + (j + 1)]) {
            result.push_back(DiffLine{DiffLineKind::REMOVED,
                                      static_cast<int>(i + 1),
                                      -1,
                                      oldLines[i]});
            ++i;
        } else {
            result.push_back(DiffLine{DiffLineKind::ADDED,
                                      -1,
                                      static_cast<int>(j + 1),
                                      newLines[j]});
            ++j;
        }
    }

    while (i < m) {
        result.push_back(DiffLine{DiffLineKind::REMOVED, static_cast<int>(i + 1), -1, oldLines[i]});
        ++i;
    }
    while (j < n) {
        result.push_back(DiffLine{DiffLineKind::ADDED, -1, static_cast<int>(j + 1), newLines[j]});
        ++j;
    }

    return result;
}

bool DiffEngine::diffCommits(const fs::path& mygitDir,
                             const Commit& commitA,
                             const Commit& commitB,
                             std::string& outDiff,
                             std::string& outError) {
    outDiff.clear();
    outError.clear();

    std::set<std::string> setA(commitA.files.begin(), commitA.files.end());
    std::set<std::string> setB(commitB.files.begin(), commitB.files.end());
    std::set<std::string> allPaths = setA;
    allPaths.insert(setB.begin(), setB.end());

    const fs::path snapA = mygitDir / fs::path(commitA.snapshotDirectory);
    const fs::path snapB = mygitDir / fs::path(commitB.snapshotDirectory);

    std::ostringstream oss;
    bool anyDiff = false;

    for (const std::string& relPath : allPaths) {
        const bool inA = (setA.count(relPath) > 0);
        const bool inB = (setB.count(relPath) > 0);

        if (!inA && inB) {
            std::string bytesB;
            if (!FileManager::readFileBinary(snapB / fs::path(relPath), bytesB, outError)) {
                return false;
            }
            anyDiff = true;
            oss << "diff --mygit a/" << relPath << " b/" << relPath << "\n"
                << "new file: " << relPath << "\n";
            if (FileManager::isBinaryContent(bytesB)) {
                oss << "Binary file added\n\n";
            } else {
                const std::vector<std::string> linesB = splitLines(bytesB);
                for (std::size_t idx = 0; idx < linesB.size(); ++idx) {
                    oss << "+ [new:" << (idx + 1) << "] " << linesB[idx] << "\n";
                }
                oss << "\n";
            }
        } else if (inA && !inB) {
            std::string bytesA;
            if (!FileManager::readFileBinary(snapA / fs::path(relPath), bytesA, outError)) {
                return false;
            }
            anyDiff = true;
            oss << "diff --mygit a/" << relPath << " b/" << relPath << "\n"
                << "deleted file: " << relPath << "\n";
            if (FileManager::isBinaryContent(bytesA)) {
                oss << "Binary file deleted\n\n";
            } else {
                const std::vector<std::string> linesA = splitLines(bytesA);
                for (std::size_t idx = 0; idx < linesA.size(); ++idx) {
                    oss << "- [old:" << (idx + 1) << "] " << linesA[idx] << "\n";
                }
                oss << "\n";
            }
        } else {
            std::string bytesA;
            std::string bytesB;
            if (!FileManager::readFileBinary(snapA / fs::path(relPath), bytesA, outError) ||
                !FileManager::readFileBinary(snapB / fs::path(relPath), bytesB, outError)) {
                return false;
            }
            if (bytesA == bytesB) {
                continue;
            }

            anyDiff = true;
            oss << "diff --mygit a/" << relPath << " b/" << relPath << "\n"
                << "--- a/" << relPath << " (commit #" << commitA.id << ")\n"
                << "+++ b/" << relPath << " (commit #" << commitB.id << ")\n";

            if (FileManager::isBinaryContent(bytesA) || FileManager::isBinaryContent(bytesB)) {
                oss << "Binary files differ\n\n";
                continue;
            }

            const std::vector<DiffLine> diffLines =
                computeLineDiff(splitLines(bytesA), splitLines(bytesB));
            for (const DiffLine& dl : diffLines) {
                if (dl.kind == DiffLineKind::UNCHANGED) {
                    oss << "  [" << dl.oldLineNum << "->" << dl.newLineNum << "] " << dl.text
                        << "\n";
                } else if (dl.kind == DiffLineKind::REMOVED) {
                    oss << "- [old:" << dl.oldLineNum << "] " << dl.text << "\n";
                } else {
                    oss << "+ [new:" << dl.newLineNum << "] " << dl.text << "\n";
                }
            }
            oss << "\n";
        }
    }

    if (!anyDiff) {
        outDiff = "No differences between commit #" + std::to_string(commitA.id) +
                  " and commit #" + std::to_string(commitB.id) + ".\n";
    } else {
        outDiff = oss.str();
    }
    return true;
}

}  // namespace mygit
