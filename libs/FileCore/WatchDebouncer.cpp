/// @file WatchDebouncer.cpp
/// @brief Implementation of deterministic burst-coalescing WatchDebouncer.
#include "WatchDebouncer.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IFileWatcher.h"

namespace tfm::file {

namespace {

DebounceConfig clampConfig(DebounceConfig cfg) {
    if (cfg.idleWindowMs < 50) {
        cfg.idleWindowMs = 50;
    }
    if (cfg.maxWaitMs < cfg.idleWindowMs) {
        cfg.maxWaitMs = cfg.idleWindowMs;
    }
    if (cfg.maxPathsPerBatch == 0U) {
        cfg.maxPathsPerBatch = 1U;
    }
    if (cfg.maxQueuedRoots == 0U) {
        cfg.maxQueuedRoots = 1U;
    }
    return cfg;
}

} // namespace

WatchDebouncer::WatchDebouncer(DebounceConfig config)
    : config_{clampConfig(std::move(config))} {}

void WatchDebouncer::configure(DebounceConfig config) {
    config_ = clampConfig(std::move(config));
}

bool WatchDebouncer::isIgnoredPath(std::string_view relPath) const noexcept {
    if (relPath.empty()) {
        return false;
    }
    if (relPath.find('\0') != std::string_view::npos ||
        relPath.find("..") != std::string_view::npos) {
        return true;
    }
    for (const std::string& suf : config_.ignoreSuffixes) {
        if (endsWithIgnoreCase(relPath, suf)) {
            return true;
        }
    }
    return false;
}

void WatchDebouncer::ingest(const WatchEvent& ev, std::int64_t nowMs) {
    if (ev.watchId == 0U) {
        return;
    }
    if (ev.kind != WatchEventKind::Overflow && isIgnoredPath(ev.relativePath)) {
        return;
    }

    auto it{pending_.find(ev.watchId)};
    if (it == pending_.end()) {
        if (pending_.size() >= config_.maxQueuedRoots) {
            return;
        }
        PendingRoot pr{};
        pr.watchId = ev.watchId;
        pr.rootPath = ev.rootPath;
        pr.firstEventMs = nowMs;
        pr.lastEventMs = nowMs;
        it = pending_.emplace(ev.watchId, std::move(pr)).first;
    }

    PendingRoot& entry{it->second};
    if (entry.rootPath.empty() && !ev.rootPath.empty()) {
        entry.rootPath = ev.rootPath;
    }
    entry.lastEventMs = nowMs;

    if (ev.kind == WatchEventKind::Overflow) {
        entry.overflowed = true;
        return;
    }
    if (!ev.relativePath.empty()) {
        if (entry.paths.size() < config_.maxPathsPerBatch) {
            entry.paths.insert(ev.relativePath);
        } else {
            entry.overflowed = true;
        }
    }
}

std::vector<DebouncedBatch> WatchDebouncer::flushReady(std::int64_t nowMs) {
    std::vector<DebouncedBatch> ready{};
    for (auto it{pending_.begin()}; it != pending_.end();) {
        const PendingRoot& entry{it->second};
        const std::int64_t idleElapsed{(nowMs >= entry.lastEventMs) ? (nowMs - entry.lastEventMs) : 0};
        const std::int64_t totalElapsed{(nowMs >= entry.firstEventMs) ? (nowMs - entry.firstEventMs) : 0};
        if ((idleElapsed >= config_.idleWindowMs) || (totalElapsed >= config_.maxWaitMs)) {
            DebouncedBatch batch{};
            batch.watchId = entry.watchId;
            batch.rootPath = entry.rootPath;
            batch.overflowed = entry.overflowed;
            batch.changedRelPaths.reserve(entry.paths.size());
            for (const std::string& p : entry.paths) {
                batch.changedRelPaths.push_back(p);
            }
            ready.push_back(std::move(batch));
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
    return ready;
}

std::uint32_t WatchDebouncer::nextTimeoutMs(std::int64_t nowMs,
                                            std::uint32_t maxPollMs) const noexcept {
    if (pending_.empty()) {
        return maxPollMs;
    }
    std::int64_t minRem{static_cast<std::int64_t>(maxPollMs)};
    for (const auto& kv : pending_) {
        const PendingRoot& entry{kv.second};
        const std::int64_t idleAt{entry.lastEventMs + config_.idleWindowMs};
        const std::int64_t maxAt{entry.firstEventMs + config_.maxWaitMs};
        const std::int64_t dueAt{(idleAt < maxAt) ? idleAt : maxAt};
        const std::int64_t rem{(dueAt > nowMs) ? (dueAt - nowMs) : 0};
        if (rem < minRem) {
            minRem = rem;
        }
    }
    if (minRem <= 0) {
        return 0U;
    }
    return static_cast<std::uint32_t>(minRem);
}

void WatchDebouncer::dropWatch(std::uint64_t watchId) {
    pending_.erase(watchId);
}

void WatchDebouncer::clear() {
    pending_.clear();
}

} // namespace tfm::file
