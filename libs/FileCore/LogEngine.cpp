/// @file LogEngine.cpp
/// @brief Implementation of asynchronous LogEngine and ScanActivityGuard.
#include "LogEngine.h"

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "LogRedactor.h"

namespace tfm::log {

namespace {

std::int64_t nowEpochMs() noexcept {
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

std::uint32_t currentThreadTag() noexcept {
    thread_local const std::uint32_t cached{static_cast<std::uint32_t>(
        std::hash<std::thread::id>{}(std::this_thread::get_id()))};
    return cached;
}

std::uint32_t clampPollMs(std::uint32_t ms) noexcept {
    if (ms < 5U) {
        return 5U;
    }
    if (ms > 1000U) {
        return 1000U;
    }
    return ms;
}

} // namespace

LogEngine::LogEngine(const LogEngineConfig& config)
    : config_{config},
      ring_{config.ringCapacity},
      minLevel_{static_cast<std::uint8_t>(config.minLevel)} {
    config_.pollIntervalMs = clampPollMs(config_.pollIntervalMs);
    flusher_ = std::thread{&LogEngine::flusherLoop, this};
}

LogEngine::~LogEngine() {
    shutdown();
}

void LogEngine::addSink(std::shared_ptr<ILogSink> sink) {
    if (!sink) {
        return;
    }
    std::lock_guard<std::mutex> lock{sinkMutex_};
    sinks_.push_back(std::move(sink));
}

void LogEngine::clearSinks() {
    std::lock_guard<std::mutex> lock{sinkMutex_};
    sinks_.clear();
}

void LogEngine::setMinLevel(LogLevel level) noexcept {
    minLevel_.store(static_cast<std::uint8_t>(level), std::memory_order_relaxed);
}

LogLevel LogEngine::minLevel() const noexcept {
    return static_cast<LogLevel>(minLevel_.load(std::memory_order_relaxed));
}

bool LogEngine::log(LogLevel level,
                    LogCategory category,
                    std::string_view message,
                    tfm::file::StorageKind storageKind,
                    std::string_view deviceTag) noexcept {
    if (stopping_.load(std::memory_order_acquire)) {
        return false;
    }
    const std::uint8_t threshold{minLevel_.load(std::memory_order_relaxed)};
    if (threshold >= static_cast<std::uint8_t>(LogLevel::Off) ||
        static_cast<std::uint8_t>(level) < threshold) {
        return false;
    }

    LogRecord rec{};
    rec.timestampMs = nowEpochMs();
    rec.sequenceId = nextSeq_.fetch_add(1U, std::memory_order_relaxed);
    rec.threadId = currentThreadTag();
    rec.level = level;
    rec.category = category;
    rec.storageKind = storageKind;
    rec.setDeviceTag(deviceTag);
    rec.setMessage(message);

    if (!ring_.tryPush(rec, config_.overflowPolicy)) {
        dropped_.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }

    accepted_.fetch_add(1U, std::memory_order_relaxed);

    // Wake flusher promptly on high-severity events or high ring occupancy without
    // incurring lock contention on every Info/Debug line.
    const std::size_t highWater{ring_.capacity() / 4U};
    if (static_cast<std::uint8_t>(level) >= static_cast<std::uint8_t>(LogLevel::Error) ||
        ring_.approxSize() >= highWater) {
        wakeCv_.notify_one();
    }
    return true;
}

bool LogEngine::logDevice(LogLevel level,
                          LogCategory category,
                          const tfm::file::DeviceRootInfo& device,
                          std::string_view message) noexcept {
    return log(level, category, message, device.storageKind, device.deviceId);
}

void LogEngine::flush() {
    std::unique_lock<std::mutex> lock{wakeMutex_};
    if (shutdownRequested_) {
        return;
    }
    const std::uint64_t targetGen{++flushRequestGen_};
    wakeCv_.notify_one();
    flushDoneCv_.wait(lock, [this, targetGen]() {
        return (flushCompletedGen_ >= targetGen) || shutdownRequested_;
    });
}

void LogEngine::shutdown() {
    stopping_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock{wakeMutex_};
        if (shutdownRequested_) {
            return;
        }
        shutdownRequested_ = true;
    }
    wakeCv_.notify_all();
    flushDoneCv_.notify_all();
    if (flusher_.joinable()) {
        flusher_.join();
    }
}

LogStats LogEngine::stats() const {
    LogStats out{};
    out.accepted = accepted_.load(std::memory_order_relaxed);
    out.dropped = dropped_.load(std::memory_order_relaxed);
    out.flushed = flushed_.load(std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock{sinkMutex_};
    for (const std::shared_ptr<ILogSink>& sink : sinks_) {
        if (!sink) {
            continue;
        }
        out.ioErrors += sink->ioErrorCount();
        out.rotations += sink->rotationCount();
        out.overwritten += sink->overwrittenCount();
    }
    return out;
}

void LogEngine::beginDeviceScan(std::string_view deviceId) {
    if (deviceId.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock{scanMutex_};
    auto it{activeScans_.find(deviceId)};
    if (it == activeScans_.end()) {
        activeScans_.emplace(std::string{deviceId}, 1U);
    } else {
        ++(it->second);
    }
}

void LogEngine::endDeviceScan(std::string_view deviceId) {
    if (deviceId.empty()) {
        return;
    }
    bool becameIdle{false};
    {
        std::lock_guard<std::mutex> lock{scanMutex_};
        auto it{activeScans_.find(deviceId)};
        if (it != activeScans_.end()) {
            if (it->second <= 1U) {
                activeScans_.erase(it);
                becameIdle = true;
            } else {
                --(it->second);
            }
        }
    }
    if (becameIdle) {
        wakeCv_.notify_one();
    }
}

bool LogEngine::isDeviceScanning(std::string_view deviceId) const noexcept {
    if (deviceId.empty()) {
        return false;
    }
    try {
        std::lock_guard<std::mutex> lock{scanMutex_};
        const auto it{activeScans_.find(deviceId)};
        return (it != activeScans_.end()) && (it->second > 0U);
    } catch (...) {
        return false;
    }
}

void LogEngine::drainBatch(std::vector<LogRecord>& batch, bool forceImmediate) {
    batch.clear();
    bool hasCritical{false};
    LogRecord rec{};
    constexpr std::size_t kMaxBatch{512U};

    while (batch.size() < kMaxBatch && ring_.tryPop(rec)) {
        if (config_.redactSecrets) {
            (void)LogRedactor::redactInPlace(rec);
        }
        if (static_cast<std::uint8_t>(rec.level) >= static_cast<std::uint8_t>(LogLevel::Error)) {
            hasCritical = true;
        }
        batch.push_back(rec);
    }

    std::vector<std::shared_ptr<ILogSink>> activeSinks{};
    {
        std::lock_guard<std::mutex> lock{sinkMutex_};
        activeSinks = sinks_;
    }

    const FlushUrgency urgency{
        (forceImmediate || hasCritical) ? FlushUrgency::Immediate : FlushUrgency::Normal};

    if (!batch.empty()) {
        for (const std::shared_ptr<ILogSink>& sink : activeSinks) {
            if (sink) {
                sink->writeBatch(batch.data(), batch.size(), urgency, this);
            }
        }
        flushed_.fetch_add(static_cast<std::uint64_t>(batch.size()), std::memory_order_relaxed);
    }

    if (forceImmediate) {
        for (const std::shared_ptr<ILogSink>& sink : activeSinks) {
            if (sink) {
                sink->flush(this);
            }
        }
    }
}

void LogEngine::flusherLoop() {
    std::vector<LogRecord> batch{};
    batch.reserve(512U);
    const std::chrono::milliseconds pollWait{config_.pollIntervalMs};

    for (;;) {
        std::uint64_t pendingFlushGen{0U};
        bool shuttingDown{false};
        {
            std::unique_lock<std::mutex> lock{wakeMutex_};
            wakeCv_.wait_for(lock, pollWait, [this]() {
                return shutdownRequested_ ||
                       (flushRequestGen_ > flushCompletedGen_) ||
                       (ring_.approxSize() > 0U);
            });
            pendingFlushGen = flushRequestGen_;
            shuttingDown = shutdownRequested_;
        }

        const bool explicitFlush{pendingFlushGen > flushCompletedGen_};

        // Drain all queued records in bounded chunks.
        do {
            drainBatch(batch, explicitFlush || shuttingDown);
        } while (ring_.approxSize() > 0U);

        // Allow sinks to perform time-based flushes even when no new records arrived.
        if (!explicitFlush && !shuttingDown) {
            std::vector<std::shared_ptr<ILogSink>> activeSinks{};
            {
                std::lock_guard<std::mutex> lock{sinkMutex_};
                activeSinks = sinks_;
            }
            for (const std::shared_ptr<ILogSink>& sink : activeSinks) {
                if (sink) {
                    sink->writeBatch(nullptr, 0U, FlushUrgency::Normal, this);
                }
            }
        }

        if (explicitFlush) {
            std::lock_guard<std::mutex> lock{wakeMutex_};
            flushCompletedGen_ = pendingFlushGen;
            flushDoneCv_.notify_all();
        }

        if (shuttingDown) {
            // Final flush pass after stopping_ is set and ring is empty.
            drainBatch(batch, true);
            break;
        }
    }
}

ScanActivityGuard::ScanActivityGuard(LogEngine* engine, std::string_view deviceId)
    : engine_{engine},
      deviceId_{deviceId} {
    if (engine_ != nullptr && !deviceId_.empty()) {
        engine_->beginDeviceScan(deviceId_);
    }
}

ScanActivityGuard::~ScanActivityGuard() {
    if (engine_ != nullptr && !deviceId_.empty()) {
        engine_->endDeviceScan(deviceId_);
    }
}

ScanActivityGuard::ScanActivityGuard(ScanActivityGuard&& other) noexcept
    : engine_{other.engine_},
      deviceId_{std::move(other.deviceId_)} {
    other.engine_ = nullptr;
}

ScanActivityGuard& ScanActivityGuard::operator=(ScanActivityGuard&& other) noexcept {
    if (this != &other) {
        if (engine_ != nullptr && !deviceId_.empty()) {
            engine_->endDeviceScan(deviceId_);
        }
        engine_ = other.engine_;
        deviceId_ = std::move(other.deviceId_);
        other.engine_ = nullptr;
    }
    return *this;
}

} // namespace tfm::log
