#include "BranchManager.h"
#include "CommandParser.h"
#include "FileManager.h"
#include "Repository.h"
#include "test_helpers.h"

#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {

void testStagingAddTimeSnapshotAndUnstage() {
    mygit_test::TempDir temp("mygit_p3_stage_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "version 1\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "src/b.txt", "b v1\n", msg));

    // Stage a.txt, then edit working a.txt afterwards.
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(repo.getStagingArea().isStaged("a.txt"));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "version 2\n", msg));

    // Staged copy must still hold version 1, while status shows unstaged modification.
    std::string stagedBytes;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(
        mygit::StagingArea::getStagedFilePath(repo.getMyGitDir(), "a.txt"), stagedBytes, msg));
    ASSERT_EQ(stagedBytes, std::string("version 1\n"));

    std::string statusReport;
    ASSERT_TRUE(repo.getStatus(statusReport, msg));
    ASSERT_TRUE(statusReport.find("new file: a.txt") != std::string::npos);
    ASSERT_TRUE(statusReport.find("modified: a.txt") != std::string::npos);
    ASSERT_TRUE(statusReport.find("src/b.txt") != std::string::npos);

    // Commit must capture add-time content ("version 1\n").
    int commitId = -1;
    ASSERT_TRUE(repo.createCommit("Initial commit", commitId, msg));
    ASSERT_EQ(commitId, 1001);
    ASSERT_TRUE(repo.getStagingArea().isEmpty());

    std::string snapBytes;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(
        repo.getSnapshotsDir() / "1001" / "a.txt", snapBytes, msg));
    ASSERT_EQ(snapBytes, std::string("version 1\n"));

    // Re-staging updates staged copy; unstage removes it cleanly.
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "version 3\n", msg));
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(mygit::FileManager::readFileBinary(
        mygit::StagingArea::getStagedFilePath(repo.getMyGitDir(), "a.txt"), stagedBytes, msg));
    ASSERT_EQ(stagedBytes, std::string("version 3\n"));

    ASSERT_TRUE(repo.addFile("src/b.txt", msg));
    ASSERT_TRUE(repo.unstageFile("src/b.txt", msg));
    ASSERT_FALSE(repo.getStagingArea().isStaged("src/b.txt"));
    ASSERT_FALSE(fs::exists(repo.getStagingDir() / "src" / "b.txt"));
    ASSERT_FALSE(repo.unstageFile("src/b.txt", msg));
}

void testSequentialCommitsAndReloadPersistence() {
    mygit_test::TempDir temp("mygit_p3_commits_");
    std::string msg;
    {
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(msg));
        ASSERT_TRUE(repo.load(msg));

        // Reject empty staging and whitespace-only message.
        int commitId = -1;
        ASSERT_FALSE(repo.createCommit("Empty staging", commitId, msg));

        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "main.cpp", "int v = 1;\n", msg));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "README.md", "# MyGit\n", msg));
        ASSERT_TRUE(repo.addFile("main.cpp", msg));
        ASSERT_TRUE(repo.addFile("README.md", msg));

        ASSERT_FALSE(repo.createCommit("   \t\n ", commitId, msg));
        ASSERT_TRUE(repo.createCommit("Commit one", commitId, msg));
        ASSERT_EQ(commitId, 1001);

        // Second commit updates only main.cpp; README.md must remain in snapshot 1002.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "main.cpp", "int v = 2;\n", msg));
        ASSERT_TRUE(repo.addFile("main.cpp", msg));
        ASSERT_TRUE(repo.createCommit("Commit two", commitId, msg));
        ASSERT_EQ(commitId, 1002);

        const mygit::Commit* c1 = repo.getCommitList().findById(1001);
        const mygit::Commit* c2 = repo.getCommitList().findById(1002);
        ASSERT_TRUE(c1 != nullptr && c1->firstParentId == -1);
        ASSERT_TRUE(c2 != nullptr && c2->firstParentId == 1001);
        ASSERT_EQ(c2->files.size(), static_cast<std::size_t>(2));

        std::string readmeSnap2;
        ASSERT_TRUE(mygit::FileManager::readFileBinary(
            repo.getSnapshotsDir() / "1002" / "README.md", readmeSnap2, msg));
        ASSERT_EQ(readmeSnap2, std::string("# MyGit\n"));

        // Stage a pending file before simulated restart.
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "pending.txt", "keep staged\n", msg));
        ASSERT_TRUE(repo.addFile("pending.txt", msg));
    }

    // Simulated restart.
    {
        mygit::Repository reloaded(temp.path());
        ASSERT_TRUE(reloaded.load(msg));
        ASSERT_EQ(reloaded.getCommitList().size(), static_cast<std::size_t>(2));
        ASSERT_EQ(reloaded.getNextCommitId(), 1003);

        int mainTip = -1;
        ASSERT_TRUE(mygit::BranchManager::getBranchTip(reloaded.getMyGitDir(), "main", mainTip, msg));
        ASSERT_EQ(mainTip, 1002);

        ASSERT_TRUE(reloaded.getStagingArea().isStaged("pending.txt"));
        ASSERT_EQ(reloaded.getStagingArea().size(), static_cast<std::size_t>(1));
    }
}

void testStatusStatesAndPathRejections() {
    mygit_test::TempDir temp("mygit_p3_status_");
    mygit_test::TempDir outside("mygit_p3_outside_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(outside.path() / "outside.txt", "no\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "tracked.txt", "one\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "to_delete.txt", "bye\n", msg));
    ASSERT_TRUE(mygit::FileManager::createDirectory(temp.path() / "subdir", msg));

    // Path safety and invalid add targets.
    ASSERT_FALSE(repo.addFile("../outside.txt", msg));
    ASSERT_FALSE(repo.addFile((outside.path() / "outside.txt").string(), msg));
    ASSERT_FALSE(repo.addFile(".mygit/HEAD.txt", msg));
    ASSERT_FALSE(repo.addFile("does_not_exist.txt", msg));
    ASSERT_FALSE(repo.addFile("subdir", msg));

    ASSERT_TRUE(repo.addFile("tracked.txt", msg));
    ASSERT_TRUE(repo.addFile("to_delete.txt", msg));
    int id = -1;
    ASSERT_TRUE(repo.createCommit("Base commit", id, msg));

    // Modify tracked.txt, delete to_delete.txt, create staged.txt and untracked.txt.
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "tracked.txt", "two\n", msg));
    fs::remove(temp.path() / "to_delete.txt");
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "staged.txt", "s\n", msg));
    ASSERT_TRUE(repo.addFile("staged.txt", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "untracked.txt", "u\n", msg));

    std::string report;
    ASSERT_TRUE(repo.getStatus(report, msg));
    ASSERT_TRUE(report.find("new file: staged.txt") != std::string::npos);
    ASSERT_TRUE(report.find("modified: tracked.txt") != std::string::npos);
    ASSERT_TRUE(report.find("deleted:  to_delete.txt") != std::string::npos);
    ASSERT_TRUE(report.find("untracked.txt") != std::string::npos);
    ASSERT_TRUE(report.find(".mygit") == std::string::npos);
}

void testPhase3CliCommands() {
    mygit_test::TempDir temp("mygit_p3_cli_");
    mygit::Repository repo(temp.path());
    std::ostringstream out;
    std::ostringstream err;
    bool shouldExit = false;
    std::string ioErr;

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "app.cpp", "int main(){}\n", ioErr));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "notes.txt", "hi\n", ioErr));

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "app.cpp"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "notes.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"unstage", "notes.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"status"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "First CLI commit"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "notes.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "-m", "Second CLI commit"}),
                  out, err, shouldExit),
              0);
    ASSERT_EQ(repo.getCommitList().size(), static_cast<std::size_t>(2));

    // Invalid arg counts fail cleanly.
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"status", "extra"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit"}), out, err, shouldExit),
              1);
}

void testLogAndShow() {
    mygit_test::TempDir temp("mygit_p4_log_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    std::string logOutput;
    ASSERT_TRUE(repo.getLog(logOutput, msg));
    ASSERT_TRUE(logOutput.find("No commits yet") != std::string::npos);

    int id1 = -1;
    int id2 = -1;
    int id3 = -1;
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "1\n", msg));
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(repo.createCommit("First commit", id1, msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "2\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "src/b.txt", "b\n", msg));
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(repo.addFile("src/b.txt", msg));
    ASSERT_TRUE(repo.createCommit("Second commit", id2, msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "3\n", msg));
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(repo.createCommit("Third commit", id3, msg));

    ASSERT_TRUE(repo.getLog(logOutput, msg));
    const std::size_t pos3 = logOutput.find("Commit #1003 (HEAD -> main)");
    const std::size_t pos2 = logOutput.find("Commit #1002");
    const std::size_t pos1 = logOutput.find("Commit #1001");
    ASSERT_TRUE(pos3 != std::string::npos);
    ASSERT_TRUE(pos2 != std::string::npos);
    ASSERT_TRUE(pos1 != std::string::npos);
    ASSERT_TRUE(pos3 < pos2 && pos2 < pos1);

    std::string details;
    ASSERT_TRUE(repo.showCommit(1002, details, msg));
    ASSERT_TRUE(details.find("Commit #1002") != std::string::npos);
    ASSERT_TRUE(details.find("FirstParent:  1001") != std::string::npos);
    ASSERT_TRUE(details.find("Second commit") != std::string::npos);
    ASSERT_TRUE(details.find("a.txt") != std::string::npos);
    ASSERT_TRUE(details.find("src/b.txt") != std::string::npos);

    ASSERT_FALSE(repo.showCommit(9999, details, msg));
}

void testRestoreAndSafeguards() {
    mygit_test::TempDir temp("mygit_p4_restore_");
    mygit::Repository repo(temp.path());
    std::string msg;
    ASSERT_TRUE(repo.init(msg));
    ASSERT_TRUE(repo.load(msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "v1\n", msg));
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "b.txt", "b1\n", msg));
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    ASSERT_TRUE(repo.addFile("b.txt", msg));
    int id1 = -1;
    ASSERT_TRUE(repo.createCommit("Commit v1", id1, msg));

    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "a.txt", "v2\n", msg));
    ASSERT_TRUE(repo.addFile("a.txt", msg));
    int id2 = -1;
    ASSERT_TRUE(repo.createCommit("Commit v2", id2, msg));

    // Create an unrelated untracked file that must survive restore.
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "notes.txt", "keep me\n", msg));

    // Clean restore of 1001 succeeds, restores v1, preserves notes.txt, and leaves main tip at 1002.
    ASSERT_TRUE(repo.restoreCommit(1001, false, msg));
    std::string content;
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "a.txt", content, msg));
    ASSERT_EQ(content, std::string("v1\n"));
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "notes.txt", content, msg));
    ASSERT_EQ(content, std::string("keep me\n"));
    int mainTip = -1;
    ASSERT_TRUE(mygit::BranchManager::getBranchTip(repo.getMyGitDir(), "main", mainTip, msg));
    ASSERT_EQ(mainTip, 1002);

    // Working tree is now modified relative to tip 1002; restore without --force must refuse.
    ASSERT_FALSE(repo.restoreCommit(1002, false, msg));
    ASSERT_TRUE(msg.find("--force") != std::string::npos);
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "a.txt", content, msg));
    ASSERT_EQ(content, std::string("v1\n"));

    // Restore with --force succeeds and brings back v2.
    ASSERT_TRUE(repo.restoreCommit(1002, true, msg));
    ASSERT_TRUE(mygit::FileManager::readFileBinary(temp.path() / "a.txt", content, msg));
    ASSERT_EQ(content, std::string("v2\n"));

    // Staged change blocks restore without --force.
    ASSERT_TRUE(repo.addFile("notes.txt", msg));
    ASSERT_FALSE(repo.restoreCommit(1001, false, msg));
    ASSERT_TRUE(repo.unstageFile("notes.txt", msg));

    // Missing commit fails cleanly.
    ASSERT_FALSE(repo.restoreCommit(9999, true, msg));
}

void testPhase4CliDispatch() {
    mygit_test::TempDir temp("mygit_p4_cli_");
    mygit::Repository repo(temp.path());
    std::ostringstream out;
    std::ostringstream err;
    bool shouldExit = false;
    std::string ioErr;

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"init"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "f.txt", "one\n", ioErr));
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "f.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "c1"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(mygit::FileManager::writeFileAtomic(temp.path() / "f.txt", "two\n", ioErr));
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"add", "f.txt"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"commit", "c2"}), out, err, shouldExit),
              0);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"log"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("Commit #1002") != std::string::npos);

    out.str("");
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"show", "1001"}), out, err, shouldExit),
              0);
    ASSERT_TRUE(out.str().find("f.txt") != std::string::npos);

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"show", "abc"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"show", "9999"}), out, err, shouldExit),
              1);

    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"restore", "1001"}), out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"restore", "1002"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"restore", "1002", "--force"}),
                  out, err, shouldExit),
              0);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"restore", "badid"}), out, err, shouldExit),
              1);
    ASSERT_EQ(mygit::CommandParser::executeCommand(
                  repo, mygit::CommandParser::parseTokens({"log", "extra"}), out, err, shouldExit),
              1);
}

}  // namespace

int main() {
    try {
        testStagingAddTimeSnapshotAndUnstage();
        testSequentialCommitsAndReloadPersistence();
        testStatusStatesAndPathRejections();
        testPhase3CliCommands();
        testLogAndShow();
        testRestoreAndSafeguards();
        testPhase4CliDispatch();
        std::cout << "[PASS] All Phase 3 & Phase 4 repository tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
