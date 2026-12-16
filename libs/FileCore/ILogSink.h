/// @file ILogSink.h
/// @brief Abstract log sink and scan-activity query seams for LogEngine.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "LogTypes.h"

namespace tfm::log {

/// @class IDeviceActivityQuery
/// @brief Read-only seam allowing storage sinks to check whether a device is actively scanned.
class IDeviceActivityQuery {
public:
    /// @brief Virtual destructor.
    virtual ~IDeviceActivityQuery() = default;

    /// @brief Check whether any scan is currently active on the specified device root ID.
    /// @param[in] deviceId Canonical device root identifier (from DeviceRootInfo::deviceId).
    /// @return True if one or more scans are active on deviceId.
    [[nodiscard]] virtual bool isDeviceScanning(std::string_view deviceId) const noexcept = 0;
};

/// @class ILogSink
/// @brief Polymorphic destination receiving batched, redacted LogRecords from LogEngine.
class ILogSink {
public:
    /// @brief Virtual destructor.
    virtual ~ILogSink() = default;

    /// @brief Minimum severity accepted by this sink.
    /// @return Threshold LogLevel.
    [[nodiscard]] virtual LogLevel minLevel() const noexcept = 0;

    /// @brief Consume a contiguous batch of redacted log records on the flusher thread.
    /// @param[in] records Pointer to batch array (may be nullptr if count == 0).
    /// @param[in] count Number of records in records.
    /// @param[in] urgency Normal storage-paced write or Immediate flush bypass.
    /// @param[in] activity Optional device scan-activity query seam.
    virtual void writeBatch(const LogRecord* records,
                            std::size_t count,
                            FlushUrgency urgency,
                            const IDeviceActivityQuery* activity) = 0;

    /// @brief Force any internally buffered bytes to be flushed to the sink destination.
    /// @param[in] activity Optional device scan-activity query seam.
    virtual void flush(const IDeviceActivityQuery* activity) = 0;

    /// @brief Return cumulative I/O errors observed by this sink.
    /// @return Error count.
    [[nodiscard]] virtual std::uint64_t ioErrorCount() const noexcept {
        return 0U;
    }

    /// @brief Return cumulative file rotations performed by this sink.
    /// @return Rotation count.
    [[nodiscard]] virtual std::uint64_t rotationCount() const noexcept {
        return 0U;
    }

    /// @brief Return cumulative circular overwrites observed by this sink.
    /// @return Overwrite count.
    [[nodiscard]] virtual std::uint64_t overwrittenCount() const noexcept {
        return 0U;
    }
};

} // namespace tfm::log
