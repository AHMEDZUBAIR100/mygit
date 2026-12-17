#include "CommitList.h"

#include "FileManager.h"

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace mygit {

namespace {

bool parseStrictInt(const std::string& text, int& outValue) {
    if (text.empty()) {
        return false;
    }
    // Reject leading/trailing whitespace so integer fields must be exact tokens.
    if (text[0] == ' ' || text[0] == '\t') {
        return false;
    }
    errno = 0;
    char* endPtr = nullptr;
    const long parsed = std::strtol(text.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == text.c_str() || *endPtr != '\0') {
        return false;
    }
    if (parsed < std::numeric_limits<int>::min() || parsed > std::numeric_limits<int>::max()) {
        return false;
    }
    outValue = static_cast<int>(parsed);
    return true;
}

}  // namespace

CommitList::~CommitList() {
    clear();
}

CommitList::CommitList(CommitList&& other) noexcept
    : head_(other.head_), tail_(other.tail_), count_(other.count_) {
    other.head_ = nullptr;
    other.tail_ = nullptr;
    other.count_ = 0;
}

CommitList& CommitList::operator=(CommitList&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    clear();
    head_ = other.head_;
    tail_ = other.tail_;
    count_ = other.count_;
    other.head_ = nullptr;
    other.tail_ = nullptr;
    other.count_ = 0;
    return *this;
}

void CommitList::append(const Commit& commit) {
    CommitNode* node = new CommitNode(commit);
    if (tail_ == nullptr) {
        head_ = node;
        tail_ = node;
    } else {
        tail_->next = node;
        tail_ = node;
    }
    ++count_;
}

Commit* CommitList::findById(int id) {
    CommitNode* current = head_;
    while (current != nullptr) {
        if (current->data.id == id) {
            return &current->data;
        }
        current = current->next;
    }
    return nullptr;
}

const Commit* CommitList::findById(int id) const {
    const CommitNode* current = head_;
    while (current != nullptr) {
        if (current->data.id == id) {
            return &current->data;
        }
        current = current->next;
    }
    return nullptr;
}

bool CommitList::contains(int id) const {
    return findById(id) != nullptr;
}

int CommitList::getMaxId() const {
    int maxId = -1;
    const CommitNode* current = head_;
    while (current != nullptr) {
        if (current->data.id > maxId) {
            maxId = current->data.id;
        }
        current = current->next;
    }
    return maxId;
}

const CommitNode* CommitList::getHead() const noexcept {
    return head_;
}

void CommitList::displayAll(std::ostream& os) const {
    const CommitNode* current = head_;
    while (current != nullptr) {
        const Commit& c = current->data;
        os << "Commit #" << c.id << " | " << c.timestamp << " | Parents: " << c.firstParentId;
        if (c.secondParentId != -1) {
            os << ", " << c.secondParentId;
        }
        os << " | " << c.message << "\n";
        current = current->next;
    }
}

std::size_t CommitList::size() const noexcept {
    return count_;
}

bool CommitList::empty() const noexcept {
    return count_ == 0;
}

void CommitList::clear() noexcept {
    CommitNode* current = head_;
    while (current != nullptr) {
        CommitNode* nextNode = current->next;
        delete current;
        current = nextNode;
    }
    head_ = nullptr;
    tail_ = nullptr;
    count_ = 0;
}

std::string serializeCommit(const Commit& commit) {
    std::ostringstream oss;
    oss << "VERSION=1\n"
        << "ID=" << commit.id << "\n"
        << "MESSAGE=" << FileManager::escapeField(commit.message) << "\n"
        << "TIMESTAMP=" << FileManager::escapeField(commit.timestamp) << "\n"
        << "PARENT1=" << commit.firstParentId << "\n"
        << "PARENT2=" << commit.secondParentId << "\n"
        << "SNAPSHOT=" << FileManager::escapeField(commit.snapshotDirectory) << "\n"
        << "FILE_COUNT=" << commit.files.size() << "\n";
    for (const std::string& filePath : commit.files) {
        oss << "FILE=" << FileManager::escapeField(filePath) << "\n";
    }
    return oss.str();
}

bool deserializeCommit(const std::string& content,
                       Commit& outCommit,
                       std::string& outError) {
    outCommit = Commit{};
    outError.clear();

    bool hasVersion = false;
    bool hasId = false;
    bool hasMessage = false;
    bool hasTimestamp = false;
    bool hasParent1 = false;
    bool hasParent2 = false;
    bool hasSnapshot = false;
    bool hasFileCount = false;

    int version = 0;
    int fileCount = -1;

    std::istringstream iss(content);
    std::string line;
    std::size_t lineNumber = 0;

    while (std::getline(iss, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }

        const std::size_t eqPos = line.find('=');
        if (eqPos == std::string::npos) {
            outError = "Malformed commit metadata at line " + std::to_string(lineNumber) +
                       ": missing '='.";
            return false;
        }

        const std::string key = line.substr(0, eqPos);
        const std::string val = line.substr(eqPos + 1);

        if (key == "VERSION") {
            if (hasVersion) {
                outError = "Duplicate VERSION key in commit metadata.";
                return false;
            }
            if (!parseStrictInt(val, version) || version != 1) {
                outError = "Unsupported or invalid commit metadata VERSION.";
                return false;
            }
            hasVersion = true;
        } else if (key == "ID") {
            if (hasId) {
                outError = "Duplicate ID key in commit metadata.";
                return false;
            }
            if (!parseStrictInt(val, outCommit.id) || outCommit.id <= 0) {
                outError = "Invalid commit ID in metadata.";
                return false;
            }
            hasId = true;
        } else if (key == "MESSAGE") {
            if (hasMessage) {
                outError = "Duplicate MESSAGE key in commit metadata.";
                return false;
            }
            std::string err;
            if (!FileManager::unescapeField(val, outCommit.message, err)) {
                outError = "Invalid escaped MESSAGE: " + err;
                return false;
            }
            hasMessage = true;
        } else if (key == "TIMESTAMP") {
            if (hasTimestamp) {
                outError = "Duplicate TIMESTAMP key in commit metadata.";
                return false;
            }
            std::string err;
            if (!FileManager::unescapeField(val, outCommit.timestamp, err) ||
                outCommit.timestamp.empty()) {
                outError = "Invalid or empty TIMESTAMP in commit metadata.";
                return false;
            }
            hasTimestamp = true;
        } else if (key == "PARENT1") {
            if (hasParent1) {
                outError = "Duplicate PARENT1 key in commit metadata.";
                return false;
            }
            if (!parseStrictInt(val, outCommit.firstParentId) || outCommit.firstParentId < -1) {
                outError = "Invalid PARENT1 in commit metadata.";
                return false;
            }
            hasParent1 = true;
        } else if (key == "PARENT2") {
            if (hasParent2) {
                outError = "Duplicate PARENT2 key in commit metadata.";
                return false;
            }
            if (!parseStrictInt(val, outCommit.secondParentId) || outCommit.secondParentId < -1) {
                outError = "Invalid PARENT2 in commit metadata.";
                return false;
            }
            hasParent2 = true;
        } else if (key == "SNAPSHOT") {
            if (hasSnapshot) {
                outError = "Duplicate SNAPSHOT key in commit metadata.";
                return false;
            }
            std::string err;
            if (!FileManager::unescapeField(val, outCommit.snapshotDirectory, err) ||
                outCommit.snapshotDirectory.empty()) {
                outError = "Invalid or empty SNAPSHOT in commit metadata.";
                return false;
            }
            hasSnapshot = true;
        } else if (key == "FILE_COUNT") {
            if (hasFileCount) {
                outError = "Duplicate FILE_COUNT key in commit metadata.";
                return false;
            }
            if (!parseStrictInt(val, fileCount) || fileCount < 0) {
                outError = "Invalid FILE_COUNT in commit metadata.";
                return false;
            }
            hasFileCount = true;
        } else if (key == "FILE") {
            std::string filePath;
            std::string err;
            if (!FileManager::unescapeField(val, filePath, err) || filePath.empty()) {
                outError = "Invalid or empty FILE entry in commit metadata.";
                return false;
            }
            outCommit.files.push_back(filePath);
        } else {
            outError = "Unknown key '" + key + "' in commit metadata.";
            return false;
        }
    }

    if (!hasVersion || !hasId || !hasMessage || !hasTimestamp || !hasParent1 || !hasParent2 ||
        !hasSnapshot || !hasFileCount) {
        outError = "Incomplete commit metadata: missing required field(s).";
        return false;
    }

    if (outCommit.files.size() != static_cast<std::size_t>(fileCount)) {
        outError = "Commit metadata FILE_COUNT mismatch.";
        return false;
    }

    return true;
}

}  // namespace mygit
