/// @file OsFileWatcher.h
/// @brief Cross-platform native OS folder watcher (Win32 ReadDirectoryChangesW / Linux inotify).
#pragma once

#include <cstdint>

#include <memory>
#include <string_view>
#include <vector>

#include "IFileWatcher.h"

namespace tfm::file {

/// @class OsFileWatcher
/// @brief Production IFileWatcher using Win32 ReadDirectoryChangesW or Linux inotify.
class OsFileWatcher final : public IFileWatcher {
public:
    /// @brief Construct an OsFileWatcher with bounded watch and event limits.
    explicit OsFileWatcher(WatchConfig config = {});

    /// @brief Release all OS watch handles and wakeup primitives cleanly.
    ~OsFileWatcher() override;

    OsFileWatcher(const OsFileWatcher&) = delete;
    OsFileWatcher& operator=(const OsFileWatcher&) = delete;
    OsFileWatcher(OsFileWatcher&&) = delete;
    OsFileWatcher& operator=(OsFileWatcher&&) = delete;

    /// @copydoc IFileWatcher::addWatch
    [[nodiscard]] WatchError addWatch(std::string_view rootPath,
                                      std::uint64_t& outWatchId) override;

    /// @copydoc IFileWatcher::removeWatch
    [[nodiscard]] WatchError removeWatch(std::uint64_t watchId) override;

    /// @copydoc IFileWatcher::clearWatches
    void clearWatches() override;

    /// @copydoc IFileWatcher::pollEvents
    [[nodiscard]] bool pollEvents(std::uint32_t timeoutMs,
                                  std::vector<WatchEvent>& outEvents) override;

    /// @copydoc IFileWatcher::wakeUp
    void wakeUp() noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace tfm::file
