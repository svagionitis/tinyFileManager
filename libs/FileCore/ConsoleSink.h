/// @file ConsoleSink.h
/// @brief Thread-safe stream sink formatting log records to stderr or an injected std::ostream.
#pragma once

#include <cstddef>

#include <mutex>
#include <ostream>

#include "ILogSink.h"
#include "LogTypes.h"

namespace tfm::log {

/// @class ConsoleSink
/// @brief Writes human-readable formatted log lines to a target output stream (default std::cerr).
class ConsoleSink final : public ILogSink {
public:
    /// @brief Construct a ConsoleSink targeting outStream (defaults to std::cerr when nullptr).
    /// @param[in] minLevel Minimum severity emitted.
    /// @param[in] outStream Optional non-owning stream pointer (nullptr uses std::cerr).
    explicit ConsoleSink(LogLevel minLevel = LogLevel::Info,
                         std::ostream* outStream = nullptr) noexcept;

    /// @copydoc ILogSink::minLevel
    [[nodiscard]] LogLevel minLevel() const noexcept override;

    /// @copydoc ILogSink::writeBatch
    void writeBatch(const LogRecord* records,
                    std::size_t count,
                    FlushUrgency urgency,
                    const IDeviceActivityQuery* activity) override;

    /// @copydoc ILogSink::flush
    void flush(const IDeviceActivityQuery* activity) override;

private:
    LogLevel minLevel_{LogLevel::Info};
    std::ostream* out_{nullptr};
    mutable std::mutex mutex_{};
};

} // namespace tfm::log
