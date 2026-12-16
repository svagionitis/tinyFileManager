/// @file ConsoleSink.cpp
/// @brief Implementation of ConsoleSink.
#include "ConsoleSink.h"

#include <cstddef>
#include <cstdint>

#include <iostream>
#include <mutex>
#include <ostream>
#include <string>
#include <string_view>

#include "FileTypes.h"

namespace tfm::log {

ConsoleSink::ConsoleSink(LogLevel minLevel, std::ostream* outStream) noexcept
    : minLevel_{minLevel},
      out_{(outStream != nullptr) ? outStream : &std::cerr} {}

LogLevel ConsoleSink::minLevel() const noexcept {
    return minLevel_;
}

void ConsoleSink::writeBatch(const LogRecord* records,
                             std::size_t count,
                             FlushUrgency urgency,
                             const IDeviceActivityQuery* activity) {
    (void)activity;
    if (records == nullptr || count == 0U || out_ == nullptr) {
        return;
    }

    std::string chunk{};
    chunk.reserve(count * 96U);
    for (std::size_t i{0U}; i < count; ++i) {
        const LogRecord& rec{records[i]};
        if (static_cast<std::uint8_t>(rec.level) < static_cast<std::uint8_t>(minLevel_)) {
            continue;
        }
        char tsBuf[32]{};
        const std::size_t tsLen{formatUtcIso8601(rec.timestampMs, tsBuf, sizeof(tsBuf))};
        chunk.append(tsBuf, tsLen);
        chunk.append(" [");
        chunk.append(logLevelName(rec.level));
        chunk.append("] [");
        chunk.append(logCategoryName(rec.category));
        chunk.append("] [");
        chunk.append(tfm::file::storageKindName(rec.storageKind));
        const std::string_view dev{rec.deviceTagView()};
        if (!dev.empty()) {
            chunk.push_back(':');
            chunk.append(dev);
        }
        chunk.append("] ");
        chunk.append(rec.messageView());
        chunk.push_back('\n');
    }

    if (chunk.empty()) {
        return;
    }

    std::lock_guard<std::mutex> lock{mutex_};
    out_->write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    if (urgency == FlushUrgency::Immediate) {
        out_->flush();
    }
}

void ConsoleSink::flush(const IDeviceActivityQuery* activity) {
    (void)activity;
    if (out_ == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock{mutex_};
    out_->flush();
}

} // namespace tfm::log
