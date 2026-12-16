/// @file RotatingFileSink.h
/// @brief Storage-aware batched and circular rotating file log sink via IFileSystem.
#pragma once

#include <cstddef>
#include <cstdint>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <vector>

#include "FileTypes.h"
#include "ILogSink.h"
#include "LogTypes.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::log {

/// @struct RotatingFileConfig
/// @brief Configuration for RotatingFileSink bounds, free-space reserve, and pacing.
struct RotatingFileConfig final {
    static constexpr std::uint64_t kMinFileBytes{4U * 1024U};
    static constexpr std::uint64_t kMaxFileBytes{100U * 1024U * 1024U};
    static constexpr std::uint32_t kMinRotatedFiles{1U};
    static constexpr std::uint32_t kMaxRotatedFiles{20U};
    static constexpr std::size_t kMaxPendingBufferBytes{4U * 1024U * 1024U};

    std::string directory{};                              ///< Destination log directory.
    std::string baseName{"tfm.log"};                      ///< Active log filename.
    std::uint64_t maxFileBytes{5U * 1024U * 1024U};       ///< Rollover threshold per file.
    std::uint32_t maxRotatedFiles{5U};                    ///< Circular archive count (.1..N).
    std::uint64_t minFreeSpaceBytes{50U * 1024U * 1024U}; ///< Free-space safety reserve.
    LogLevel minLevel{LogLevel::Info};                    ///< Minimum severity written to disk.
    bool useCustomPolicy{false};                          ///< Override auto StorageLogPolicy.
    StorageLogPolicy customPolicy{};                      ///< Applied when useCustomPolicy is true.
};

/// @class RotatingFileSink
/// @brief Circular rotating file sink that adapts write batching to HDD/SSD/Network storage.
/// @details Resolves the log directory's physical DeviceRootInfo on construction and defers
///          non-critical disk flushes when a scan is active on the same device (preventing
///          rotational HDD seek thrashing).
class RotatingFileSink final : public ILogSink {
public:
    /// @brief Construct a RotatingFileSink backed by fs.
    /// @param[in,out] fs Cross-platform filesystem seam (must outlive this sink).
    /// @param[in] config Rotation, free-space, and storage pacing settings.
    RotatingFileSink(tfm::file::IFileSystem& fs, const RotatingFileConfig& config);

    /// @copydoc ILogSink::minLevel
    [[nodiscard]] LogLevel minLevel() const noexcept override;

    /// @copydoc ILogSink::writeBatch
    void writeBatch(const LogRecord* records,
                    std::size_t count,
                    FlushUrgency urgency,
                    const IDeviceActivityQuery* activity) override;

    /// @copydoc ILogSink::flush
    void flush(const IDeviceActivityQuery* activity) override;

    /// @copydoc ILogSink::ioErrorCount
    [[nodiscard]] std::uint64_t ioErrorCount() const noexcept override;

    /// @copydoc ILogSink::rotationCount
    [[nodiscard]] std::uint64_t rotationCount() const noexcept override;

    /// @brief Return the resolved physical device info for the log directory.
    /// @return Resolved DeviceRootInfo.
    [[nodiscard]] tfm::file::DeviceRootInfo resolvedDevice() const;

    /// @brief Return the effective StorageLogPolicy active for this sink.
    /// @return Active StorageLogPolicy.
    [[nodiscard]] StorageLogPolicy activePolicy() const noexcept;

    /// @brief Return the number of formatted bytes currently buffered in RAM awaiting flush.
    /// @return Pending buffer size in bytes.
    [[nodiscard]] std::size_t bufferedBytes() const noexcept;

    /// @brief Return the normalized active log file path.
    /// @return Full path to the active log file.
    [[nodiscard]] std::string activeFilePath() const;

private:
    void flushBufferLocked();
    bool rotateFilesLocked();
    [[nodiscard]] std::string rotatedPath(std::uint32_t index) const;

    tfm::file::IFileSystem& fs_;
    RotatingFileConfig config_{};
    std::string activePath_{};
    tfm::file::DeviceRootInfo logDevice_{};
    StorageLogPolicy policy_{};
    mutable std::mutex mutex_{};
    std::vector<std::uint8_t> buffer_{};
    std::uint64_t currentFileBytes_{0U};
    std::chrono::steady_clock::time_point lastFlushTime_{};
    bool dirEnsured_{false};
    bool fileSizeKnown_{false};
    std::atomic<std::uint64_t> ioErrors_{0U};
    std::atomic<std::uint64_t> rotations_{0U};
};

} // namespace tfm::log
