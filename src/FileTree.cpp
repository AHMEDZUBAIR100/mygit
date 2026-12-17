#include "FileTree.h"

#include <algorithm>
#include <memory>
#include <system_error>

namespace mygit {

namespace fs = std::filesystem;

namespace {

bool buildChildrenRecursive(const fs::path& currentAbsDir,
                            const fs::path& repoRoot,
                            FileNode* parentNode,
                            std::string& outError) {
    std::error_code ec;
    std::vector<FileNode*> children;

    auto cleanupChildren = [&children]() {
        for (FileNode* child : children) {
            delete child;
        }
        children.clear();
    };

    for (fs::directory_iterator it(currentAbsDir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path entryPath = it->path();
        const std::string name = entryPath.filename().string();
        if (name == ".mygit") {
            continue;
        }

        std::error_code stEc;
        const fs::file_status st = fs::symlink_status(entryPath, stEc);
        if (stEc || fs::is_symlink(st)) {
            continue;
        }

        const bool isDir = fs::is_directory(st);
        const bool isReg = fs::is_regular_file(st);
        if (!isDir && !isReg) {
            continue;
        }

        const std::string relPath = entryPath.lexically_relative(repoRoot).generic_string();
        std::unique_ptr<FileNode> child(new FileNode(name, relPath, isDir));
        if (isDir) {
            if (!buildChildrenRecursive(entryPath, repoRoot, child.get(), outError)) {
                cleanupChildren();
                return false;
            }
        }
        children.push_back(child.release());
    }

    if (ec) {
        cleanupChildren();
        outError = "Failed reading directory '" + currentAbsDir.string() + "': " + ec.message();
        return false;
    }

    std::sort(children.begin(), children.end(), [](const FileNode* a, const FileNode* b) {
        if (a->isDirectory != b->isDirectory) {
            return a->isDirectory > b->isDirectory;
        }
        return a->name < b->name;
    });

    parentNode->children = std::move(children);
    return true;
}

void printNodeRecursive(const FileNode* node,
                        const std::string& prefix,
                        bool isLast,
                        std::ostream& os) {
    os << prefix << (isLast ? "`-- " : "|-- ") << node->name;
    if (node->isDirectory) {
        os << "/";
    }
    os << "\n";

    const std::string childPrefix = prefix + (isLast ? "    " : "|   ");
    for (std::size_t i = 0; i < node->children.size(); ++i) {
        printNodeRecursive(node->children[i], childPrefix, i + 1 == node->children.size(), os);
    }
}

void findByNameRecursive(const FileNode* node,
                         const std::string& targetName,
                         std::vector<std::string>& outMatches) {
    if (node == nullptr) {
        return;
    }
    if (!node->relPath.empty() && node->name == targetName) {
        outMatches.push_back(node->relPath);
    }
    for (const FileNode* child : node->children) {
        findByNameRecursive(child, targetName, outMatches);
    }
}

const FileNode* findByRelPathRecursive(const FileNode* node, const std::string& relPath) {
    if (node == nullptr) {
        return nullptr;
    }
    if (node->relPath == relPath) {
        return node;
    }
    for (const FileNode* child : node->children) {
        const FileNode* hit = findByRelPathRecursive(child, relPath);
        if (hit != nullptr) {
            return hit;
        }
    }
    return nullptr;
}

std::size_t countNodesRecursive(const FileNode* node) {
    if (node == nullptr) {
        return 0;
    }
    std::size_t total = 1;
    for (const FileNode* child : node->children) {
        total += countNodesRecursive(child);
    }
    return total;
}

}  // namespace

FileNode::~FileNode() {
    for (FileNode* child : children) {
        delete child;
    }
    children.clear();
}

FileTree::~FileTree() {
    clear();
}

FileTree::FileTree(FileTree&& other) noexcept : root_(other.root_) {
    other.root_ = nullptr;
}

FileTree& FileTree::operator=(FileTree&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    clear();
    root_ = other.root_;
    other.root_ = nullptr;
    return *this;
}

bool FileTree::buildFromDirectory(const fs::path& repoRoot, std::string& outError) {
    outError.clear();
    clear();

    std::error_code ec;
    if (!fs::is_directory(repoRoot, ec) || ec) {
        outError = "Repository root is not a valid directory: " + repoRoot.string();
        return false;
    }

    const fs::path absRoot = fs::weakly_canonical(repoRoot, ec);
    const fs::path effectiveRoot = ec ? repoRoot.lexically_normal() : absRoot;

    std::string rootName = effectiveRoot.filename().string();
    if (rootName.empty()) {
        rootName = ".";
    }

    std::unique_ptr<FileNode> newRoot(new FileNode(rootName, "", true));
    if (!buildChildrenRecursive(effectiveRoot, effectiveRoot, newRoot.get(), outError)) {
        return false;
    }

    root_ = newRoot.release();
    return true;
}

void FileTree::printTree(std::ostream& os) const {
    if (root_ == nullptr) {
        return;
    }
    os << root_->name << "/\n";
    for (std::size_t i = 0; i < root_->children.size(); ++i) {
        printNodeRecursive(root_->children[i], "", i + 1 == root_->children.size(), os);
    }
}

std::vector<std::string> FileTree::findByName(const std::string& targetName) const {
    std::vector<std::string> matches;
    if (root_ == nullptr || targetName.empty()) {
        return matches;
    }
    findByNameRecursive(root_, targetName, matches);
    return matches;
}

const FileNode* FileTree::findByRelPath(const std::string& relPath) const {
    if (root_ == nullptr) {
        return nullptr;
    }
    return findByRelPathRecursive(root_, relPath);
}

std::size_t FileTree::countNodes() const {
    return countNodesRecursive(root_);
}

const FileNode* FileTree::getRoot() const noexcept {
    return root_;
}

void FileTree::clear() noexcept {
    delete root_;
    root_ = nullptr;
}

}  // namespace mygit
