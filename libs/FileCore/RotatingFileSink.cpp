/// @file RotatingFileSink.cpp
/// @brief Implementation of storage-aware circular RotatingFileSink.
#include "RotatingFileSink.h"

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "IFileSystem.h"

namespace tfm::log {

namespace {

std::uint64_t clampFileBytes(std::uint64_t value) noexcept {
    if (value < RotatingFileConfig::kMinFileBytes) {
        return RotatingFileConfig::kMinFileBytes;
    }
    if (value > RotatingFileConfig::kMaxFileBytes) {
        return RotatingFileConfig::kMaxFileBytes;
    }
    return value;
}

std::uint32_t clampRotatedFiles(std::uint32_t value) noexcept {
    if (value < RotatingFileConfig::kMinRotatedFiles) {
        return RotatingFileConfig::kMinRotatedFiles;
    }
    if (value > RotatingFileConfig::kMaxRotatedFiles) {
        return RotatingFileConfig::kMaxRotatedFiles;
    }
    return value;
}

std::string joinLogPath(std::string_view dir, std::string_view name) {
    std::string out{dir};
    while (!out.empty() && (out.back() == '/' || out.back() == '\\')) {
        out.pop_back();
    }
    if (!out.empty()) {
        out.push_back('/');
    }
    out.append(name);
    return out;
}

void appendStringBytes(std::vector<std::uint8_t>& out, std::string_view text) {
    for (const char ch : text) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
}

void formatRecordLine(const LogRecord& rec, std::vector<std::uint8_t>& out) {
    char tsBuf[32]{};
    const std::size_t tsLen{formatUtcIso8601(rec.timestampMs, tsBuf, sizeof(tsBuf))};
    appendStringBytes(out, std::string_view{tsBuf, tsLen});
    appendStringBytes(out, " [");
    appendStringBytes(out, logLevelName(rec.level));
    appendStringBytes(out, "] [");
    appendStringBytes(out, logCategoryName(rec.category));
    appendStringBytes(out, "] [");
    appendStringBytes(out, tfm::file::storageKindName(rec.storageKind));
    const std::string_view dev{rec.deviceTagView()};
    if (!dev.empty()) {
        out.push_back(static_cast<std::uint8_t>(':'));
        appendStringBytes(out, dev);
    }
    appendStringBytes(out, "] ");
    appendStringBytes(out, rec.messageView());
    out.push_back(static_cast<std::uint8_t>('\n'));
}

} // namespace

RotatingFileSink::RotatingFileSink(tfm::file::IFileSystem& fs, const RotatingFileConfig& config)
    : fs_{fs},
      config_{config},
      lastFlushTime_{std::chrono::steady_clock::now()} {
    config_.maxFileBytes = clampFileBytes(config_.maxFileBytes);
    config_.maxRotatedFiles = clampRotatedFiles(config_.maxRotatedFiles);
    if (config_.baseName.empty()) {
        config_.baseName = "tfm.log";
    }
    activePath_ = joinLogPath(config_.directory, config_.baseName);

    tfm::file::DeviceRootInfo info{};
    if (!config_.directory.empty() &&
        fs_.resolveDeviceRoot(config_.directory, info) == tfm::file::FileError::Ok) {
        logDevice_ = info;
    }

    if (config_.useCustomPolicy) {
        policy_ = config_.customPolicy;
    } else {
        policy_ = StorageLogPolicy::forStorage(logDevice_.storageKind);
    }
}

LogLevel RotatingFileSink::minLevel() const noexcept {
    return config_.minLevel;
}

void RotatingFileSink::writeBatch(const LogRecord* records,
                                  std::size_t count,
                                  FlushUrgency urgency,
                                  const IDeviceActivityQuery* activity) {
    std::lock_guard<std::mutex> lock{mutex_};

    if (records != nullptr && count > 0U) {
        for (std::size_t i{0U}; i < count; ++i) {
            const LogRecord& rec{records[i]};
            if (static_cast<std::uint8_t>(rec.level) <
                static_cast<std::uint8_t>(config_.minLevel)) {
                continue;
            }
            formatRecordLine(rec, buffer_);
        }

        // Prevent unbounded RAM growth if the backing disk is offline or full.
        if (buffer_.size() > RotatingFileConfig::kMaxPendingBufferBytes) {
            const std::size_t excess{buffer_.size() - RotatingFileConfig::kMaxPendingBufferBytes};
            buffer_.erase(buffer_.begin(),
                          buffer_.begin() + static_cast<std::ptrdiff_t>(excess));
            ioErrors_.fetch_add(1U, std::memory_order_relaxed);
        }
    }

    if (buffer_.empty()) {
        return;
    }

    const auto now{std::chrono::steady_clock::now()};
    const auto elapsed{
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFlushTime_).count()};
    const std::uint32_t elapsedMs{
        (elapsed > 0) ? static_cast<std::uint32_t>(elapsed) : 0U};

    const bool sameDeviceActive{
        (activity != nullptr) && activity->isDeviceScanning(logDevice_.deviceId)};

    if (policy_.shouldFlush(buffer_.size(), elapsedMs, sameDeviceActive, urgency)) {
        flushBufferLocked();
    }
}

void RotatingFileSink::flush(const IDeviceActivityQuery* activity) {
    (void)activity;
    std::lock_guard<std::mutex> lock{mutex_};
    if (!buffer_.empty()) {
        flushBufferLocked();
    }
}

std::uint64_t RotatingFileSink::ioErrorCount() const noexcept {
    return ioErrors_.load(std::memory_order_relaxed);
}

std::uint64_t RotatingFileSink::rotationCount() const noexcept {
    return rotations_.load(std::memory_order_relaxed);
}

tfm::file::DeviceRootInfo RotatingFileSink::resolvedDevice() const {
    std::lock_guard<std::mutex> lock{mutex_};
    return logDevice_;
}

StorageLogPolicy RotatingFileSink::activePolicy() const noexcept {
    return policy_;
}

std::size_t RotatingFileSink::bufferedBytes() const noexcept {
    std::lock_guard<std::mutex> lock{mutex_};
    return buffer_.size();
}

std::string RotatingFileSink::activeFilePath() const {
    return activePath_;
}

std::string RotatingFileSink::rotatedPath(std::uint32_t index) const {
    return activePath_ + "." + std::to_string(index);
}

bool RotatingFileSink::rotateFilesLocked() {
    const std::string oldest{rotatedPath(config_.maxRotatedFiles)};
    if (fs_.exists(oldest)) {
        const tfm::file::FileError rmErr{fs_.removeFile(oldest)};
        if (rmErr != tfm::file::FileError::Ok && rmErr != tfm::file::FileError::NotFound) {
            ioErrors_.fetch_add(1U, std::memory_order_relaxed);
            return false;
        }
    }

    for (std::uint32_t idx{config_.maxRotatedFiles}; idx > 1U; --idx) {
        const std::string src{rotatedPath(idx - 1U)};
        const std::string dst{rotatedPath(idx)};
        if (fs_.exists(src)) {
            const tfm::file::FileError mvErr{fs_.renameFile(src, dst)};
            if (mvErr != tfm::file::FileError::Ok) {
                ioErrors_.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }
        }
    }

    if (fs_.exists(activePath_)) {
        const tfm::file::FileError mvErr{fs_.renameFile(activePath_, rotatedPath(1U))};
        if (mvErr != tfm::file::FileError::Ok) {
            ioErrors_.fetch_add(1U, std::memory_order_relaxed);
            return false;
        }
    }

    currentFileBytes_ = 0U;
    fileSizeKnown_ = true;
    rotations_.fetch_add(1U, std::memory_order_relaxed);
    return true;
}

void RotatingFileSink::flushBufferLocked() {
    if (config_.directory.empty() || buffer_.empty()) {
        return;
    }

    if (!dirEnsured_) {
        const tfm::file::FileError dirErr{fs_.createDirs(config_.directory)};
        if (dirErr != tfm::file::FileError::Ok) {
            ioErrors_.fetch_add(1U, std::memory_order_relaxed);
            return;
        }
        dirEnsured_ = true;
    }

    if (!fileSizeKnown_) {
        tfm::file::FileStat st{};
        if (fs_.stat(activePath_, st) == tfm::file::FileError::Ok && !st.isDirectory) {
            currentFileBytes_ = st.sizeBytes;
        } else {
            currentFileBytes_ = 0U;
        }
        fileSizeKnown_ = true;
    }

    std::uint64_t freeBytes{0U};
    const tfm::file::FileError spaceErr{fs_.queryFreeSpace(config_.directory, freeBytes)};
    const std::uint64_t pendingBytes{static_cast<std::uint64_t>(buffer_.size())};
    if (spaceErr != tfm::file::FileError::Ok ||
        freeBytes < pendingBytes ||
        (freeBytes - pendingBytes) < config_.minFreeSpaceBytes) {
        ioErrors_.fetch_add(1U, std::memory_order_relaxed);
        return;
    }

    if (currentFileBytes_ > 0U &&
        (currentFileBytes_ + pendingBytes) > config_.maxFileBytes) {
        if (!rotateFilesLocked()) {
            return;
        }
    }

    const tfm::file::FileError writeErr{fs_.appendBytes(activePath_, buffer_)};
    if (writeErr != tfm::file::FileError::Ok) {
        ioErrors_.fetch_add(1U, std::memory_order_relaxed);
        return;
    }

    currentFileBytes_ += pendingBytes;
    buffer_.clear();
    lastFlushTime_ = std::chrono::steady_clock::now();
}

} // namespace tfm::log
