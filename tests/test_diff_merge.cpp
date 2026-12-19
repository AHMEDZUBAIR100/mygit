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

void testFastForwardAndCleanThreeWayMerge() {
    mygit_test::TempDir temp("mygit_p7_clean_merge_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    // Base commit 1001.
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "base\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "main.txt", "m0\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "feat.txt", "f0\n", msg));
    ASSERT_TRUE(repo.addFile("shared.txt", msg));
    ASSERT_TRUE(repo.addFile("main.txt", msg));
    ASSERT_TRUE(repo.addFile("feat.txt", msg));
    int id1 = -1;
    ASSERT_TRUE(repo.createCommit("Base", id1, msg));

    // Fast-forward test: branch ff advances ahead of main.
    ASSERT_TRUE(repo.createBranch("ff", msg));
    ASSERT_TRUE(repo.checkoutBranch("ff", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "ff_only.txt", "ff\n", msg));
    ASSERT_TRUE(repo.addFile("ff_only.txt", msg));
    int id2 = -1;
    ASSERT_TRUE(repo.createCommit("FF commit", id2, msg));

    ASSERT_TRUE(repo.checkoutBranch("main", msg));
    ASSERT_TRUE(repo.mergeBranch("ff", msg));
    ASSERT_TRUE(msg.find("Fast-forward") != std::string::npos);
    ASSERT_TRUE(fs::exists(temp.path() / "ff_only.txt"));
    int mainTip = -1;
    ASSERT_TRUE(mygit::BranchManager::getBranchTip(repo.getMyGitDir(), "main", mainTip, msg));
    ASSERT_EQ(mainTip, 1002);

    // Already up-to-date.
    ASSERT_TRUE(repo.mergeBranch("ff", msg));
    ASSERT_TRUE(msg.find("Already up to date") != std::string::npos);

    // Diverged clean + same-change 3-way merge:
    // main edits main.txt & shared.txt ("same\n"), feature edits feat.txt & shared.txt ("same\n").
    ASSERT_TRUE(repo.createBranch("feature", msg));
    ASSERT_TRUE(repo.checkoutBranch("feature", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "feat.txt", "f1\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "same\n", msg));
    ASSERT_TRUE(repo.addFile("feat.txt", msg));
    ASSERT_TRUE(repo.addFile("shared.txt", msg));
    int id3 = -1;
    ASSERT_TRUE(repo.createCommit("Feature edit", id3, msg));

    ASSERT_TRUE(repo.checkoutBranch("main", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "main.txt", "m1\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "same\n", msg));
    ASSERT_TRUE(repo.addFile("main.txt", msg));
    ASSERT_TRUE(repo.addFile("shared.txt", msg));
    int id4 = -1;
    ASSERT_TRUE(repo.createCommit("Main edit", id4, msg));

    ASSERT_TRUE(repo.mergeBranch("feature", msg));
    ASSERT_TRUE(msg.find("merge commit #1005") != std::string::npos);
    ASSERT_FALSE(mygit::MergeEngine::hasMergeInProgress(repo.getMyGitDir()));

    const mygit::Commit* mergeCommit = repo.getCommitList().findById(1005);
    ASSERT_TRUE(mergeCommit != nullptr);
    ASSERT_EQ(mergeCommit->firstParentId, 1004);
    ASSERT_EQ(mergeCommit->secondParentId, 1003);

    std::string mainContent;
    std::string featContent;
    std::string sharedContent;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "main.txt", mainContent, msg));
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "feat.txt", featContent, msg));
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "shared.txt", sharedContent, msg));
    ASSERT_EQ(mainContent, std::string("m1\n"));
    ASSERT_EQ(featContent, std::string("f1\n"));
    ASSERT_EQ(sharedContent, std::string("same\n"));

    // Verify DAG traversal sees both parents.
    const mygit::CommitGraph graph(repo.getCommitList());
    ASSERT_TRUE(graph.isAncestor(1003, 1005));
    ASSERT_TRUE(graph.isAncestor(1004, 1005));
    ASSERT_FALSE(graph.hasCycle());
}

void testConflictMergeContinueAndAbort() {
    mygit_test::TempDir temp("mygit_p7_conflict_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "app.txt", "base\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "clean.txt", "c0\n", msg));
    ASSERT_TRUE(repo.addFile("app.txt", msg));
    ASSERT_TRUE(repo.addFile("clean.txt", msg));
    int id1 = -1;
    ASSERT_TRUE(repo.createCommit("Base", id1, msg));

    ASSERT_TRUE(repo.createBranch("topic", msg));
    ASSERT_TRUE(repo.checkoutBranch("topic", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "app.txt", "topic edit\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "clean.txt", "c1\n", msg));
    ASSERT_TRUE(repo.addFile("app.txt", msg));
    ASSERT_TRUE(repo.addFile("clean.txt", msg));
    int id2 = -1;
    ASSERT_TRUE(repo.createCommit("Topic edit", id2, msg));

    ASSERT_TRUE(repo.checkoutBranch("main", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "app.txt", "main edit\n", msg));
    ASSERT_TRUE(repo.addFile("app.txt", msg));
    int id3 = -1;
    ASSERT_TRUE(repo.createCommit("Main edit", id3, msg));

    // Conflict detected; no merge commit created.
    ASSERT_FALSE(repo.mergeBranch("topic", msg));
    ASSERT_TRUE(mygit::MergeEngine::hasMergeInProgress(repo.getMyGitDir()));
    ASSERT_EQ(repo.getCommitList().size(), static_cast<std::size_t>(3));

    std::string appContent;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "app.txt", appContent, msg));
    ASSERT_TRUE(mygit::MergeEngine::containsConflictMarkers(appContent));
    ASSERT_TRUE(appContent.find("<<<<<<< main") != std::string::npos);
    ASSERT_TRUE(appContent.find(">>>>>>> topic") != std::string::npos);

    // status reports merge in progress; normal commit & checkout blocked; --continue blocked until resolved.
    std::string statusOut;
    ASSERT_TRUE(repo.getStatus(statusOut, msg));
    ASSERT_TRUE(statusOut.find("Merge in progress") != std::string::npos);
    ASSERT_TRUE(statusOut.find("both modified: app.txt (unresolved)") != std::string::npos);

    int dummyId = -1;
    ASSERT_FALSE(repo.createCommit("Should block", dummyId, msg));
    ASSERT_FALSE(repo.checkoutBranch("topic", msg));
    ASSERT_FALSE(repo.mergeContinue(msg));

    // Staging file with markers still present must still block merge --continue.
    ASSERT_TRUE(repo.addFile("app.txt", msg));
    ASSERT_FALSE(repo.mergeContinue(msg));

    // Test merge --abort restores clean main state.
    ASSERT_TRUE(repo.mergeAbort(msg));
    ASSERT_FALSE(mygit::MergeEngine::hasMergeInProgress(repo.getMyGitDir()));
    ASSERT_TRUE(repo.getStagingArea().isEmpty());
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "app.txt", appContent, msg));
    ASSERT_EQ(appContent, std::string("main edit\n"));
    std::string cleanContent;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "clean.txt", cleanContent, msg));
    ASSERT_EQ(cleanContent, std::string("c0\n"));

    // Now re-run merge, resolve conflict manually, stage, and complete via merge --continue.
    ASSERT_FALSE(repo.mergeBranch("topic", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "app.txt", "resolved\n", msg));
    ASSERT_TRUE(repo.addFile("app.txt", msg));
    ASSERT_TRUE(repo.mergeContinue(msg));
    ASSERT_FALSE(mygit::MergeEngine::hasMergeInProgress(repo.getMyGitDir()));

    const mygit::Commit* mergeCommit = repo.getCommitList().findById(1004);
    ASSERT_TRUE(mergeCommit != nullptr);
    ASSERT_EQ(mergeCommit->firstParentId, 1003);
    ASSERT_EQ(mergeCommit->secondParentId, 1002);

    // Verify clean.txt from topic survived into the merge snapshot!
    std::string mergedClean;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(
        repo.getSnapshotsDir() / "1004" / "clean.txt", mergedClean, msg));
    ASSERT_EQ(mergedClean, std::string("c1\n"));
}

void testPhase7CliDispatch() {
    mygit_test::TempDir temp("mygit_p7_cli_");
    mygit::Repository repo(temp.path());
    std::ostringstream out;
    std::ostringstream err;
    bool shouldExit = false;
    std::string ioErr;

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "x.txt", "1\n", ioErr));
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "x.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "c1"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "x.txt", "2\n", ioErr));
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "x.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "c2"}), out, err, shouldExit),
              0);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"diff", "1001", "1002"}),
                  out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("+ [new:1] 2") != std::string::npos);

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"diff", "1001"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"diff", "abc", "1002"}),
                  out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"merge"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"merge", "--continue"}),
                  out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"merge", "--abort"}),
                  out, err, shouldExit),
              1);
}

}  // namespace

int main() {
    try {
        testLcsLineDiffAndSnapshotDiff();
        testFastForwardAndCleanThreeWayMerge();
        testConflictMergeContinueAndAbort();
        testPhase7CliDispatch();
        std::cout << "[PASS] All Phase 7 LCS diff and 3-way merge tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
