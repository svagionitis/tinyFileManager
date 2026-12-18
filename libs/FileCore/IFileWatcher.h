/// @file IFileWatcher.h
/// @brief Cross-platform abstract OS folder watcher seam (Win32 ReadDirectoryChangesW / Linux inotify).
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

namespace tfm::file {

/// @enum WatchEventKind
/// @brief Categorized filesystem change notification emitted by IFileWatcher.
enum class WatchEventKind : std::uint8_t {
    Created = 0U, ///< File or directory created / moved into watched tree.
    Modified,     ///< File contents or size modified.
    Removed,      ///< File or directory deleted / moved out of watched tree.
    Renamed,      ///< File or directory renamed within watched tree.
    Overflow      ///< OS kernel event queue overflowed; caller must perform full rescan.
};

/// @enum WatchError
/// @brief Deterministic status codes returned by IFileWatcher operations.
enum class WatchError : std::uint8_t {
    Ok = 0U,         ///< Operation succeeded.
    InvalidPath,     ///< Path is empty, contains NUL, or is not an existing directory.
    AlreadyWatching, ///< Root directory is already registered.
    NotWatching,     ///< Specified watchId is not active.
    LimitReached,    ///< Maximum configured watch count reached.
    OsError          ///< Underlying OS API (ReadDirectoryChangesW / inotify) failed.
};

/// @struct WatchEvent
/// @brief Single raw OS directory change notification.
struct WatchEvent final {
    std::uint64_t watchId{0U};                       ///< Originating watch handle ID.
    std::string rootPath{};                          ///< Normalized watched root path.
    std::string relativePath{};                      ///< POSIX-normalized relative path (empty on Overflow).
    WatchEventKind kind{WatchEventKind::Modified};   ///< Event classification.
    std::int64_t timestampMs{0};                     ///< Monotonic timestamp in milliseconds.
};

/// @struct WatchConfig
/// @brief Bounded configuration for OS folder watchers.
struct WatchConfig final {
    bool recursive{true};              ///< Watch subdirectories recursively.
    std::uint32_t maxWatches{64U};     ///< Maximum active root/directory watches.
    std::uint32_t maxPendingEvents{4096U}; ///< Max events returned per pollEvents() call.
};

/// @class IFileWatcher
/// @brief Pure virtual filesystem notification seam (mocked offline in tests).
class IFileWatcher {
public:
    /// @brief Virtual destructor for polymorphic ownership.
    virtual ~IFileWatcher() = default;

    /// @brief Begin watching rootPath for filesystem changes.
    /// @param[in] rootPath Existing directory path to watch.
    /// @param[out] outWatchId Assigned non-zero watch identifier on WatchError::Ok.
    /// @return WatchError::Ok or deterministic failure code.
    [[nodiscard]] virtual WatchError addWatch(std::string_view rootPath,
                                              std::uint64_t& outWatchId) = 0;

    /// @brief Stop watching the directory identified by watchId.
    /// @param[in] watchId Active watch identifier returned by addWatch().
    /// @return WatchError::Ok or WatchError::NotWatching.
    [[nodiscard]] virtual WatchError removeWatch(std::uint64_t watchId) = 0;

    /// @brief Remove all active watches and release OS handles.
    virtual void clearWatches() = 0;

    /// @brief Block up to timeoutMs waiting for OS events or wakeUp().
    /// @param[in] timeoutMs Maximum wait duration in milliseconds (0 = non-blocking).
    /// @param[out] outEvents Appended with any captured WatchEvent records.
    /// @return True if one or more events were collected; false on timeout or wakeUp().
    [[nodiscard]] virtual bool pollEvents(std::uint32_t timeoutMs,
                                          std::vector<WatchEvent>& outEvents) = 0;

    /// @brief Unblock any active pollEvents() call immediately for clean shutdown.
    virtual void wakeUp() noexcept = 0;
};

} // namespace tfm::file
