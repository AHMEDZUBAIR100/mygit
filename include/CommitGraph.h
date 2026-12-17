#ifndef MYGIT_COMMIT_GRAPH_H
#define MYGIT_COMMIT_GRAPH_H

#include "CommitList.h"

#include <utility>
#include <vector>

namespace mygit {

/**
 * @brief Logical Directed Acyclic Graph (DAG) view over CommitList parent IDs.
 *
 * CommitList remains the sole owner of Commit objects; CommitGraph resolves parent
 * links via CommitList::findById() (O(C) per lookup).
 */
class CommitGraph {
public:
    explicit CommitGraph(const CommitList& commits) noexcept;

    // Recursive DFS over parent links starting at startId.
    // Time: O((V + E) * C) due to O(C) CommitList::findById() lookups.
    std::vector<int> dfsAncestors(int startId) const;

    // Iterative BFS using custom LinkedQueue<std::pair<int, int>> returning (commitId, depth).
    // Time: O((V + E) * C).
    std::vector<std::pair<int, int>> bfsLevels(int startId) const;

    // Dual-BFS Lowest Common Ancestor (minimizes distA + distB, then max(distA, distB), then max ID).
    // Returns -1 if no common ancestor exists.
    int findCommonAncestor(int idA, int idB) const;

    // Returns true if candidateAncestorId is reachable from descendantId via parent links.
    bool isAncestor(int candidateAncestorId, int descendantId) const;

    // 3-color DFS across all commits in CommitList to verify DAG acyclicity invariant.
    bool hasCycle() const;

private:
    const CommitList& commits_;
};

}  // namespace mygit

#endif  // MYGIT_COMMIT_GRAPH_H
