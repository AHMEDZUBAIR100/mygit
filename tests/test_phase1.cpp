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

void testInitAndDuplicateInit() {
    mygit_test::TempDir temp("mygit_p1_init_");
    mygit::Repository repo(temp.path());

    ASSERT_FALSE(repo.isInitialized());
    ASSERT_EQ(repo.getCurrentBranchDisplay(), std::string(""));

    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.isInitialized());
    ASSERT_EQ(repo.getCurrentBranchDisplay(), std::string("main"));

    ASSERT_TRUE(fs::is_directory(repo.getMyGitDir()));
    ASSERT_TRUE(fs::is_directory(repo.getCommitsDir()));
    ASSERT_TRUE(fs::is_directory(repo.getSnapshotsDir()));
    ASSERT_TRUE(fs::is_directory(repo.getBranchesDir()));
    ASSERT_TRUE(fs::is_directory(repo.getStagingDir()));

    std::string content;
    std::string err;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(repo.getMyGitDir() / "config.txt", content, err));
    ASSERT_EQ(content, std::string("VERSION=1\nNEXT_ID=1001\n"));

    ASSERT_TRUE(mygit::FileManager::readFileBinary(repo.getMyGitDir() / "HEAD.txt", content, err));
    ASSERT_EQ(content, std::string("main\n"));

    ASSERT_TRUE(mygit::FileManager::readFileBinary(repo.getBranchesDir() / "main.txt", content, err));
    ASSERT_EQ(content, std::string("-1\n"));

    ASSERT_TRUE(mygit::FileManager::readFileBinary(repo.getMyGitDir() / "staging_index.txt", content, err));
    ASSERT_EQ(content, std::string(""));

    // Modify HEAD marker to verify duplicate init does NOT overwrite existing metadata.
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(repo.getMyGitDir() / "HEAD.txt", "feature\n", err));
    std::string dupMsg;
    ASSERT_FALSE(repo.init(dupMsg));
    ASSERT_FALSE(dupMsg.empty());
    ASSERT_TRUE(mygit::FileManager::readFileBinary(repo.getMyGitDir() / "HEAD.txt", content, err));
    ASSERT_EQ(content, std::string("feature\n"));
}

void testPathSafety() {
    mygit_test::TempDir temp("mygit_p1_paths_");
    mygit_test::TempDir sibling("mygit_p1_paths_sibling_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));

    std::string err;
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "main.cpp", "int main(){}\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "src/app.cpp", "// app\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "README.md", "# MyGit\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(sibling.path() / "outside.txt", "secret\n", err));

    std::string rel;
    ASSERT_TRUE(mygit::FileManager::normalizeRelativePath(temp.path(), "main.cpp", rel, err));
    ASSERT_EQ(rel, std::string("main.cpp"));

    ASSERT_TRUE(mygit::FileManager::normalizeRelativePath(temp.path(), "src/app.cpp", rel, err));
    ASSERT_EQ(rel, std::string("src/app.cpp"));

    ASSERT_TRUE(mygit::FileManager::normalizeRelativePath(temp.path(), "./src/../README.md", rel, err));
    ASSERT_EQ(rel, std::string("README.md"));

    // Reject empty, outside repo, .mygit internals, and root itself.
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), "", rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), "../outside.txt", rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), "a/../../outside.txt", rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), "/etc/passwd", rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(
        temp.path(), (sibling.path() / "outside.txt").string(), rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), ".mygit", rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), ".mygit/HEAD.txt", rel, err));
    ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), ".", rel, err));

    // Reject symlinks.
    std::error_code ec;
    fs::create_symlink(temp.path() / "README.md", temp.path() / "link_readme.md", ec);
    if (!ec) {
        ASSERT_FALSE(mygit::FileManager::normalizeRelativePath(temp.path(), "link_readme.md", rel, err));
    }
}

void testFileAndEscapeHelpers() {
    mygit_test::TempDir temp("mygit_p1_io_");
    std::string err;

    const fs::path target = temp.path() / "nested" / "data.txt";
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(target, "first version\n", err));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(target, "second version\n", err));

    std::string readBack;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(target, readBack, err));
    ASSERT_EQ(readBack, std::string("second version\n"));
    ASSERT_FALSE(fs::exists(target.string() + ".tmp"));

    const fs::path copied = temp.path() / "nested" / "copy.txt";
    ASSERT_TRUE(mygit::FileManager::copyFileAtomic(target, copied, err));
    ASSERT_TRUE(mygit::FileManager::readFileBinary(copied, readBack, err));
    ASSERT_EQ(readBack, std::string("second version\n"));

    ASSERT_FALSE(mygit::FileManager::isBinaryContent("plain text\nline 2\n"));
    std::string binaryData = "abc";
    binaryData.push_back('\0');
    binaryData += "def";
    ASSERT_TRUE(mygit::FileManager::isBinaryContent(binaryData));

    const std::string raw = "Line 1\nLine 2\\path\r\nKey=Val \"quoted\"";
    const std::string escaped = mygit::FileManager::escapeField(raw);
    std::string unescaped;
    ASSERT_TRUE(mygit::FileManager::unescapeField(escaped, unescaped, err));
    ASSERT_EQ(unescaped, raw);

    ASSERT_FALSE(mygit::FileManager::unescapeField("bad\\", unescaped, err));
    ASSERT_FALSE(mygit::FileManager::unescapeField("bad\\x", unescaped, err));

    const std::string ts = mygit::FileManager::currentIsoTimestamp();
    ASSERT_EQ(ts.size(), static_cast<std::size_t>(19));
    ASSERT_EQ(ts[4], '-');
    ASSERT_EQ(ts[10], 'T');
}

void testCommandParserAndCliDispatch() {
    std::vector<std::string> tokens;
    std::string err;

    ASSERT_TRUE(mygit::CommandParser::tokenizeLine("  commit   \"Initial project\"  ", tokens, err));
    ASSERT_EQ(tokens.size(), static_cast<std::size_t>(2));
    ASSERT_EQ(tokens[0], std::string("commit"));
    ASSERT_EQ(tokens[1], std::string("Initial project"));

    ASSERT_TRUE(mygit::CommandParser::tokenizeLine("commit 'single \"quoted\" msg' \"a \\\"b\\\"\"", tokens, err));
    ASSERT_EQ(tokens.size(), static_cast<std::size_t>(3));
    ASSERT_EQ(tokens[1], std::string("single \"quoted\" msg"));
    ASSERT_EQ(tokens[2], std::string("a \"b\""));

    ASSERT_TRUE(mygit::CommandParser::tokenizeLine("commit \"\"", tokens, err));
    ASSERT_EQ(tokens.size(), static_cast<std::size_t>(2));
    ASSERT_EQ(tokens[1], std::string(""));

    ASSERT_FALSE(mygit::CommandParser::tokenizeLine("commit \"unterminated", tokens, err));
    ASSERT_FALSE(mygit::CommandParser::tokenizeLine("commit 'unterminated", tokens, err));
    ASSERT_FALSE(mygit::CommandParser::tokenizeLine("add trailing\\", tokens, err));

    mygit_test::TempDir temp("mygit_p1_cli_");
    mygit::Repository repo(temp.path());
    std::ostringstream out;
    std::ostringstream errStream;
    bool shouldExit = false;

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init"}), out, errStream, shouldExit),
              0);
    ASSERT_FALSE(shouldExit);
    ASSERT_TRUE(repo.isInitialized());

    // Duplicate init returns non-zero.
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init"}), out, errStream, shouldExit),
              1);

    // Extra args to init returns non-zero.
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init", "extra"}), out, errStream, shouldExit),
              1);

    // Help succeeds.
    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"help"}), out, errStream, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("init") != std::string::npos);

    // Planned command fails cleanly with helpful message.
    errStream.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"status"}), out, errStream, shouldExit),
              1);
    ASSERT_TRUE(errStream.str().find("upcoming phase") != std::string::npos);

    // Unknown command fails cleanly.
    errStream.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"foobar"}), out, errStream, shouldExit),
              1);
    ASSERT_TRUE(errStream.str().find("Unknown command") != std::string::npos);

    // Exit sets shouldExit = true.
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"exit"}), out, errStream, shouldExit),
              0);
    ASSERT_TRUE(shouldExit);
}

}  // namespace

int main() {
    try {
        testInitAndDuplicateInit();
        testPathSafety();
        testFileAndEscapeHelpers();
        testCommandParserAndCliDispatch();
        std::cout << "[PASS] All Phase 1 tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
