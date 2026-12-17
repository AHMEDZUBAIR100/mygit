#include "UndoStack.h"

#include "FileManager.h"

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <system_error>
#include <utility>

namespace mygit {

namespace fs = std::filesystem;

namespace {

std::string kindToString(UndoKind kind) {
    switch (kind) {
        case UndoKind::STAGE_ADD:
            return "STAGE_ADD";
        case UndoKind::STAGE_REMOVE:
            return "STAGE_REMOVE";
        case UndoKind::WORKING_RESTORE:
            return "WORKING_RESTORE";
    }
    return "STAGE_ADD";
}

bool stringToKind(const std::string& text, UndoKind& outKind) {
    if (text == "STAGE_ADD") {
        outKind = UndoKind::STAGE_ADD;
        return true;
    }
    if (text == "STAGE_REMOVE") {
        outKind = UndoKind::STAGE_REMOVE;
        return true;
    }
    if (text == "WORKING_RESTORE") {
        outKind = UndoKind::WORKING_RESTORE;
        return true;
    }
    return false;
}

bool parseNonNegativeSize(const std::string& text, std::size_t& outSize) {
    if (text.empty() || text[0] == '-' || text[0] == ' ' || text[0] == '\t') {
        return false;
    }
    errno = 0;
    char* endPtr = nullptr;
    const unsigned long long parsed = std::strtoull(text.c_str(), &endPtr, 10);
    if (errno == ERANGE || endPtr == text.c_str() || *endPtr != '\0') {
        return false;
    }
    if (parsed > std::numeric_limits<std::size_t>::max()) {
        return false;
    }
    outSize = static_cast<std::size_t>(parsed);
    return true;
}

bool readLineFromCursor(const std::string& buffer, std::size_t& cursor, std::string& outLine) {
    if (cursor >= buffer.size()) {
        return false;
    }
    const std::size_t nlPos = buffer.find('\n', cursor);
    if (nlPos == std::string::npos) {
        outLine = buffer.substr(cursor);
        cursor = buffer.size();
    } else {
        outLine = buffer.substr(cursor, nlPos - cursor);
        cursor = nlPos + 1;
    }
    if (!outLine.empty() && outLine.back() == '\r') {
        outLine.pop_back();
    }
    return true;
}

bool parseKeyValueLine(const std::string& buffer,
                       std::size_t& cursor,
                       const std::string& expectedKey,
                       std::string& outValue,
                       std::string& outError) {
    std::string line;
    if (!readLineFromCursor(buffer, cursor, line)) {
        outError = "Unexpected end of undo file while expecting '" + expectedKey + "'.";
        return false;
    }
    const std::size_t eqPos = line.find('=');
    if (eqPos == std::string::npos) {
        outError = "Malformed undo line (missing '='): " + line;
        return false;
    }
    const std::string key = line.substr(0, eqPos);
    if (key != expectedKey) {
        outError = "Expected key '" + expectedKey + "' in undo file, got '" + key + "'.";
        return false;
    }
    outValue = line.substr(eqPos + 1);
    return true;
}

bool readRawPayload(const std::string& buffer,
                    std::size_t& cursor,
                    std::size_t length,
                    std::string& outBytes,
                    std::string& outError) {
    if (length > buffer.size() - cursor) {
        outError = "Truncated binary payload in undo file.";
        return false;
    }
    outBytes = buffer.substr(cursor, length);
    cursor += length;
    if (cursor >= buffer.size() || buffer[cursor] != '\n') {
        outError = "Missing newline terminator after undo payload.";
        return false;
    }
    ++cursor;
    return true;
}

}  // namespace

UndoStack::~UndoStack() {
    clear();
}

UndoStack::UndoStack(UndoStack&& other) noexcept : top_(other.top_), count_(other.count_) {
    other.top_ = nullptr;
    other.count_ = 0;
}

UndoStack& UndoStack::operator=(UndoStack&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    clear();
    top_ = other.top_;
    count_ = other.count_;
    other.top_ = nullptr;
    other.count_ = 0;
    return *this;
}

void UndoStack::push(const UndoOperation& op) {
    UndoNode* node = new UndoNode(op);
    node->next = top_;
    top_ = node;
    ++count_;
}

bool UndoStack::pop(UndoOperation& outOp) {
    if (top_ == nullptr) {
        return false;
    }
    UndoNode* oldTop = top_;
    outOp = std::move(oldTop->data);
    top_ = top_->next;
    delete oldTop;
    --count_;
    return true;
}

const UndoOperation* UndoStack::peek() const noexcept {
    return (top_ != nullptr) ? &top_->data : nullptr;
}

bool UndoStack::isEmpty() const noexcept {
    return count_ == 0;
}

std::size_t UndoStack::size() const noexcept {
    return count_;
}

void UndoStack::clear() noexcept {
    UndoNode* current = top_;
    while (current != nullptr) {
        UndoNode* nextNode = current->next;
        delete current;
        current = nextNode;
    }
    top_ = nullptr;
    count_ = 0;
}

bool UndoStack::saveToFile(const fs::path& filePath, std::string& outError) const {
    std::vector<const UndoOperation*> topToBottom;
    topToBottom.reserve(count_);
    const UndoNode* curr = top_;
    while (curr != nullptr) {
        topToBottom.push_back(&curr->data);
        curr = curr->next;
    }

    std::ostringstream oss(std::ios::binary);
    oss << "VERSION=1\n"
        << "OP_COUNT=" << topToBottom.size() << "\n";

    // Write bottom-to-top so loadFromFile() pushes records in chronological order.
    for (auto it = topToBottom.rbegin(); it != topToBottom.rend(); ++it) {
        const UndoOperation& op = **it;
        oss << "KIND=" << kindToString(op.kind) << "\n"
            << "DESC=" << FileManager::escapeField(op.description) << "\n"
            << "ENTRY_COUNT=" << op.entries.size() << "\n";
        for (const FileUndoEntry& entry : op.entries) {
            oss << "PATH=" << FileManager::escapeField(entry.relPath) << "\n"
                << "EXISTED=" << (entry.existedBefore ? "1" : "0") << "\n"
                << "OLD_LEN=" << entry.oldContent.size() << "\n";
            oss.write(entry.oldContent.data(),
                      static_cast<std::streamsize>(entry.oldContent.size()));
            oss << "\nNEW_LEN=" << entry.newContent.size() << "\n";
            oss.write(entry.newContent.data(),
                      static_cast<std::streamsize>(entry.newContent.size()));
            oss << "\n";
        }
    }

    return FileManager::writeFileAtomic(filePath, oss.str(), outError);
}

bool UndoStack::loadFromFile(const fs::path& filePath, std::string& outError) {
    outError.clear();
    std::error_code ec;
    if (!fs::exists(filePath, ec)) {
        if (ec) {
            outError = "Failed inspecting undo file: " + ec.message();
            return false;
        }
        clear();
        return true;
    }

    std::string raw;
    if (!FileManager::readFileBinary(filePath, raw, outError)) {
        return false;
    }

    std::size_t cursor = 0;
    std::string val;
    if (!parseKeyValueLine(raw, cursor, "VERSION", val, outError)) {
        return false;
    }
    if (val != "1") {
        outError = "Unsupported undo file VERSION.";
        return false;
    }

    if (!parseKeyValueLine(raw, cursor, "OP_COUNT", val, outError)) {
        return false;
    }
    std::size_t opCount = 0;
    if (!parseNonNegativeSize(val, opCount)) {
        outError = "Invalid OP_COUNT in undo file.";
        return false;
    }

    UndoStack loaded;
    for (std::size_t i = 0; i < opCount; ++i) {
        UndoOperation op;
        if (!parseKeyValueLine(raw, cursor, "KIND", val, outError) ||
            !stringToKind(val, op.kind)) {
            if (outError.empty()) {
                outError = "Invalid KIND in undo file.";
            }
            return false;
        }
        if (!parseKeyValueLine(raw, cursor, "DESC", val, outError) ||
            !FileManager::unescapeField(val, op.description, outError)) {
            return false;
        }
        if (!parseKeyValueLine(raw, cursor, "ENTRY_COUNT", val, outError)) {
            return false;
        }
        std::size_t entryCount = 0;
        if (!parseNonNegativeSize(val, entryCount)) {
            outError = "Invalid ENTRY_COUNT in undo file.";
            return false;
        }

        op.entries.reserve(entryCount);
        for (std::size_t j = 0; j < entryCount; ++j) {
            FileUndoEntry entry;
            if (!parseKeyValueLine(raw, cursor, "PATH", val, outError) ||
                !FileManager::unescapeField(val, entry.relPath, outError) ||
                entry.relPath.empty()) {
                if (outError.empty()) {
                    outError = "Empty PATH in undo file.";
                }
                return false;
            }
            if (!parseKeyValueLine(raw, cursor, "EXISTED", val, outError) ||
                (val != "0" && val != "1")) {
                if (outError.empty()) {
                    outError = "Invalid EXISTED flag in undo file.";
                }
                return false;
            }
            entry.existedBefore = (val == "1");

            if (!parseKeyValueLine(raw, cursor, "OLD_LEN", val, outError)) {
                return false;
            }
            std::size_t oldLen = 0;
            if (!parseNonNegativeSize(val, oldLen) ||
                !readRawPayload(raw, cursor, oldLen, entry.oldContent, outError)) {
                if (outError.empty()) {
                    outError = "Invalid OLD_LEN in undo file.";
                }
                return false;
            }

            if (!parseKeyValueLine(raw, cursor, "NEW_LEN", val, outError)) {
                return false;
            }
            std::size_t newLen = 0;
            if (!parseNonNegativeSize(val, newLen) ||
                !readRawPayload(raw, cursor, newLen, entry.newContent, outError)) {
                if (outError.empty()) {
                    outError = "Invalid NEW_LEN in undo file.";
                }
                return false;
            }

            op.entries.push_back(std::move(entry));
        }

        loaded.push(op);
    }

    if (cursor != raw.size()) {
        outError = "Unexpected trailing bytes in undo file.";
        return false;
    }

    *this = std::move(loaded);
    return true;
}

}  // namespace mygit
