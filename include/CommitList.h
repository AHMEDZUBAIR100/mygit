#ifndef MYGIT_COMMIT_LIST_H
#define MYGIT_COMMIT_LIST_H

#include "Commit.h"

#include <cstddef>
#include <ostream>

namespace mygit {

/**
 * @brief Custom singly linked list serving as the primary in-memory commit store.
 *
 * Invariants:
 *  - count_ == 0  <=>  head_ == nullptr && tail_ == nullptr
 *  - count_ == 1  <=>  head_ == tail_ && head_ != nullptr && head_->next == nullptr
 *  - count_ > 1   <=>  head_ != nullptr && tail_ != nullptr && tail_->next == nullptr,
 *                      and walking from head_ reaches tail_ in (count_ - 1) steps.
 */
class CommitList {
public:
    CommitList() noexcept = default;
    ~CommitList();

    CommitList(const CommitList&) = delete;
    CommitList& operator=(const CommitList&) = delete;

    CommitList(CommitList&& other) noexcept;
    CommitList& operator=(CommitList&& other) noexcept;

    // Appends a copy of commit to the tail in O(1) time.
    void append(const Commit& commit);

    // Linearly traverses from head_ to find commit by ID in O(C) time.
    Commit* findById(int id);
    const Commit* findById(int id) const;

    // Returns true if a commit with id exists in O(C) time.
    bool contains(int id) const;

    // Returns highest commit ID in the list, or -1 if empty, in O(C) time.
    int getMaxId() const;

    // Read-only head access for external graph/list traversal in O(1) time.
    const CommitNode* getHead() const noexcept;

    // Formats all commit records from head_ to tail_ in O(C) time.
    void displayAll(std::ostream& os) const;

    // Returns number of stored commits in O(1) time.
    std::size_t size() const noexcept;

    // Returns true if the list contains no commits in O(1) time.
    bool empty() const noexcept;

    // Iteratively frees all nodes and resets head_/tail_/count_ in O(C) time.
    void clear() noexcept;

private:
    CommitNode* head_ = nullptr;
    CommitNode* tail_ = nullptr;
    std::size_t count_ = 0;
};

}  // namespace mygit

#endif  // MYGIT_COMMIT_LIST_H
