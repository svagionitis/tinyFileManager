/// @file WatchDebouncer.h
/// @brief Deterministic, clock-injectable burst coalescer and ignore filter for OS folder events.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "IFileWatcher.h"

namespace tfm::file {

/// @struct DebounceConfig
/// @brief Timing and filtering rules for WatchDebouncer.
struct DebounceConfig final {
    std::int64_t idleWindowMs{3000};         ///< Quiet window before flushing a root batch.
    std::int64_t maxWaitMs{30000};           ///< Hard ceiling so continuous writes still flush.
    std::size_t maxPathsPerBatch{1024U};     ///< Cap on stored relative paths before marking overflowed.
    std::size_t maxQueuedRoots{64U};         ///< Cap on concurrently pending roots.
    std::vector<std::string> ignoreSuffixes{
        ".tfm.lock", ".tfm-part", ".tfm-part.meta", ".part", ".tmp", ".crdownload"};
};

/// @struct DebouncedBatch
/// @brief Coalesced set of changed paths for one watched root ready for incremental rescan.
struct DebouncedBatch final {
    std::uint64_t watchId{0U};
    std::string rootPath{};
    std::vector<std::string> changedRelPaths{};
    bool overflowed{false}; ///< True if OS queue overflowed or path cap was exceeded.
};

/// @class WatchDebouncer
/// @brief Pure C++17 state machine coalescing raw WatchEvent bursts into DebouncedBatch items.
class WatchDebouncer final {
public:
    /// @brief Construct a WatchDebouncer with validated bounds.
    explicit WatchDebouncer(DebounceConfig config = {});

    /// @brief Update debounce configuration (preserves pending state).
    void configure(DebounceConfig config);

    /// @brief Check whether a relative path should be ignored (zero-heap, locale-independent).
    /// @param[in] relPath POSIX-normalized relative path from a WatchEvent.
    /// @return True if path matches an ignored transient/lock suffix or contains traversal.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] bool isIgnoredPath(std::string_view relPath) const noexcept;

    /// @brief Ingest a single WatchEvent at monotonic time nowMs.
    /// @param[in] ev Incoming watch event.
    /// @param[in] nowMs Current monotonic timestamp in milliseconds.
    void ingest(const WatchEvent& ev, std::int64_t nowMs);

    /// @brief Extract and clear all root batches whose idle window or max-wait ceiling elapsed.
    /// @param[in] nowMs Current monotonic timestamp in milliseconds.
    /// @return Vector of ready DebouncedBatch entries.
    [[nodiscard]] std::vector<DebouncedBatch> flushReady(std::int64_t nowMs);

    /// @brief Compute optimal poll timeout until the next pending root becomes ready (zero-heap).
    /// @param[in] nowMs Current monotonic timestamp in milliseconds.
    /// @param[in] maxPollMs Upper bound on returned wait duration.
    /// @return Milliseconds to wait in [0, maxPollMs].
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] std::uint32_t nextTimeoutMs(std::int64_t nowMs,
                                              std::uint32_t maxPollMs = 500U) const noexcept;

    /// @brief Drop any pending events associated with watchId.
    void dropWatch(std::uint64_t watchId);

    /// @brief Clear all pending roots.
    void clear();

    /// @brief Return number of roots currently buffered awaiting debounce flush.
    [[nodiscard]] std::size_t pendingRootCount() const noexcept { return pending_.size(); }

private:
    struct PendingRoot final {
        std::uint64_t watchId{0U};
        std::string rootPath{};
        std::set<std::string> paths{};
        std::int64_t firstEventMs{0};
        std::int64_t lastEventMs{0};
        bool overflowed{false};
    };

    DebounceConfig config_{};
    std::map<std::uint64_t, PendingRoot> pending_{};
};

} // namespace tfm::file
