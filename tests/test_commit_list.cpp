#include "Commit.h"
#include "CommitList.h"
#include "FileManager.h"
#include "Repository.h"
#include "test_helpers.h"

#include <iostream>
#include <sstream>
#include <string>
#include <utility>

namespace {

mygit::Commit makeSampleCommit(int id,
                               const std::string& msg,
                               int p1 = -1,
                               int p2 = -1) {
    mygit::Commit c;
    c.id = id;
    c.message = msg;
    c.timestamp = "2026-12-17T23:05:00";
    c.firstParentId = p1;
    c.secondParentId = p2;
    c.snapshotDirectory = "snapshots/" + std::to_string(id);
    c.files = {"main.cpp", "src/app.cpp"};
    return c;
}

void testCommitListOperations() {
    mygit::CommitList list;
    ASSERT_TRUE(list.empty());
    ASSERT_EQ(list.size(), static_cast<std::size_t>(0));
    ASSERT_TRUE(list.getHead() == nullptr);
    ASSERT_EQ(list.getMaxId(), -1);
    ASSERT_TRUE(list.findById(1001) == nullptr);

    list.append(makeSampleCommit(1001, "Initial commit", -1));
    ASSERT_FALSE(list.empty());
    ASSERT_EQ(list.size(), static_cast<std::size_t>(1));
    ASSERT_EQ(list.getMaxId(), 1001);
    ASSERT_TRUE(list.contains(1001));
    ASSERT_FALSE(list.contains(1002));

    list.append(makeSampleCommit(1002, "Second commit", 1001));
    list.append(makeSampleCommit(1003, "Third commit", 1002));
    ASSERT_EQ(list.size(), static_cast<std::size_t>(3));
    ASSERT_EQ(list.getMaxId(), 1003);

    // Search first, middle, last, and missing IDs.
    mygit::Commit* first = list.findById(1001);
    mygit::Commit* middle = list.findById(1002);
    mygit::Commit* last = list.findById(1003);
    ASSERT_TRUE(first != nullptr && first->message == "Initial commit");
    ASSERT_TRUE(middle != nullptr && middle->message == "Second commit");
    ASSERT_TRUE(last != nullptr && last->message == "Third commit");
    ASSERT_TRUE(list.findById(9999) == nullptr);

    const mygit::CommitList& constRef = list;
    ASSERT_TRUE(constRef.findById(1002) != nullptr);
    ASSERT_TRUE(constRef.findById(4242) == nullptr);

    std::ostringstream oss;
    list.displayAll(oss);
    ASSERT_TRUE(oss.str().find("Commit #1001") != std::string::npos);
    ASSERT_TRUE(oss.str().find("Commit #1002") != std::string::npos);
    ASSERT_TRUE(oss.str().find("Commit #1003") != std::string::npos);

    // Clear and re-append.
    list.clear();
    ASSERT_TRUE(list.empty());
    ASSERT_EQ(list.size(), static_cast<std::size_t>(0));
    ASSERT_TRUE(list.getHead() == nullptr);
    ASSERT_TRUE(list.findById(1001) == nullptr);

    list.append(makeSampleCommit(1004, "After clear", -1));
    ASSERT_EQ(list.size(), static_cast<std::size_t>(1));
    ASSERT_EQ(list.getMaxId(), 1004);
}

void testMoveAndScaleUnderAsan() {
    mygit::CommitList src;
    for (int i = 1; i <= 200; ++i) {
        src.append(makeSampleCommit(1000 + i, "Commit " + std::to_string(i), i > 1 ? 999 + i : -1));
    }
    ASSERT_EQ(src.size(), static_cast<std::size_t>(200));
    ASSERT_EQ(src.getMaxId(), 1200);

    mygit::CommitList moved(std::move(src));
    ASSERT_TRUE(src.empty());
    ASSERT_TRUE(src.getHead() == nullptr);
    ASSERT_EQ(moved.size(), static_cast<std::size_t>(200));
    ASSERT_TRUE(moved.findById(1150) != nullptr);

    mygit::CommitList assigned;
    assigned.append(makeSampleCommit(1, "old"));
    assigned = std::move(moved);
    ASSERT_TRUE(moved.empty());
    ASSERT_EQ(assigned.size(), static_cast<std::size_t>(200));
    ASSERT_TRUE(assigned.findById(1) == nullptr);
    ASSERT_TRUE(assigned.findById(1200) != nullptr);

    // Self-move safety.
    mygit::CommitList& alias = assigned;
    assigned = std::move(alias);
    ASSERT_EQ(assigned.size(), static_cast<std::size_t>(200));
    ASSERT_TRUE(assigned.findById(1001) != nullptr);
}

void testCommitSerializationRoundTripAndErrors() {
    mygit::Commit original;
    original.id = 1007;
    original.message = "Merge 'feat'=\"x\"\nLine 2\\tail\r\n";
    original.timestamp = "2026-12-17T23:10:00";
    original.firstParentId = 1005;
    original.secondParentId = 1006;
    original.snapshotDirectory = "snapshots/1007";
    original.files = {"README.md", "dir with spaces/file=1.txt"};

    const std::string serialized = mygit::serializeCommit(original);
    mygit::Commit decoded;
    std::string err;
    ASSERT_TRUE(mygit::deserializeCommit(serialized, decoded, err));
    ASSERT_EQ(decoded.id, original.id);
    ASSERT_EQ(decoded.message, original.message);
    ASSERT_EQ(decoded.timestamp, original.timestamp);
    ASSERT_EQ(decoded.firstParentId, original.firstParentId);
    ASSERT_EQ(decoded.secondParentId, original.secondParentId);
    ASSERT_EQ(decoded.snapshotDirectory, original.snapshotDirectory);
    ASSERT_EQ(decoded.files.size(), original.files.size());
    ASSERT_EQ(decoded.files[0], original.files[0]);
    ASSERT_EQ(decoded.files[1], original.files[1]);

    // Malformed metadata tests.
    mygit::Commit bad;
    ASSERT_FALSE(mygit::deserializeCommit("BADLINE_WITHOUT_EQUALS\n", bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=2\nID=1\nMESSAGE=m\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\nFILE_COUNT=0\n",
        bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=1\nID=12abc\nMESSAGE=m\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\nFILE_COUNT=0\n",
        bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=1\nID=1001\nMESSAGE=m\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\nFILE_COUNT=2\nFILE=a.txt\n",
        bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=1\nID=1001\nMESSAGE=bad\\q\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\nFILE_COUNT=0\n",
        bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=1\nID=1001\nMESSAGE=m\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\n",
        bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=1\nID=1001\nID=1002\nMESSAGE=m\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\nFILE_COUNT=0\n",
        bad, err));
    ASSERT_FALSE(mygit::deserializeCommit(
        "VERSION=1\nID=1001\nMESSAGE=m\nTIMESTAMP=t\nPARENT1=-1\nPARENT2=-1\nSNAPSHOT=s\nFILE_COUNT=0\nEXTRA=1\n",
        bad, err));
}

void testRepositoryPersistenceAndReload() {
    mygit_test::TempDir temp("mygit_p2_repo_");
    std::string msg;
    {
        mygit::Repository repo(temp.path());
        ASSERT_TRUE(repo.init(msg));
        ASSERT_TRUE(repo.load(msg));
        ASSERT_EQ(repo.getNextCommitId(), 1001);
        ASSERT_EQ(repo.getCommitList().size(), static_cast<std::size_t>(0));

        // Record out-of-order IDs to verify deterministic ascending reload order.
        ASSERT_TRUE(repo.recordCommit(makeSampleCommit(1002, "Second", 1001), msg));
        ASSERT_TRUE(repo.recordCommit(makeSampleCommit(1001, "First", -1), msg));
        ASSERT_TRUE(repo.recordCommit(makeSampleCommit(1003, "Merge commit", 1001, 1002), msg));
        ASSERT_EQ(repo.getNextCommitId(), 1004);
    }

    // Simulated restart with fresh Repository object.
    {
        mygit::Repository reloaded(temp.path());
        ASSERT_TRUE(reloaded.load(msg));
        ASSERT_EQ(reloaded.getNextCommitId(), 1004);
        ASSERT_EQ(reloaded.getCommitList().size(), static_cast<std::size_t>(3));

        const mygit::CommitNode* node = reloaded.getCommitList().getHead();
        ASSERT_TRUE(node != nullptr && node->data.id == 1001);
        node = node->next;
        ASSERT_TRUE(node != nullptr && node->data.id == 1002);
        node = node->next;
        ASSERT_TRUE(node != nullptr && node->data.id == 1003 &&
                    node->data.secondParentId == 1002);
        ASSERT_TRUE(node->next == nullptr);
    }
}

void testCorruptMetadataHandling() {
    // 1. Corrupt commit metadata file.
    {
        mygit_test::TempDir temp("mygit_p2_corrupt1_");
        mygit::Repository repo(temp.path());
        std::string err;
        ASSERT_TRUE(repo.init(err));
        ASSERT_TRUE(repo.recordCommit(makeSampleCommit(1001, "Valid", -1), err));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getCommitsDir() / "1001.txt", "BROKEN_DATA", err));

        mygit::Repository reloadRepo(temp.path());
        ASSERT_FALSE(reloadRepo.load(err));
        ASSERT_FALSE(err.empty());
        ASSERT_TRUE(reloadRepo.getCommitList().empty());
    }

    // 2. Mismatched filename vs ID inside commit metadata.
    {
        mygit_test::TempDir temp("mygit_p2_corrupt2_");
        mygit::Repository repo(temp.path());
        std::string err;
        ASSERT_TRUE(repo.init(err));
        mygit::Commit c = makeSampleCommit(1002, "Mismatch", -1);
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getCommitsDir() / "1001.txt", mygit::serializeCommit(c), err));

        mygit::Repository reloadRepo(temp.path());
        ASSERT_FALSE(reloadRepo.load(err));
        ASSERT_TRUE(err.find("mismatched") != std::string::npos);
    }

    // 3. Malformed filename in commits directory.
    {
        mygit_test::TempDir temp("mygit_p2_corrupt3_");
        mygit::Repository repo(temp.path());
        std::string err;
        ASSERT_TRUE(repo.init(err));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getCommitsDir() / "not_a_number.txt", "anything", err));

        mygit::Repository reloadRepo(temp.path());
        ASSERT_FALSE(reloadRepo.load(err));
    }

    // 4. Corrupt config.txt.
    {
        mygit_test::TempDir temp("mygit_p2_corrupt4_");
        mygit::Repository repo(temp.path());
        std::string err;
        ASSERT_TRUE(repo.init(err));
        ASSERT_TRUE(mygit::FileManager::writeFileAtomic(
            repo.getMyGitDir() / "config.txt", "VERSION=1\nNEXT_ID=xyz\n", err));

        mygit::Repository reloadRepo(temp.path());
        ASSERT_FALSE(reloadRepo.load(err));
    }
}

}  // namespace

int main() {
    try {
        testCommitListOperations();
        testMoveAndScaleUnderAsan();
        testCommitSerializationRoundTripAndErrors();
        testRepositoryPersistenceAndReload();
        testCorruptMetadataHandling();
        std::cout << "[PASS] All Phase 2 CommitList and persistence tests passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        return 1;
    }
}
