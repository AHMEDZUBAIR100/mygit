#include "CommandParser.h"
#include "FileManager.h"
#include "Repository.h"
#include "test_helpers.h"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int runCli(mygit::Repository& repo,
           const std::vector<std::string>& tokens,
           std::string& outStr,
           std::string& errStr) {
    std::ostringstream out;
    std::ostringstream err;
    bool shouldExit = false;
    const int rc = mygit::CommandParser::executeCommand(
        repo, mygit::CommandParser::parseTokens(tokens), out, err, shouldExit);
    outStr = out.str();
    errStr = err.str();
    return rc;
}

void testSpacesInFilenamesAcrossFullWorkflow() {
    mygit_test::TempDir temp("mygit_p8_spaces_");
    std::string out;
    std::string err;
    std::string ioErr;

    {
        mygit::Repository repo(temp.path());
        ASSERT_EQ(runCli(repo, {"init"}, out, err), 0);

        const std::string spacedRel = "my docs/project notes.txt";
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            temp.path() / spacedRel, "hello\nline 2\n", ioErr));

        ASSERT_EQ(runCli(repo, {"add", spacedRel}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"status"}, out, err), 0);
        ASSERT_TRUE(out.find(spacedRel) != std::string::npos);

        ASSERT_EQ(runCli(repo, {"commit", "Add spaced doc"}, out, err), 0);

        ASSERT_EQ(runCli(repo, {"show", "1001"}, out, err), 0);
        ASSERT_TRUE(out.find(spacedRel) != std::string::npos);

        ASSERT_EQ(runCli(repo, {"tree", "--find", "project notes.txt"}, out, err), 0);
        ASSERT_TRUE(out.find(spacedRel) != std::string::npos);

        ASSERT_EQ(runCli(repo, {"branch", "docs"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"checkout", "docs"}, out, err), 0);

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            temp.path() / spacedRel, "hello\nbranch line\n", ioErr));
        ASSERT_EQ(runCli(repo, {"add", spacedRel}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"commit", "Update spaced doc on docs"}, out, err), 0);

        ASSERT_EQ(runCli(repo, {"diff", "1001", "1002"}, out, err), 0);
        ASSERT_TRUE(out.find("+ [new:2] branch line") != std::string::npos);

        ASSERT_EQ(runCli(repo, {"checkout", "main"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"merge", "docs"}, out, err), 0);

        // Restore 1001 then undo restore on spaced path.
        ASSERT_EQ(runCli(repo, {"restore", "1001"}, out, err), 0);
        std::string content;
        ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / spacedRel, content, ioErr));
        ASSERT_EQ(content, std::string("hello\nline 2\n"));

        ASSERT_EQ(runCli(repo, {"undo"}, out, err), 0);
        ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / spacedRel, content, ioErr));
        ASSERT_EQ(content, std::string("hello\nbranch line\n"));
    }

    // Reload after simulated restart.
    {
        mygit::Repository reloaded(temp.path());
        ASSERT_TRUE(reloaded.load(ioErr));
        ASSERT_EQ(reloaded.getCommitList().size(), static_cast<std::size_t>(2));
        ASSERT_EQ(runCli(reloaded, {"status"}, out, err), 0);
        ASSERT_TRUE(out.find("working tree clean") != std::string::npos);
    }
}

void testUninitializedAndEmptyRepoSafety() {
    // 1. Uninitialized directory: every repository command must fail cleanly with exit 1.
    {
        mygit_test::TempDir temp("mygit_p8_uninit_");
        mygit::Repository repo(temp.path());
        std::string out;
        std::string err;

        const std::vector<std::vector<std::string>> cmds = {
            {"add", "a.txt"},
            {"unstage", "a.txt"},
            {"status"},
            {"commit", "msg"},
            {"log"},
            {"show", "1001"},
            {"restore", "1001"},
            {"branch"},
            {"branch", "dev"},
            {"checkout", "main"},
            {"diff", "1001", "1002"},
            {"merge", "main"},
            {"undo"},
            {"tree"},
            {"tree", "--find", "a.txt"},
        };
        for (const auto& cmd : cmds) {
            ASSERT_EQ(runCli(repo, cmd, out, err), 1);
            ASSERT_FALSE(err.empty());
        }
    }

    // 2. Empty initialized repository: read-only inspection succeeds, mutating missing targets fail cleanly.
    {
        mygit_test::TempDir temp("mygit_p8_empty_");
        mygit::Repository repo(temp.path());
        std::string out;
        std::string err;
        ASSERT_EQ(runCli(repo, {"init"}, out, err), 0);

        ASSERT_EQ(runCli(repo, {"status"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"log"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"log", "--dfs"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"log", "--bfs"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"log", "--all"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"branch"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"checkout", "main"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"tree"}, out, err), 0);
        ASSERT_EQ(runCli(repo, {"tree", "--find", "a"}, out, err), 0);

        ASSERT_EQ(runCli(repo, {"show", "1001"}, out, err), 1);
        ASSERT_EQ(runCli(repo, {"restore", "1001"}, out, err), 1);
        ASSERT_EQ(runCli(repo, {"branch", "dev"}, out, err), 1);
        ASSERT_EQ(runCli(repo, {"diff", "1001", "1002"}, out, err), 1);
        ASSERT_EQ(runCli(repo, {"merge", "main"}, out, err), 1);
        ASSERT_EQ(runCli(repo, {"undo"}, out, err), 1);
    }
}

void testCorruptMetadataResilience() {
    std::string err;

    // 1. Corrupt HEAD.txt (empty and traversal).
    {
        mygit_test::TempDir temp("mygit_p8_corrupt_head_");
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(err));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(repo.getMyGitDir() / "HEAD.txt", "", err));
        mygit::Repository r1(temp.path());
        ASSERT_FALSE(r1.load(err));

        ASSERT_TRUE(
            mygit::FileManager::writeFileAtomic(repo.getMyGitDir() / "HEAD.txt", "../evil\n", err));
        mygit::Repository r2(temp.path());
        ASSERT_FALSE(r2.load(err));
    }

    // 2. Corrupt branch tip file (non-numeric and dangling commit ID).
    {
        mygit_test::TempDir temp("mygit_p8_corrupt_branch_");
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(err));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getBranchesDir() / "main.txt", "abc\n", err));
        mygit::Repository r1(temp.path());
        ASSERT_FALSE(r1.load(err));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getBranchesDir() / "main.txt", "9999\n", err));
        mygit::Repository r2(temp.path());
        ASSERT_FALSE(r2.load(err));
    }

    // 3. Corrupt staging_index.txt pointing to missing staged file.
    {
        mygit_test::TempDir temp("mygit_p8_corrupt_stage_");
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(err));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getMyGitDir() / "staging_index.txt", "ghost.txt\n", err));
        mygit::Repository r1(temp.path());
        ASSERT_FALSE(r1.load(err));
    }

    // 4. Corrupt undo.txt.
    {
        mygit_test::TempDir temp("mygit_p8_corrupt_undo_");
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(err));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getUndoFilePath(), "NOT_VALID_UNDO", err));
        mygit::Repository r1(temp.path());
        ASSERT_FALSE(r1.load(err));
    }

    // 5. Corrupt MERGE_HEAD.txt handled cleanly by status and merge --continue.
    {
        mygit_test::TempDir temp("mygit_p8_corrupt_merge_");
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(err));
        ASSERT_TRUE(repo.load(err));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getMyGitDir() / "MERGE_HEAD.txt", "CORRUPT_MERGE_STATE\n", err));
        std::string report;
        ASSERT_FALSE(repo.getStatus(report, err));
        ASSERT_FALSE(repo.mergeContinue(err));
    }
}

void testMultilineAndSpecialCommitMessages() {
    mygit_test::TempDir temp("mygit_p8_msgs_");
    std::string msg;
    const std::string specialMsg = "Title: fix=\"edge\"\nBody: line2\\slash\nEnd";

    {
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(msg));
        ASSERT_TRUE(repo.load(msg));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "f.txt", "data\n", msg));
        ASSERT_TRUE(repo.addFile("f.txt", msg));
        int id = -1;
        ASSERT_TRUE(repo.createCommit(specialMsg, id, msg));
    }

    {
        mygit::Repository reloaded(temp.path());
        ASSERT_TRUE(reloaded.load(msg));
        const mygit::Commit* c = reloaded.getCommitList().findById(1001);
        ASSERT_TRUE(c != nullptr);
        ASSERT_EQ(c->message, specialMsg);

        std::string logOut;
        ASSERT_TRUE(reloaded.getLog(logOut, msg));
        ASSERT_TRUE(logOut.find("Title: fix=\"edge\"") != std::string::npos);

        std::string showOut;
        ASSERT_TRUE(reloaded.showCommit(1001, showOut, msg));
        ASSERT_TRUE(showOut.find("Body: line2\\slash") != std::string::npos);
    }
}

}  // namespace

int main() {
    try {
        testSpacesInFilenamesAcrossFullWorkflow();
        testUninitializedAndEmptyRepoSafety();
        testCorruptMetadataResilience();
        testMultilineAndSpecialCommitMessages();
        std::cout << "[PASS] All Phase 8 hardening and edge-case tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
