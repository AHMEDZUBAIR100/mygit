#ifndef MYGIT_COMMIT_H
#define MYGIT_COMMIT_H

#include <string>
#include <vector>

namespace mygit {

/**
 * @brief Metadata for a single repository snapshot commit.
 */
struct Commit {
    int id = -1;
    std::string message;
    std::string timestamp;
    int firstParentId = -1;         // -1 for initial commit
    int secondParentId = -1;        // -1 for normal commit; valid ID for merge commit
    std::string snapshotDirectory;  // relative path under .mygit/, e.g. "snapshots/1001"
    std::vector<std::string> files;
};

/**
 * @brief Singly linked list node owning one Commit record in memory.
 */
struct CommitNode {
    Commit data;
    CommitNode* next = nullptr;

    explicit CommitNode(const Commit& commit) : data(commit), next(nullptr) {}
};

std::string serializeCommit(const Commit& commit);

bool deserializeCommit(const std::string& content,
                       Commit& outCommit,
                       std::string& outError);

}  // namespace mygit

#endif  // MYGIT_COMMIT_H
