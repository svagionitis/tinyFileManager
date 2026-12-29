/// @file MockFileSystem.h
/// @brief In-memory IFileSystem implementation for deterministic offline tests.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::test {

/// @class MockFileSystem
/// @brief Thread-safe virtual in-memory filesystem with fault injection for unit tests.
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

    /// @brief Inject a failure code for the next syncFile() or writeAtomic() file barrier.
    void setNextSyncFileError(tfm::file::FileError err) noexcept;

    /// @brief Inject a failure code for the next syncDir() or writeAtomic() dir barrier.
    void setNextSyncDirError(tfm::file::FileError err) noexcept;

    /// @brief Inject a failure code for the next setPrivateMode() call.
    void setNextPrivateModeError(tfm::file::FileError err) noexcept;

    /// @brief Return total successful setPrivateMode() calls recorded.
    [[nodiscard]] std::size_t privateModeCount() const noexcept;

    /// @brief Fail renameFile() after `okCount` successful renames (simulates mid-batch power cut).
    void setRenameFailAfter(std::size_t okCount, tfm::file::FileError err) noexcept;

    /// @brief Clear rename fault injection.
    void clearRenameFail() noexcept;

    /// @brief Return total successful syncFile() barrier invocations recorded.
    [[nodiscard]] std::size_t syncFileCount() const noexcept;

    /// @brief Return total successful syncDir() barrier invocations recorded.
    [[nodiscard]] std::size_t syncDirCount() const noexcept;

    /// @brief Return ordered durability operation log ("write:<p>", "syncFile:<p>", "rename:<f>-><t>", "syncDir:<d>").
    [[nodiscard]] std::vector<std::string> barrierLog() const;

    /// @brief Clear recorded barrier counts and log.
    void clearBarrierLog();

    /// @brief Map a path prefix to a simulated physical device root.
    /// @param[in] prefix Directory prefix (normalized to POSIX '/').
    /// @param[in] info Simulated DeviceRootInfo returned by resolveDeviceRoot().
    void setDeviceRoot(std::string_view prefix, tfm::file::DeviceRootInfo info);

    /// @brief Configure simulated available free bytes for paths under prefix.
    /// @param[in] prefix Directory prefix (normalized to POSIX '/').
    /// @param[in] freeBytes Available bytes returned by queryFreeSpace().
    void setFreeSpaceBytes(std::string_view prefix, std::uint64_t freeBytes);

    /// @brief Inject a persistent listDir error for a specific directory path.
    /// @param[in] dirPath Directory path to fail on listDir/listDirFast.
    /// @param[in] err Error code to return (FileError::Ok clears the fault).
    void setDirError(std::string_view dirPath, tfm::file::FileError err);

    /// @brief Inject a persistent readRange fault when reading a path at or past minOffset.
    /// @param[in] path File path to fault on readRange.
    /// @param[in] minOffset Minimum byte offset at which the fault triggers.
    /// @param[in] err Error code to return (FileError::Ok clears the fault).
    void setReadRangeFault(std::string_view path,
                           std::uint64_t minOffset,
                           tfm::file::FileError err);

    /// @brief Create a simulated hardlink sharing the same (deviceId, fileId) and content.
    /// @param[in] existingPath Existing file path.
    /// @param[in] linkPath New link path whose parent directory must exist.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] tfm::file::FileError createHardlink(std::string_view existingPath,
                                                      std::string_view linkPath);

    /// @brief Configure artificial sleep delay during listDirFast for concurrency tests.
    /// @param[in] delayMs Milliseconds to sleep outside the internal lock per listDir call.
    void setListDirDelayMs(std::uint32_t delayMs) noexcept;

    /// @brief Return the peak concurrent listDir/listDirFast calls observed for a device ID.
    /// @param[in] deviceId Device root identifier.
    /// @return Maximum simultaneous active listDir calls recorded on that device.
    [[nodiscard]] std::uint32_t peakListOps(std::string_view deviceId) const;

    /// @brief Reset peak concurrency counters.
    void resetPeakStats();

    /// @copydoc tfm::file::IFileSystem::exists
    [[nodiscard]] bool exists(std::string_view path) const noexcept override;

    /// @copydoc tfm::file::IFileSystem::stat
    [[nodiscard]] tfm::file::FileError stat(std::string_view path,
                                            tfm::file::FileStat& outStat) const noexcept override;

    /// @copydoc tfm::file::IFileSystem::readBytes
    [[nodiscard]] tfm::file::FileError readBytes(std::string_view path,
                                                 std::vector<std::uint8_t>& outBytes) const override;

    /// @copydoc tfm::file::IFileSystem::readRange
    [[nodiscard]] tfm::file::FileError readRange(std::string_view path,
                                                 std::uint64_t offset,
                                                 std::size_t maxBytes,
                                                 std::vector<std::uint8_t>& outBytes) const override;

    /// @copydoc tfm::file::IFileSystem::writeAtomic
    [[nodiscard]] tfm::file::FileError writeAtomic(std::string_view path,
                                                   const std::vector<std::uint8_t>& data) override;

    /// @copydoc tfm::file::IFileSystem::writeRange
    [[nodiscard]] tfm::file::FileError writeRange(std::string_view path,
                                                  std::uint64_t offset,
                                                  const std::vector<std::uint8_t>& data,
                                                  bool truncate = false) override;

    /// @copydoc tfm::file::IFileSystem::renameFile
    [[nodiscard]] tfm::file::FileError renameFile(std::string_view fromPath,
                                                  std::string_view toPath) override;

    /// @copydoc tfm::file::IFileSystem::removeFile
    [[nodiscard]] tfm::file::FileError removeFile(std::string_view path) override;

    /// @copydoc tfm::file::IFileSystem::moveToTrash
    [[nodiscard]] tfm::file::FileError moveToTrash(std::string_view path) override;

    /// @brief Return normalized paths moved to Trash via moveToTrash().
    [[nodiscard]] std::vector<std::string> trashedPaths() const;

    /// @copydoc tfm::file::IFileSystem::syncFile
    [[nodiscard]] tfm::file::FileError syncFile(std::string_view path) override;

    /// @copydoc tfm::file::IFileSystem::syncDir
    [[nodiscard]] tfm::file::FileError syncDir(std::string_view dirPath) override;

    /// @copydoc tfm::file::IFileSystem::createDirs
    [[nodiscard]] tfm::file::FileError createDirs(std::string_view path) override;

    /// @copydoc tfm::file::IFileSystem::listDir
    [[nodiscard]] tfm::file::FileError listDir(std::string_view dirPath,
                                               std::vector<tfm::file::DirEntry>& outEntries) const override;

    /// @copydoc tfm::file::IFileSystem::listDirFast
    [[nodiscard]] tfm::file::FileError listDirFast(std::string_view dirPath,
                                                   tfm::file::ListOrder order,
                                                   tfm::file::SymlinkPolicy symlinks,
                                                   std::vector<tfm::file::DirEntry>& outEntries) const override;

    /// @copydoc tfm::file::IFileSystem::createFileExclusive
    [[nodiscard]] tfm::file::FileError createFileExclusive(
        std::string_view path,
        const std::vector<std::uint8_t>& data) override;

    /// @copydoc tfm::file::IFileSystem::queryFreeSpace
    [[nodiscard]] tfm::file::FileError queryFreeSpace(
        std::string_view path,
        std::uint64_t& outFreeBytes) const override;

    /// @copydoc tfm::file::IFileSystem::resolveDeviceRoot
    [[nodiscard]] tfm::file::FileError resolveDeviceRoot(std::string_view path,
                                                         tfm::file::DeviceRootInfo& outInfo) const override;

    /// @copydoc tfm::file::IFileSystem::setPrivateMode
    [[nodiscard]] tfm::file::FileError setPrivateMode(std::string_view path) override;

private:
    struct FileNode final {
        std::vector<std::uint8_t> data{};
        std::int64_t mtimeMs{0};
        std::uint64_t deviceId{1U};
        std::uint64_t fileId{0U};
    };

    struct ReadRangeFault final {
        std::uint64_t minOffset{0U};
        tfm::file::FileError err{tfm::file::FileError::Ok};
    };

    [[nodiscard]] static bool normalizePath(std::string_view raw, std::string& outNorm);
    [[nodiscard]] static std::string parentDir(std::string_view normPath);
    [[nodiscard]] tfm::file::FileError consumeInjectedError() noexcept;
    [[nodiscard]] tfm::file::DeviceRootInfo lookupDeviceLocked(std::string_view normPath) const;

    mutable std::mutex mutex_{};
    std::map<std::string, FileNode, std::less<>> files_{};
    std::set<std::string, std::less<>> dirs_{"/"};
    std::map<std::string, tfm::file::DeviceRootInfo, std::less<>> deviceRoots_{};
    std::map<std::string, std::uint64_t, std::less<>> freeSpaceBytes_{};
    std::map<std::string, tfm::file::FileError, std::less<>> dirErrors_{};
    std::map<std::string, ReadRangeFault, std::less<>> readRangeFaults_{};
    mutable std::map<std::string, std::uint32_t, std::less<>> activeListOps_{};
    mutable std::map<std::string, std::uint32_t, std::less<>> peakListOps_{};
    std::uint64_t nextFileId_{1U};
    std::uint32_t listDirDelayMs_{0U};
    std::int64_t clockMs_{1700000000000};
    tfm::file::FileError injectedError_{tfm::file::FileError::Ok};
    tfm::file::FileError nextSyncFileErr_{tfm::file::FileError::Ok};
    tfm::file::FileError nextSyncDirErr_{tfm::file::FileError::Ok};
    tfm::file::FileError nextPrivateModeErr_{tfm::file::FileError::Ok};
    std::size_t privateModeCount_{0U};
    bool hasRenameLimit_{false};
    std::size_t renameOkRemaining_{0U};
    tfm::file::FileError renameLimitErr_{tfm::file::FileError::IoError};
    std::size_t syncFileCount_{0U};
    std::size_t syncDirCount_{0U};
    std::vector<std::string> barrierLog_{};
    std::vector<std::string> trashedPaths_{};
};

} // namespace tfm::test
