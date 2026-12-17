#ifndef MYGIT_FILE_TREE_H
#define MYGIT_FILE_TREE_H

#include <cstddef>
#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

namespace mygit {

/**
 * @brief N-ary tree node representing one file or directory in the working tree.
 */
struct FileNode {
    std::string name;
    std::string relPath;
    bool isDirectory = false;
    std::vector<FileNode*> children;

    FileNode(std::string nodeName, std::string nodeRelPath, bool dir)
        : name(std::move(nodeName)), relPath(std::move(nodeRelPath)), isDirectory(dir) {}

    ~FileNode();

    FileNode(const FileNode&) = delete;
    FileNode& operator=(const FileNode&) = delete;
};

/**
 * @brief Custom n-ary directory tree with recursive DFS printing and search.
 */
class FileTree {
public:
    FileTree() noexcept = default;
    ~FileTree();

    FileTree(const FileTree&) = delete;
    FileTree& operator=(const FileTree&) = delete;

    FileTree(FileTree&& other) noexcept;
    FileTree& operator=(FileTree&& other) noexcept;

    // Builds the working-directory tree, skipping .mygit and symlinks to prevent cycles.
    bool buildFromDirectory(const std::filesystem::path& repoRoot, std::string& outError);

    // Prints the directory hierarchy via recursive DFS.
    void printTree(std::ostream& os) const;

    // Searches for entries matching targetName via recursive DFS in O(N) time.
    std::vector<std::string> findByName(const std::string& targetName) const;

    // Searches for a node by exact relative path via recursive DFS in O(N) time.
    const FileNode* findByRelPath(const std::string& relPath) const;

    // Counts total nodes via recursive DFS in O(N) time.
    std::size_t countNodes() const;

    const FileNode* getRoot() const noexcept;
    void clear() noexcept;

private:
    FileNode* root_ = nullptr;
};

}  // namespace mygit

#endif  // MYGIT_FILE_TREE_H
