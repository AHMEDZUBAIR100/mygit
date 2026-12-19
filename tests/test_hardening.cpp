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

}  // namespace

int main() {
    try {
        testSpacesInFilenamesAcrossFullWorkflow();
        testUninitializedAndEmptyRepoSafety();
        std::cout << "[PASS] All Phase 8 hardening and edge-case tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
