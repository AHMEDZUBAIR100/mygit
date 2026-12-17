#ifndef MYGIT_FILE_MANAGER_H
#define MYGIT_FILE_MANAGER_H

#include <filesystem>
#include <string>

namespace mygit {

/**
 * @brief Stateless filesystem, path-safety, atomic I/O, and escaping helpers.
 */
class FileManager {
public:
    static bool normalizeRelativePath(const std::filesystem::path& repoRoot,
                                      const std::string& inputPath,
                                      std::string& outRelPath,
                                      std::string& outError);

    static bool createDirectory(const std::filesystem::path& dirPath,
                                std::string& outError);

    static bool writeFileAtomic(const std::filesystem::path& targetPath,
                                const std::string& content,
                                std::string& outError);

    static bool readFileBinary(const std::filesystem::path& path,
                               std::string& outContent,
                               std::string& outError);

    static bool copyFileAtomic(const std::filesystem::path& srcPath,
                               const std::filesystem::path& dstPath,
                               std::string& outError);

    static bool isBinaryContent(const std::string& content);

    static std::string currentIsoTimestamp();

    static std::string escapeField(const std::string& raw);

    static bool unescapeField(const std::string& escaped,
                              std::string& outRaw,
                              std::string& outError);
};

}  // namespace mygit

#endif  // MYGIT_FILE_MANAGER_H
