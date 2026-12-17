#include "CommitGraph.h"

#include "LinkedQueue.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace mygit {

namespace {

void dfsHelper(const CommitList& commits,
               int commitId,
               std::unordered_set<int>& visited,
               std::vector<int>& outOrder) {
    if (commitId == -1 || visited.count(commitId) > 0) {
        return;
    }
    const Commit* c = commits.findById(commitId);
    if (c == nullptr) {
        return;
    }

    visited.insert(commitId);
    outOrder.push_back(commitId);

    dfsHelper(commits, c->firstParentId, visited, outOrder);
    dfsHelper(commits, c->secondParentId, visited, outOrder);
}

bool cycleDfsHelper(const CommitList& commits,
                    int commitId,
                    std::unordered_map<int, int>& color) {
    if (commitId == -1) {
        return false;
    }
    auto it = color.find(commitId);
    if (it != color.end()) {
        // State 1 (visiting) indicates a back-edge cycle.
        return it->second == 1;
    }

    const Commit* c = commits.findById(commitId);
    if (c == nullptr) {
        return false;
    }

    color[commitId] = 1;
    if (cycleDfsHelper(commits, c->firstParentId, color) ||
        cycleDfsHelper(commits, c->secondParentId, color)) {
        return true;
    }
    color[commitId] = 2;
    return false;
}

}  // namespace

CommitGraph::CommitGraph(const CommitList& commits) noexcept : commits_(commits) {}

std::vector<int> CommitGraph::dfsAncestors(int startId) const {
    std::vector<int> order;
    if (startId == -1 || commits_.findById(startId) == nullptr) {
        return order;
    }
    std::unordered_set<int> visited;
    dfsHelper(commits_, startId, visited, order);
    return order;
}

std::vector<std::pair<int, int>> CommitGraph::bfsLevels(int startId) const {
    std::vector<std::pair<int, int>> result;
    if (startId == -1 || commits_.findById(startId) == nullptr) {
        return result;
    }

    LinkedQueue<std::pair<int, int>> queue;
    std::unordered_set<int> visited;

    visited.insert(startId);
    queue.enqueue(std::make_pair(startId, 0));

    std::pair<int, int> current;
    while (queue.dequeue(current)) {
        const int commitId = current.first;
        const int depth = current.second;
        result.emplace_back(commitId, depth);

        const Commit* c = commits_.findById(commitId);
        if (c == nullptr) {
            continue;
        }

        const int parents[2] = {c->firstParentId, c->secondParentId};
        for (int parentId : parents) {
            if (parentId != -1 && visited.count(parentId) == 0 &&
                commits_.findById(parentId) != nullptr) {
                visited.insert(parentId);
                queue.enqueue(std::make_pair(parentId, depth + 1));
            }
        }
    }

    return result;
}

int CommitGraph::findCommonAncestor(int idA, int idB) const {
    if (idA == -1 || idB == -1) {
        return -1;
    }
    const std::vector<std::pair<int, int>> levelsA = bfsLevels(idA);
    const std::vector<std::pair<int, int>> levelsB = bfsLevels(idB);
    if (levelsA.empty() || levelsB.empty()) {
        return -1;
    }

    std::unordered_map<int, int> distB;
    distB.reserve(levelsB.size());
    for (const auto& entry : levelsB) {
        distB[entry.first] = entry.second;
    }

    int bestId = -1;
    int bestSum = 0;
    int bestMax = 0;

    for (const auto& entryA : levelsA) {
        const int candId = entryA.first;
        const int dA = entryA.second;
        auto itB = distB.find(candId);
        if (itB == distB.end()) {
            continue;
        }
        const int dB = itB->second;
        const int sumDist = dA + dB;
        const int maxDist = std::max(dA, dB);

        if (bestId == -1 || sumDist < bestSum ||
            (sumDist == bestSum && (maxDist < bestMax || (maxDist == bestMax && candId > bestId)))) {
            bestId = candId;
            bestSum = sumDist;
            bestMax = maxDist;
        }
    }

    return bestId;
}

bool CommitGraph::isAncestor(int candidateAncestorId, int descendantId) const {
    if (candidateAncestorId == -1 || descendantId == -1) {
        return false;
    }
    const std::vector<std::pair<int, int>> levels = bfsLevels(descendantId);
    for (const auto& entry : levels) {
        if (entry.first == candidateAncestorId) {
            return true;
        }
    }
    return false;
}

bool CommitGraph::hasCycle() const {
    std::unordered_map<int, int> color;
    const CommitNode* node = commits_.getHead();
    while (node != nullptr) {
        if (color.count(node->data.id) == 0) {
            if (cycleDfsHelper(commits_, node->data.id, color)) {
                return true;
            }
        }
        node = node->next;
    }
    return false;
}

}  // namespace mygit
