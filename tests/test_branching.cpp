#include "BranchManager.h"
#include "CommandParser.h"
#include "CommitGraph.h"
#include "CommitList.h"
#include "FileManager.h"
#include "Repository.h"
#include "test_helpers.h"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {

mygit::Commit makeCommitNode(int id, int p1, int p2 = -1) {
    mygit::Commit c;
    c.id = id;
    c.message = "Commit " + std::to_string(id);
    c.timestamp = "2026-12-17T23:55:00";
    c.firstParentId = p1;
    c.secondParentId = p2;
    c.snapshotDirectory = "snapshots/" + std::to_string(id);
    return c;
}

void testBranchValidationAndEmptyRepo() {
    std::string err;
    ASSERT_TRUE(mygit::BranchManager::isValidBranchName("main", err));
    ASSERT_TRUE(mygit::BranchManager::isValidBranchName("feature-1.2_a", err));

    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("HEAD", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName(".hidden", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("-bad", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("a..b", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("a/b", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("a b", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName("../escape", err));
    ASSERT_FALSE(mygit::BranchManager::isValidBranchName(std::string(65, 'x'), err));

    mygit_test::TempDir temp("mygit_p6_empty_");
    mygit::Repository repo(temp.path());
    ASSERT_TRUE(repo.init(err));
    ASSERT_TRUE(repo.load(err));

    // Cannot create branch before initial commit.
    ASSERT_FALSE(repo.createBranch("feature", err));
}

void testDivergingBranchesAndSafeCheckout() {
    mygit_test::TempDir temp("mygit_p6_switch_");
    std::string msg;
    {
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(msg));
        ASSERT_TRUE(repo.load(msg));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "base\n", msg));
        ASSERT_TRUE(repo.addFile("shared.txt", msg));
        int id1 = -1;
        ASSERT_TRUE(repo.createCommit("Base", id1, msg));

        // Create feature branch and reject duplicate.
        ASSERT_TRUE(repo.createBranch("feature", msg));
        ASSERT_FALSE(repo.createBranch("feature", msg));

        // Switch to feature, add feature-only nested file, modify shared.txt, commit.
        ASSERT_TRUE(repo.checkoutBranch("feature", msg));
        ASSERT_EQ(repo.getCurrentBranchDisplay(), std::string("feature"));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "feat\n", msg));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            temp.path() / "feat/new.txt", "only feature\n", msg));
        ASSERT_TRUE(repo.addFile("shared.txt", msg));
        ASSERT_TRUE(repo.addFile("feat/new.txt", msg));
        int id2 = -1;
        ASSERT_TRUE(repo.createCommit("Feature work", id2, msg));

        // Untracked file must survive branch switches untouched.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            temp.path() / "scratch.txt", "untracked keep\n", msg));

        // Switch back to main: feat/new.txt disappears, shared.txt reverts to "base\n", scratch survives.
        ASSERT_TRUE(repo.checkoutBranch("main", msg));
        ASSERT_EQ(repo.getCurrentBranchDisplay(), std::string("main"));
        ASSERT_FALSE(fs::exists(temp.path() / "feat/new.txt"));
        std::string content;
        ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "shared.txt", content, msg));
        ASSERT_EQ(content, std::string("base\n"));
        ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "scratch.txt", content, msg));
        ASSERT_EQ(content, std::string("untracked keep\n"));

        // Make a commit on main too so branches diverge.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "main_only.txt", "m\n", msg));
        ASSERT_TRUE(repo.addFile("main_only.txt", msg));
        int id3 = -1;
        ASSERT_TRUE(repo.createCommit("Main work", id3, msg));

        // Checkout safety: uncommitted modification blocks checkout.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "dirty\n", msg));
        ASSERT_FALSE(repo.checkoutBranch("feature", msg));
        ASSERT_EQ(repo.getCurrentBranchDisplay(), std::string("main"));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "shared.txt", "base\n", msg));

        // Checkout safety: staged file blocks checkout.
        ASSERT_TRUE(repo.addFile("scratch.txt", msg));
        ASSERT_FALSE(repo.checkoutBranch("feature", msg));
        ASSERT_TRUE(repo.unstageFile("scratch.txt", msg));

        // Checkout safety: untracked collision blocks checkout.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            temp.path() / "feat/new.txt", "conflicting untracked\n", msg));
        ASSERT_FALSE(repo.checkoutBranch("feature", msg));
        fs::remove_all(temp.path() / "feat");

        // Same-branch checkout and missing branch.
        ASSERT_TRUE(repo.checkoutBranch("main", msg));
        ASSERT_FALSE(repo.checkoutBranch("does-not-exist", msg));

        // Clean switch back to feature succeeds.
        ASSERT_TRUE(repo.checkoutBranch("feature", msg));
        ASSERT_FALSE(fs::exists(temp.path() / "main_only.txt"));
        ASSERT_TRUE(fs::exists(temp.path() / "feat/new.txt"));
    }

    // Verify branches and HEAD persist across restart.
    {
        mygit::Repository reloaded(temp.path());
        ASSERT_TRUE(reloaded.load(msg));
        ASSERT_EQ(reloaded.getCurrentBranchDisplay(), std::string("feature"));
        int mainTip = -1;
        int featTip = -1;
        ASSERT_TRUE(mygit::BranchManager::getBranchTip(reloaded.getMyGitDir(), "main", mainTip, msg));
        ASSERT_TRUE(
            mygit::BranchManager::getBranchTip(reloaded.getMyGitDir(), "feature", featTip, msg));
        ASSERT_EQ(mainTip, 1003);
        ASSERT_EQ(featTip, 1002);
    }
}

void testCommitGraphAlgorithms() {
    // Diamond DAG:
    // 1001 <- 1002 <- 1004 (merge: p1=1002, p2=1003) <- 1005
    //   ^---- 1003 <----/
    mygit::CommitList list;
    list.append(makeCommitNode(1001, -1));
    list.append(makeCommitNode(1002, 1001));
    list.append(makeCommitNode(1003, 1001));
    list.append(makeCommitNode(1004, 1002, 1003));
    list.append(makeCommitNode(1005, 1004));

    mygit::CommitGraph graph(list);
    ASSERT_FALSE(graph.hasCycle());

    const std::vector<int> dfs = graph.dfsAncestors(1005);
    ASSERT_EQ(dfs.size(), static_cast<std::size_t>(5));
    ASSERT_EQ(dfs[0], 1005);

    const std::vector<std::pair<int, int>> bfs = graph.bfsLevels(1005);
    ASSERT_EQ(bfs.size(), static_cast<std::size_t>(5));
    ASSERT_EQ(bfs[0].first, 1005);
    ASSERT_EQ(bfs[0].second, 0);
    ASSERT_EQ(bfs[1].first, 1004);
    ASSERT_EQ(bfs[1].second, 1);
    ASSERT_EQ(bfs[4].first, 1001);
    ASSERT_EQ(bfs[4].second, 3);

    ASSERT_EQ(graph.findCommonAncestor(1002, 1003), 1001);
    ASSERT_EQ(graph.findCommonAncestor(1004, 1003), 1003);
    ASSERT_EQ(graph.findCommonAncestor(1005, 1002), 1002);
    ASSERT_TRUE(graph.isAncestor(1001, 1005));
    ASSERT_TRUE(graph.isAncestor(1003, 1005));
    ASSERT_FALSE(graph.isAncestor(1005, 1001));

    // Disconnected component has no common ancestor.
    list.append(makeCommitNode(2001, -1));
    ASSERT_EQ(graph.findCommonAncestor(1005, 2001), -1);

    // Synthetic cycle detection test.
    mygit::CommitList cyclic;
    cyclic.append(makeCommitNode(1, 2));
    cyclic.append(makeCommitNode(2, 1));
    mygit::CommitGraph cyclicGraph(cyclic);
    ASSERT_TRUE(cyclicGraph.hasCycle());
}

void testPhase6CliDispatch() {
    mygit_test::TempDir temp("mygit_p6_cli_");
    mygit::Repository repo(temp.path());
    std::ostringstream out;
    std::ostringstream err;
    bool shouldExit = false;
    std::string ioErr;

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "1\n", ioErr));
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "a.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "init"}), out, err, shouldExit),
              0);

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"branch", "dev"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"checkout", "dev"}), out, err, shouldExit),
              0);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"branch"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("* dev -> #1001") != std::string::npos);
    ASSERT_TRUE(out.str().find("  main -> #1001") != std::string::npos);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"log", "--bfs"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("[depth 0]") != std::string::npos);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"log", "--dfs"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("Commit #1001") != std::string::npos);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"log", "--all"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("Commit #1001") != std::string::npos);

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"log", "--bogus"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"branch", "a", "b"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"checkout"}), out, err, shouldExit),
              1);
}

}  // namespace

int main() {
    try {
        testBranchValidationAndEmptyRepo();
        testDivergingBranchesAndSafeCheckout();
        testCommitGraphAlgorithms();
        testPhase6CliDispatch();
        std::cout << "[PASS] All Phase 6 branching and CommitGraph DAG tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
