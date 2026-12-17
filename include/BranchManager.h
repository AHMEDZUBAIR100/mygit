#ifndef MYGIT_BRANCH_MANAGER_H
#define MYGIT_BRANCH_MANAGER_H

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace mygit {

/**
 * @brief Manages HEAD and branch-to-commit-ID pointer files under .mygit/branches/.
 */
class BranchManager {
public:
    static bool isValidBranchName(const std::string& name, std::string& outError);

    static bool getCurrentBranch(const std::filesystem::path& mygitDir,
                                 std::string& outBranchName,
                                 std::string& outError);

    static bool setCurrentBranch(const std::filesystem::path& mygitDir,
                                 const std::string& branchName,
                                 std::string& outError);

    static bool branchExists(const std::filesystem::path& mygitDir,
                             const std::string& branchName);

    static bool getBranchTip(const std::filesystem::path& mygitDir,
                             const std::string& branchName,
                             int& outCommitId,
                             std::string& outError);

    static bool setBranchTip(const std::filesystem::path& mygitDir,
                             const std::string& branchName,
                             int commitId,
                             std::string& outError);

    static bool listBranches(const std::filesystem::path& mygitDir,
                             std::vector<std::pair<std::string, int>>& outBranches,
                             std::string& outError);

    static bool createBranch(const std::filesystem::path& mygitDir,
                             const std::string& branchName,
                             int tipCommitId,
                             std::string& outError);
};

}  // namespace mygit

#endif  // MYGIT_BRANCH_MANAGER_H
