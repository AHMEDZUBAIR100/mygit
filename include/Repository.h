#ifndef MYGIT_REPOSITORY_H
#define MYGIT_REPOSITORY_H

#include "Commit.h"
#include "CommitList.h"

#include <filesystem>
#include <string>

namespace mygit {

/**
 * @brief Coordinates local repository state and file-based metadata under .mygit/.
 */
class Repository {
public:
    explicit Repository(const std::filesystem::path& rootPath = std::filesystem::current_path());

    bool init(std::string& outMessage);
    bool load(std::string& outError);
    bool isInitialized() const;
    std::string getCurrentBranchDisplay() const;

    bool persistCommitMetadata(const Commit& commit, std::string& outError);
    bool recordCommit(const Commit& commit, std::string& outError);

    const CommitList& getCommitList() const;
    int getNextCommitId() const;

    const std::filesystem::path& getRootPath() const;
    std::filesystem::path getMyGitDir() const;
    std::filesystem::path getCommitsDir() const;
    std::filesystem::path getSnapshotsDir() const;
    std::filesystem::path getBranchesDir() const;
    std::filesystem::path getStagingDir() const;

private:
    std::filesystem::path rootPath_;
    CommitList commitList_;
    int nextCommitId_ = 1001;
};

}  // namespace mygit

#endif  // MYGIT_REPOSITORY_H
