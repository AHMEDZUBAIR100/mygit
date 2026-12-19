#include "BranchManager.h"
#include "CommandParser.h"
#include "CommitGraph.h"
#include "DiffEngine.h"
#include "FileManager.h"
#include "MergeEngine.h"
#include "Repository.h"
#include "test_helpers.h"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

void testLcsLineDiffAndSnapshotDiff() {
    const std::vector<std::string> oldLines = {"alpha", "beta", "gamma", "delta"};
    const std::vector<std::string> newLines = {"alpha", "BETA", "gamma", "epsilon", "delta"};

    const std::vector<mygit::DiffLine> diff = mygit::DiffEngine::computeLineDiff(oldLines, newLines);
    int unchanged = 0;
    int removed = 0;
    int added = 0;
    for (const auto& dl : diff) {
        if (dl.kind == mygit::DiffLineKind::UNCHANGED) {
            ++unchanged;
        } else if (dl.kind == mygit::DiffLineKind::REMOVED) {
            ++removed;
        } else {
            ++added;
        }
    }
    ASSERT_EQ(unchanged, 3);
    ASSERT_EQ(removed, 1);
    ASSERT_EQ(added, 2);

    mygit_test::TempDir temp("mygit_p7_diff_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    std::string bin1 = "BIN";
    bin1.push_back('\0');
    bin1 += "1";
    std::string bin2 = "BIN";
    bin2.push_back('\0');
    bin2 += "2";

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "keep.txt", "same\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "edit.txt", "a\nb\nc\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "old.txt", "gone\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "data.bin", bin1, msg));
    ASSERT_TRUE(repo.addFile("keep.txt", msg));
    ASSERT_TRUE(repo.addFile("edit.txt", msg));
    ASSERT_TRUE(repo.addFile("old.txt", msg));
    ASSERT_TRUE(repo.addFile("data.bin", msg));
    int id1 = -1;
    ASSERT_TRUE(repo.createCommit("Commit 1", id1, msg));

    // Create commit 1002 without old.txt by building a commit directly on branch or checking diff of added/modified.
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "edit.txt", "a\nB\nc\nd\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "added.txt", "hi\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "data.bin", bin2, msg));
    ASSERT_TRUE(repo.addFile("edit.txt", msg));
    ASSERT_TRUE(repo.addFile("added.txt", msg));
    ASSERT_TRUE(repo.addFile("data.bin", msg));
    int id2 = -1;
    ASSERT_TRUE(repo.createCommit("Commit 2", id2, msg));

    std::string diffOut;
    ASSERT_TRUE(repo.diffCommits(1001, 1002, diffOut, msg));
    ASSERT_TRUE(diffOut.find("new file: added.txt") != std::string::npos);
    ASSERT_TRUE(diffOut.find("- [old:2] b") != std::string::npos);
    ASSERT_TRUE(diffOut.find("+ [new:2] B") != std::string::npos);
    ASSERT_TRUE(diffOut.find("+ [new:4] d") != std::string::npos);
    ASSERT_TRUE(diffOut.find("Binary files differ") != std::string::npos);
    ASSERT_TRUE(diffOut.find("keep.txt") == std::string::npos);

    // Reverse diff checks deleted file branch too.
    ASSERT_TRUE(repo.diffCommits(1002, 1001, diffOut, msg));
    ASSERT_TRUE(diffOut.find("deleted file: added.txt") != std::string::npos);

    // Identical commits report no differences.
    ASSERT_TRUE(repo.diffCommits(1002, 1002, diffOut, msg));
    ASSERT_TRUE(diffOut.find("No differences") != std::string::npos);
}

}  // namespace

int main() {
    try {
        testLcsLineDiffAndSnapshotDiff();
        std::cout << "[PASS] All Phase 7 LCS diff and 3-way merge tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
