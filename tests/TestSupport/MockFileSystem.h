/// @file MockFileSystem.h
/// @brief In-memory IFileSystem implementation for deterministic offline tests.
#pragma once

#include <cstdint>

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::test {

/// @class MockFileSystem
/// @brief Virtual in-memory filesystem with fault injection for unit tests.
/// @details Normalizes separators to POSIX '/' and rejects '..' path traversal
///          and NUL bytes so tests validate cross-platform path invariants.
class MockFileSystem final : public tfm::file::IFileSystem {
public:
    /// @brief Set the synthetic clock timestamp applied to subsequent writes.
    /// @param[in] epochMs UTC epoch milliseconds.
    void setClockMs(std::int64_t epochMs) noexcept;

    /// @brief Inject a failure code to be returned by the next mutating call.
    /// @param[in] err Error code to inject (FileError::Ok clears injection).
    void setNextError(tfm::file::FileError err) noexcept;

    /// @copydoc tfm::file::IFileSystem::exists
    [[nodiscard]] bool exists(std::string_view path) const noexcept override;

    /// @copydoc tfm::file::IFileSystem::stat
    [[nodiscard]] tfm::file::FileError stat(std::string_view path,
                                            tfm::file::FileStat& outStat) const noexcept override;

    /// @copydoc tfm::file::IFileSystem::readBytes
    [[nodiscard]] tfm::file::FileError readBytes(std::string_view path,
                                                 std::vector<std::uint8_t>& outBytes) const override;

    /// @copydoc tfm::file::IFileSystem::writeAtomic
    [[nodiscard]] tfm::file::FileError writeAtomic(std::string_view path,
                                                   const std::vector<std::uint8_t>& data) override;

    /// @copydoc tfm::file::IFileSystem::renameFile
    [[nodiscard]] tfm::file::FileError renameFile(std::string_view fromPath,
                                                  std::string_view toPath) override;

    /// @copydoc tfm::file::IFileSystem::removeFile
    [[nodiscard]] tfm::file::FileError removeFile(std::string_view path) override;

    /// @copydoc tfm::file::IFileSystem::createDirs
    [[nodiscard]] tfm::file::FileError createDirs(std::string_view path) override;

    /// @copydoc tfm::file::IFileSystem::listDir
    [[nodiscard]] tfm::file::FileError listDir(std::string_view dirPath,
                                               std::vector<tfm::file::DirEntry>& outEntries) const override;

private:
    struct FileNode final {
        std::vector<std::uint8_t> data{};
        std::int64_t mtimeMs{0};
    };

    [[nodiscard]] static bool normalizePath(std::string_view raw, std::string& outNorm);
    [[nodiscard]] static std::string parentDir(std::string_view normPath);
    [[nodiscard]] tfm::file::FileError consumeInjectedError() noexcept;

    std::map<std::string, FileNode, std::less<>> files_{};
    std::set<std::string, std::less<>> dirs_{"/"};
    std::int64_t clockMs_{1700000000000};
    tfm::file::FileError injectedError_{tfm::file::FileError::Ok};
};

} // namespace tfm::test
