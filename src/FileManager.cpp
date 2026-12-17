#include "FileManager.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

namespace mygit {

namespace fs = std::filesystem;

namespace {

bool isWithinRootByComponents(const fs::path& absRoot, const fs::path& absTarget) {
    auto rootIt = absRoot.begin();
    auto targetIt = absTarget.begin();

    for (; rootIt != absRoot.end(); ++rootIt, ++targetIt) {
        if (targetIt == absTarget.end() || *rootIt != *targetIt) {
            return false;
        }
    }
    // Must have at least one component beneath absRoot (rejects root itself).
    return targetIt != absTarget.end();
}

bool containsSymlinkInPath(const fs::path& path) {
    fs::path accumulated;
    std::error_code ec;
    for (const auto& part : path) {
        accumulated /= part;
        if (part.empty() || part == "." || part == "/") {
            continue;
        }
        fs::file_status st = fs::symlink_status(accumulated, ec);
        if (!ec && fs::is_symlink(st)) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool FileManager::normalizeRelativePath(const fs::path& repoRoot,
                                        const std::string& inputPath,
                                        std::string& outRelPath,
                                        std::string& outError) {
    outRelPath.clear();
    outError.clear();

    if (inputPath.empty()) {
        outError = "Path cannot be empty.";
        return false;
    }

    std::error_code ec;
    fs::path absRoot = fs::weakly_canonical(repoRoot, ec);
    if (ec) {
        outError = "Failed to resolve repository root: " + ec.message();
        return false;
    }

    fs::path rawInput(inputPath);
    fs::path candidate = rawInput.is_absolute() ? rawInput : (absRoot / rawInput);
    fs::path normalizedCandidate = candidate.lexically_normal();

    if (containsSymlinkInPath(normalizedCandidate)) {
        outError = "Symbolic links are not allowed: " + inputPath;
        return false;
    }

    fs::path absTarget = fs::weakly_canonical(normalizedCandidate, ec);
    if (ec) {
        outError = "Failed to resolve target path '" + inputPath + "': " + ec.message();
        return false;
    }

    fs::file_status targetStatus = fs::symlink_status(absTarget, ec);
    if (!ec && fs::is_symlink(targetStatus)) {
        outError = "Symbolic links are not allowed: " + inputPath;
        return false;
    }

    if (!isWithinRootByComponents(absRoot, absTarget)) {
        outError = "Path escapes the repository root: " + inputPath;
        return false;
    }

    fs::path rel = absTarget.lexically_relative(absRoot);
    if (rel.empty() || rel == ".") {
        outError = "Path must refer to a file inside the repository: " + inputPath;
        return false;
    }

    auto firstComp = rel.begin();
    if (firstComp == rel.end() || *firstComp == ".." || *firstComp == ".mygit") {
        outError = (*firstComp == ".mygit")
                       ? ("Access to .mygit metadata directory is forbidden: " + inputPath)
                       : ("Path escapes the repository root: " + inputPath);
        return false;
    }

    outRelPath = rel.generic_string();
    return true;
}

bool FileManager::createDirectory(const fs::path& dirPath, std::string& outError) {
    outError.clear();
    std::error_code ec;
    if (fs::exists(dirPath, ec)) {
        if (ec) {
            outError = "Failed to inspect directory '" + dirPath.string() + "': " + ec.message();
            return false;
        }
        if (!fs::is_directory(dirPath, ec)) {
            outError = "Path exists and is not a directory: " + dirPath.string();
            return false;
        }
        return true;
    }

    if (!fs::create_directories(dirPath, ec) && ec) {
        outError = "Failed to create directory '" + dirPath.string() + "': " + ec.message();
        return false;
    }
    return true;
}

bool FileManager::writeFileAtomic(const fs::path& targetPath,
                                  const std::string& content,
                                  std::string& outError) {
    outError.clear();

    if (targetPath.has_parent_path()) {
        if (!createDirectory(targetPath.parent_path(), outError)) {
            return false;
        }
    }

    fs::path tempPath = targetPath;
    tempPath += ".tmp";

    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            outError = "Failed to open temporary file for writing: " + tempPath.string();
            return false;
        }
        if (!content.empty()) {
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
        }
        out.flush();
        if (!out.good()) {
            out.close();
            std::error_code rmEc;
            fs::remove(tempPath, rmEc);
            outError = "Failed while writing temporary file: " + tempPath.string();
            return false;
        }
        out.close();
        if (!out.good()) {
            std::error_code rmEc;
            fs::remove(tempPath, rmEc);
            outError = "Failed while closing temporary file: " + tempPath.string();
            return false;
        }
    }

    std::error_code ec;
    fs::rename(tempPath, targetPath, ec);
    if (ec) {
        std::error_code rmEc;
        fs::remove(tempPath, rmEc);
        outError = "Failed to rename temporary file into '" + targetPath.string() + "': " + ec.message();
        return false;
    }
    return true;
}

bool FileManager::readFileBinary(const fs::path& path,
                                 std::string& outContent,
                                 std::string& outError) {
    outContent.clear();
    outError.clear();

    std::error_code ec;
    if (!fs::exists(path, ec) || ec) {
        outError = "File does not exist: " + path.string();
        return false;
    }
    if (!fs::is_regular_file(path, ec) || ec) {
        outError = "Path is not a regular file: " + path.string();
        return false;
    }

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        outError = "Failed to open file for reading: " + path.string();
        return false;
    }

    std::ifstream::pos_type endPos = in.tellg();
    if (endPos < 0) {
        outError = "Failed to determine size of file: " + path.string();
        return false;
    }

    const auto size = static_cast<std::size_t>(endPos);
    outContent.resize(size);
    in.seekg(0, std::ios::beg);
    if (size > 0) {
        in.read(&outContent[0], static_cast<std::streamsize>(size));
        if (!in.good()) {
            outContent.clear();
            outError = "Failed while reading file: " + path.string();
            return false;
        }
    }
    return true;
}

bool FileManager::copyFileAtomic(const fs::path& srcPath,
                                 const fs::path& dstPath,
                                 std::string& outError) {
    std::string content;
    if (!readFileBinary(srcPath, content, outError)) {
        return false;
    }
    return writeFileAtomic(dstPath, content, outError);
}

bool FileManager::isBinaryContent(const std::string& content) {
    const std::size_t limit = std::min<std::size_t>(content.size(), 8192);
    return content.find('\0', 0) < limit;
}

std::string FileManager::currentIsoTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
    std::tm localTm{};
    localtime_r(&nowTime, &localTm);

    std::ostringstream oss;
    oss << std::put_time(&localTm, "%Y-%m-%dT%H:%M:%S");
    return oss.str();
}

std::string FileManager::escapeField(const std::string& raw) {
    std::string escaped;
    escaped.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '\\') {
            escaped += "\\\\";
        } else if (ch == '\n') {
            escaped += "\\n";
        } else if (ch == '\r') {
            escaped += "\\r";
        } else {
            escaped += ch;
        }
    }
    return escaped;
}

bool FileManager::unescapeField(const std::string& escaped,
                                std::string& outRaw,
                                std::string& outError) {
    outRaw.clear();
    outError.clear();
    outRaw.reserve(escaped.size());

    for (std::size_t i = 0; i < escaped.size(); ++i) {
        if (escaped[i] != '\\') {
            outRaw += escaped[i];
            continue;
        }
        if (i + 1 >= escaped.size()) {
            outError = "Dangling escape character at end of field.";
            outRaw.clear();
            return false;
        }
        char next = escaped[++i];
        if (next == '\\') {
            outRaw += '\\';
        } else if (next == 'n') {
            outRaw += '\n';
        } else if (next == 'r') {
            outRaw += '\r';
        } else {
            outError = std::string("Unknown escape sequence: \\") + next;
            outRaw.clear();
            return false;
        }
    }
    return true;
}

}  // namespace mygit
