/// @file DirectoryLock.h
/// @brief RAII exclusive `.tfm.lock` directory lockfile with stale-lock recovery.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "IFileSystem.h"
#include "SyncTypes.h"

namespace tfm::sync {

/// @struct LockMetadata
/// @brief Parsed contents of a `.tfm.lock` directory lockfile.
struct LockMetadata final {
    std::string nodeId{};
    std::int64_t acquiredMs{0};
    std::int64_t staleAfterMs{0};
};

/// @class DirectoryLock
/// @brief Move-only RAII guard managing an atomic `.tfm.lock` file in a sync root.
/// @details Uses IFileSystem::createFileExclusive() (Win32 CREATE_NEW / POSIX O_EXCL)
///          to prevent concurrent multi-host syncs on shared SMB/USB storage without
///          TOCTOU races. Automatically removes the lockfile on destruction.
class DirectoryLock final {
public:
    static constexpr std::string_view kLockFileName{".tfm.lock"};
    static constexpr std::size_t kMaxLockBytes{1024U};

    /// @brief Construct an empty (unlocked) DirectoryLock guard.
    DirectoryLock() noexcept = default;

    /// @brief Release the held `.tfm.lock` file if active.
    ~DirectoryLock() noexcept;

    DirectoryLock(const DirectoryLock&) = delete;
    DirectoryLock& operator=(const DirectoryLock&) = delete;

    /// @brief Transfer lock ownership from another guard.
    /// @param[in,out] other Source guard (left unlocked).
    DirectoryLock(DirectoryLock&& other) noexcept;

    /// @brief Transfer lock ownership via move assignment.
    /// @param[in,out] other Source guard (left unlocked).
    /// @return Reference to this guard.
    DirectoryLock& operator=(DirectoryLock&& other) noexcept;

    /// @brief Acquire an exclusive `.tfm.lock` file inside rootDir.
    /// @details If `.tfm.lock` already exists and its recorded age exceeds staleAfterMs,
    ///          the stale lock is removed and exclusive creation is retried once.
    /// @param[in,out] fs Filesystem hosting rootDir (must outlive outLock).
    /// @param[in] rootDir Directory path to lock.
    /// @param[in] nodeId Local node identifier written into the lockfile.
    /// @param[in] nowEpochMs Current UTC epoch timestamp in milliseconds.
    /// @param[in] staleAfterMs Age threshold in ms after which an orphaned lock is broken
    ///                         (<= 0 disables stale-lock breaking).
    /// @param[out] outLock Populated with the RAII lock guard on SyncError::Ok.
    /// @return SyncError::Ok on success, SyncError::Locked if held, or an error code.
    [[nodiscard]] static SyncError acquire(tfm::file::IFileSystem& fs,
                                           std::string_view rootDir,
                                           std::string_view nodeId,
                                           std::int64_t nowEpochMs,
                                           std::int64_t staleAfterMs,
                                           DirectoryLock& outLock);

    /// @brief Parse key=value metadata from a `.tfm.lock` payload.
    /// @param[in] text Raw UTF-8 lockfile text.
    /// @param[out] outMeta Populated on success.
    /// @return True if required fields (`nodeId`, `acquiredMs`) parsed cleanly.
    [[nodiscard]] static bool parseMetadata(std::string_view text, LockMetadata& outMeta);

    /// @brief Explicitly release the held lockfile early.
    void release() noexcept;

    /// @brief Check whether this guard currently holds an active lock.
    /// @return True if holding a lockfile.
    [[nodiscard]] bool isLocked() const noexcept { return fs_ != nullptr && !lockPath_.empty(); }

    /// @brief Return whether acquisition reclaimed a stale lockfile.
    /// @return True if a stale lock was broken during acquire().
    [[nodiscard]] bool wasReclaimed() const noexcept { return reclaimed_; }

    /// @brief Return the full path of the held `.tfm.lock` file (empty if unlocked).
    /// @return Non-owning view of the lockfile path.
    [[nodiscard]] std::string_view lockPath() const noexcept { return lockPath_; }

private:
    tfm::file::IFileSystem* fs_{nullptr};
    std::string lockPath_{};
    bool reclaimed_{false};
};

} // namespace tfm::sync
