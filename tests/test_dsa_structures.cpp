#include "CommandParser.h"
#include "FileManager.h"
#include "FileTree.h"
#include "LinkedQueue.h"
#include "Repository.h"
#include "UndoStack.h"
#include "test_helpers.h"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

void testLinkedQueue() {
    mygit::LinkedQueue<int> q;
    ASSERT_TRUE(q.isEmpty());
    ASSERT_EQ(q.size(), static_cast<std::size_t>(0));
    ASSERT_TRUE(q.peek() == nullptr);

    int out = -1;
    ASSERT_FALSE(q.dequeue(out));

    q.enqueue(10);
    q.enqueue(20);
    q.enqueue(30);
    ASSERT_EQ(q.size(), static_cast<std::size_t>(3));
    ASSERT_TRUE(q.peek() != nullptr && *q.peek() == 10);

    ASSERT_TRUE(q.dequeue(out));
    ASSERT_EQ(out, 10);
    ASSERT_TRUE(q.dequeue(out));
    ASSERT_EQ(out, 20);
    ASSERT_TRUE(q.dequeue(out));
    ASSERT_EQ(out, 30);
    ASSERT_TRUE(q.isEmpty());
    ASSERT_FALSE(q.dequeue(out));

    // Re-enqueue after draining to verify rear_ reset properly.
    for (int i = 0; i < 100; ++i) {
        q.enqueue(i);
    }
    ASSERT_EQ(q.size(), static_cast<std::size_t>(100));

    mygit::LinkedQueue<int> moved(std::move(q));
    ASSERT_TRUE(q.isEmpty());
    ASSERT_EQ(moved.size(), static_cast<std::size_t>(100));
    ASSERT_TRUE(moved.dequeue(out));
    ASSERT_EQ(out, 0);

    mygit::LinkedQueue<int> assigned;
    assigned.enqueue(999);
    assigned = std::move(moved);
    ASSERT_TRUE(moved.isEmpty());
    ASSERT_EQ(assigned.size(), static_cast<std::size_t>(99));
    ASSERT_TRUE(assigned.dequeue(out));
    ASSERT_EQ(out, 1);
}

void testUndoStackAndPersistence() {
    mygit_test::TempDir temp("mygit_p5_undo_");
    const fs::path undoFile = temp.path() / "undo.txt";

    mygit::UndoStack stack;
    ASSERT_TRUE(stack.isEmpty());
    ASSERT_EQ(stack.size(), static_cast<std::size_t>(0));
    mygit::UndoOperation popped;
    ASSERT_FALSE(stack.pop(popped));

    mygit::UndoOperation op1;
    op1.kind = mygit::UndoKind::STAGE_ADD;
    op1.description = "add binary.dat";
    std::string binPayload = "abc";
    binPayload.push_back('\0');
    binPayload += "line2\n";
    op1.entries.push_back(mygit::FileUndoEntry{"binary.dat", false, "", binPayload});

    mygit::UndoOperation op2;
    op2.kind = mygit::UndoKind::WORKING_RESTORE;
    op2.description = "restore #1001";
    op2.entries.push_back(mygit::FileUndoEntry{"a.txt", true, "old\nline", "new\nline"});

    stack.push(op1);
    stack.push(op2);
    ASSERT_EQ(stack.size(), static_cast<std::size_t>(2));
    ASSERT_TRUE(stack.peek() != nullptr && stack.peek()->description == "restore #1001");

    std::string err;
    ASSERT_TRUE(stack.saveToFile(undoFile, err));

    mygit::UndoStack reloaded;
    ASSERT_TRUE(reloaded.loadFromFile(undoFile, err));
    ASSERT_EQ(reloaded.size(), static_cast<std::size_t>(2));

    ASSERT_TRUE(reloaded.pop(popped));
    ASSERT_EQ(popped.description, std::string("restore #1001"));
    ASSERT_EQ(popped.entries[0].oldContent, std::string("old\nline"));

    ASSERT_TRUE(reloaded.pop(popped));
    ASSERT_EQ(popped.description, std::string("add binary.dat"));
    ASSERT_EQ(popped.entries[0].newContent, binPayload);
    ASSERT_TRUE(reloaded.isEmpty());

    // Missing file loads cleanly as empty stack; corrupt file returns false.
    mygit::UndoStack emptyLoad;
    ASSERT_TRUE(emptyLoad.loadFromFile(temp.path() / "missing.txt", err));
    ASSERT_TRUE(emptyLoad.isEmpty());

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(undoFile, "VERSION=99\n", err));
    ASSERT_FALSE(emptyLoad.loadFromFile(undoFile, err));
}

void testFileTreeAndSymlinkCycleSafety() {
    mygit_test::TempDir temp("mygit_p5_tree_");
    std::string err;

    ASSERT_TRUE(mygit::FileManager::createDirectory(temp.path() / ".mygit/commits", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / ".mygit/HEAD.txt", "main\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "README.md", "# Doc\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "src/main.cpp", "int main(){}\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "src/util/helper.cpp", "// h\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "tests/main.cpp", "// t\n", err));

    // Create a symlink cycle pointing back to the repo root to ensure FileTree skips symlinks.
    std::error_code ec;
    fs::create_directory_symlink(temp.path(), temp.path() / "src" / "loop_link", ec);

    mygit::FileTree tree;
    ASSERT_TRUE(tree.buildFromDirectory(temp.path(), err));
    ASSERT_TRUE(tree.getRoot() != nullptr);
    ASSERT_TRUE(tree.countNodes() >= static_cast<std::size_t>(8));

    std::ostringstream oss;
    tree.printTree(oss);
    const std::string printed = oss.str();
    ASSERT_TRUE(printed.find("src/") != std::string::npos);
    ASSERT_TRUE(printed.find("helper.cpp") != std::string::npos);
    ASSERT_TRUE(printed.find(".mygit") == std::string::npos);
    ASSERT_TRUE(printed.find("loop_link") == std::string::npos);

    const std::vector<std::string> hits = tree.findByName("main.cpp");
    ASSERT_EQ(hits.size(), static_cast<std::size_t>(2));
    ASSERT_TRUE(tree.findByRelPath("src/util/helper.cpp") != nullptr);
    ASSERT_TRUE(tree.findByRelPath(".mygit/HEAD.txt") == nullptr);
    ASSERT_TRUE(tree.findByName("nonexistent.xyz").empty());
}

void testEndToEndUndoAndTreeCli() {
    mygit_test::TempDir temp("mygit_p5_e2e_");
    std::string msg;
    {
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(msg));
        ASSERT_TRUE(repo.load(msg));

        // Empty undo fails cleanly.
        ASSERT_FALSE(repo.undoLastOperation(msg));

        // 1. Add new file -> undo removes it from staging.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "staged v1\n", msg));
        ASSERT_TRUE(repo.addFile("a.txt", msg));
        ASSERT_TRUE(repo.getStagingArea().isStaged("a.txt"));
        ASSERT_TRUE(repo.undoLastOperation(msg));
        ASSERT_FALSE(repo.getStagingArea().isStaged("a.txt"));

        // 2. Add, overwrite staged content, undo restores prior staged bytes.
        ASSERT_TRUE(repo.addFile("a.txt", msg));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "staged v2\n", msg));
        ASSERT_TRUE(repo.addFile("a.txt", msg));
        ASSERT_TRUE(repo.undoLastOperation(msg));
        std::string stagedBytes;
        ASSERT_TRUE(mygit::FileManager::readFileBinary(
            mygit::StagingArea::getStagedFilePath(repo.getMyGitDir(), "a.txt"), stagedBytes, msg));
        ASSERT_EQ(stagedBytes, std::string("staged v1\n"));

        // 3. Unstage -> undo puts it back in staging.
        ASSERT_TRUE(repo.unstageFile("a.txt", msg));
        ASSERT_FALSE(repo.getStagingArea().isStaged("a.txt"));
        ASSERT_TRUE(repo.undoLastOperation(msg));
        ASSERT_TRUE(repo.getStagingArea().isStaged("a.txt"));

        // 4. Commit v1 (with a.txt and nested/extra.txt), then commit v2 (a.txt changed).
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            temp.path() / "nested/extra.txt", "extra v1\n", msg));
        ASSERT_TRUE(repo.addFile("nested/extra.txt", msg));
        int id1 = -1;
        ASSERT_TRUE(repo.createCommit("Commit 1", id1, msg));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "working v2\n", msg));
        ASSERT_TRUE(repo.addFile("a.txt", msg));
        int id2 = -1;
        ASSERT_TRUE(repo.createCommit("Commit 2", id2, msg));

        // Remove nested/extra.txt from working dir, then force-restore commit 1001.
        fs::remove_all(temp.path() / "nested");
        ASSERT_TRUE(repo.restoreCommit(1001, true, msg));
        std::string aContent;
        ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "a.txt", aContent, msg));
        ASSERT_EQ(aContent, std::string("staged v1\n"));
        ASSERT_TRUE(fs::exists(temp.path() / "nested/extra.txt"));
    }

    // Simulated restart: undo stack must persist and revert restore #1001!
    {
        mygit::Repository reloaded(temp.path());
        ASSERT_TRUE(reloaded.load(msg));
        ASSERT_TRUE(reloaded.undoLastOperation(msg));

        std::string aContent;
        ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "a.txt", aContent, msg));
        ASSERT_EQ(aContent, std::string("working v2\n"));
        ASSERT_FALSE(fs::exists(temp.path() / "nested/extra.txt"));

        // CLI dispatch for tree & undo.
        std::ostringstream out;
        std::ostringstream err;
        bool shouldExit = false;
        ASSERT_EQ(mygit::CommandParser::executeCommand(
                      reloaded, mygit::CommandParser::parseTokens({"tree"}), out, err, shouldExit),
                  0);
        ASSERT_TRUE(out.str().find("a.txt") != std::string::npos);

        out.str("");
        ASSERT_EQ(mygit::CommandParser::executeCommand(
                      reloaded, mygit::CommandParser::parseTokens({"tree", "--find", "a.txt"}),
                      out, err, shouldExit),
                  0);
        ASSERT_TRUE(out.str().find("a.txt") != std::string::npos);

        ASSERT_EQ(mygit::CommandParser::executeCommand(
                      reloaded, mygit::CommandParser::parseTokens({"tree", "--bad"}),
                      out, err, shouldExit),
                  1);
        ASSERT_EQ(mygit::CommandParser::executeCommand(
                      reloaded, mygit::CommandParser::parseTokens({"undo", "extra"}),
                      out, err, shouldExit),
                  1);
    }
}

}  // namespace

int main() {
    try {
        testLinkedQueue();
        testUndoStackAndPersistence();
        testFileTreeAndSymlinkCycleSafety();
        testEndToEndUndoAndTreeCli();
        std::cout << "[PASS] All Phase 5 DSA (LinkedQueue, UndoStack, FileTree) tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
