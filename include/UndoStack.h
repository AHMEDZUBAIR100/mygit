#ifndef MYGIT_UNDO_STACK_H
#define MYGIT_UNDO_STACK_H

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace mygit {

enum class UndoKind {
    STAGE_ADD,
    STAGE_REMOVE,
    WORKING_RESTORE
};

struct FileUndoEntry {
    std::string relPath;
    bool existedBefore = false;
    std::string oldContent;
    std::string newContent;
};

struct UndoOperation {
    UndoKind kind = UndoKind::STAGE_ADD;
    std::string description;
    std::vector<FileUndoEntry> entries;
};

struct UndoNode {
    UndoOperation data;
    UndoNode* next = nullptr;

    explicit UndoNode(const UndoOperation& op) : data(op), next(nullptr) {}
};

/**
 * @brief Custom linked-node LIFO stack storing reversible operation records.
 *
 * Invariants:
 *  - count_ == 0  <=>  top_ == nullptr
 *  - count_ > 0   <=>  top_ != nullptr and walking next reaches nullptr in count_ steps.
 */
class UndoStack {
public:
    UndoStack() noexcept = default;
    ~UndoStack();

    UndoStack(const UndoStack&) = delete;
    UndoStack& operator=(const UndoStack&) = delete;

    UndoStack(UndoStack&& other) noexcept;
    UndoStack& operator=(UndoStack&& other) noexcept;

    // Pushes an operation record onto top_ in O(1) time.
    void push(const UndoOperation& op);

    // Pops top operation into outOp in O(1) time; returns false if empty.
    bool pop(UndoOperation& outOp);

    // Returns read-only pointer to top operation in O(1) time, or nullptr if empty.
    const UndoOperation* peek() const noexcept;

    bool isEmpty() const noexcept;
    std::size_t size() const noexcept;

    // Iteratively frees all nodes in O(N) time.
    void clear() noexcept;

    bool saveToFile(const std::filesystem::path& filePath, std::string& outError) const;
    bool loadFromFile(const std::filesystem::path& filePath, std::string& outError);

private:
    UndoNode* top_ = nullptr;
    std::size_t count_ = 0;
};

}  // namespace mygit

#endif  // MYGIT_UNDO_STACK_H
