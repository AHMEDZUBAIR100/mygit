#ifndef MYGIT_REPOSITORY_H
#define MYGIT_REPOSITORY_H

#include "Commit.h"
#include "CommitList.h"
#include "StagingArea.h"
#include "UndoStack.h"

#include <filesystem>
#include <string>
#include <vector>

namespace mygit {

enum class LogMode {
    FIRST_PARENT,
    DFS,
    BFS,
    ALL
};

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

    bool addFile(const std::string& inputPath, std::string& outMessage);
    bool unstageFile(const std::string& inputPath, std::string& outMessage);
    bool getStatus(std::string& outReport, std::string& outError) const;
    bool createCommit(const std::string& message, int& outCommitId, std::string& outMessage);

    bool getLog(std::string& outLog,
                std::string& outError,
                LogMode mode = LogMode::FIRST_PARENT) const;
    bool showCommit(int commitId, std::string& outDetails, std::string& outError) const;
    bool checkUncommittedChanges(bool& outIsDirty,
                                 std::vector<std::string>& outReasons,
                                 std::string& outError) const;
    bool restoreCommit(int commitId, bool force, std::string& outMessage);

    bool listBranches(std::string& outList, std::string& outError) const;
    bool createBranch(const std::string& branchName, std::string& outMessage);
    bool checkoutBranch(const std::string& targetBranch, std::string& outMessage);

    bool diffCommits(int id1, int id2, std::string& outDiff, std::string& outError) const;
    bool mergeBranch(const std::string& targetBranch, std::string& outMessage);
    bool mergeContinue(std::string& outMessage);
    bool mergeAbort(std::string& outMessage);

    bool undoLastOperation(std::string& outMessage);
    bool renderFileTree(std::string& outTree, std::string& outError) const;
    bool findInFileTree(const std::string& targetName,
                        std::string& outResult,
                        std::string& outError) const;

    bool persistCommitMetadata(const Commit& commit, std::string& outError);
    bool recordCommit(const Commit& commit, std::string& outError);

    const CommitList& getCommitList() const;
    const StagingArea& getStagingArea() const;
    const UndoStack& getUndoStack() const;
    int getNextCommitId() const;

    const std::filesystem::path& getRootPath() const;
    std::filesystem::path getMyGitDir() const;
    std::filesystem::path getCommitsDir() const;
    std::filesystem::path getSnapshotsDir() const;
    std::filesystem::path getBranchesDir() const;
    std::filesystem::path getStagingDir() const;
    std::filesystem::path getUndoFilePath() const;

private:
    std::filesystem::path rootPath_;
    CommitList commitList_;
    StagingArea stagingArea_;
    UndoStack undoStack_;
    int nextCommitId_ = 1001;
};

}  // namespace mygit

#endif  // MYGIT_REPOSITORY_H
