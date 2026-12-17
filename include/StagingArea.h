#ifndef MYGIT_STAGING_AREA_H
#define MYGIT_STAGING_AREA_H

#include <cstddef>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace mygit {

/**
 * @brief Manages staged relative file paths and add-time copies under .mygit/staging/.
 */
class StagingArea {
public:
    bool load(const std::filesystem::path& mygitDir, std::string& outError);
    bool saveIndex(const std::filesystem::path& mygitDir, std::string& outError) const;

    bool stageFile(const std::filesystem::path& repoRoot,
                   const std::filesystem::path& mygitDir,
                   const std::string& relPath,
                   std::string& outError);

    bool unstageFile(const std::filesystem::path& mygitDir,
                     const std::string& relPath,
                     std::string& outError);

    bool restoreStagedBytes(const std::filesystem::path& mygitDir,
                            const std::string& relPath,
                            const std::string& content,
                            std::string& outError);

    bool clear(const std::filesystem::path& mygitDir, std::string& outError);
    void resetInMemory();

    bool isStaged(const std::string& relPath) const;
    bool isEmpty() const;
    std::size_t size() const;
    std::vector<std::string> getStagedFiles() const;

    static std::filesystem::path getStagedFilePath(const std::filesystem::path& mygitDir,
                                                   const std::string& relPath);

private:
    std::set<std::string> stagedFiles_;
};

}  // namespace mygit

#endif  // MYGIT_STAGING_AREA_H
