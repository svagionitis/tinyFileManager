/// @file LogTypes.cpp
/// @brief Implementation of core logging value types, policies, filters, and ASCII helpers.
#include "LogTypes.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <string_view>

#include "AsciiUtils.h"

namespace tfm::log {

namespace {

void copyBoundedAscii(std::string_view src,
                      char* dst,
                      std::size_t dstSize,
                      std::uint8_t& truncatedFlag) noexcept {
    if (dst == nullptr || dstSize == 0U) {
        return;
    }

    const std::size_t maxCopy{dstSize - 1U};
    std::size_t copyLen{src.size()};
    if (copyLen > maxCopy) {
        copyLen = maxCopy;
        truncatedFlag = 1U;
    }

    std::size_t outIdx{0U};
    for (std::size_t i{0U}; i < copyLen; ++i) {
        const char ch{src[i]};
        if (ch == '\0') {
            truncatedFlag = 1U;
            break;
        }
        dst[outIdx] = ch;
        ++outIdx;
    }
    dst[outIdx] = '\0';
}

std::size_t boundedStrLen(const char* buf, std::size_t maxLen) noexcept {
    if (buf == nullptr) {
        return 0U;
    }
    std::size_t len{0U};
    while (len < maxLen && buf[len] != '\0') {
        ++len;
    }
    return len;
}

void writeDigits(char* dst, std::size_t width, std::uint64_t value) noexcept {
    for (std::size_t i{width}; i > 0U; --i) {
        dst[i - 1U] = static_cast<char>('0' + (value % 10U));
        value /= 10U;
    }
}

// Howard Hinnant's civil-from-days algorithm (pure integer, portable, noexcept).
void civilFromDays(std::int64_t daysSinceEpoch,
                   std::uint32_t& outYear,
                   std::uint32_t& outMonth,
                   std::uint32_t& outDay) noexcept {
    const std::int64_t z{daysSinceEpoch + 719468};
    const std::int64_t era{((z >= 0) ? z : (z - 146096)) / 146097};
    const std::uint64_t doe{static_cast<std::uint64_t>(z - (era * 146097))};
    const std::uint64_t yoe{(doe - (doe / 1460U) + (doe / 36524U) - (doe / 146096U)) / 365U};
    const std::int64_t y{static_cast<std::int64_t>(yoe) + (era * 400)};
    const std::uint64_t doy{doe - ((365U * yoe) + (yoe / 4U) - (yoe / 100U))};
    const std::uint64_t mp{((5U * doy) + 2U) / 153U};
    const std::uint64_t d{doy - (((153U * mp) + 2U) / 5U) + 1U};
    const std::uint64_t m{(mp < 10U) ? (mp + 3U) : (mp - 9U)};
    const std::int64_t finalYear{y + ((m <= 2U) ? 1 : 0)};

    outYear = (finalYear > 0) ? static_cast<std::uint32_t>(finalYear) : 1970U;
    outMonth = static_cast<std::uint32_t>(m);
    outDay = static_cast<std::uint32_t>(d);
}

} // namespace

void LogRecord::setDeviceTag(std::string_view tag) noexcept {
    copyBoundedAscii(tag, deviceTag, kMaxDeviceTag, truncated);
}

void LogRecord::setMessage(std::string_view text) noexcept {
    copyBoundedAscii(text, message, kMaxMessage, truncated);
}

std::string_view LogRecord::deviceTagView() const noexcept {
    return std::string_view{deviceTag, boundedStrLen(deviceTag, kMaxDeviceTag)};
}

std::string_view LogRecord::messageView() const noexcept {
    return std::string_view{message, boundedStrLen(message, kMaxMessage)};
}

StorageLogPolicy StorageLogPolicy::forStorage(tfm::file::StorageKind kind) noexcept {
    switch (kind) {
    case tfm::file::StorageKind::LocalHdd:
        return StorageLogPolicy{128U * 1024U, 256U * 1024U, 1500U, 4000U};
    case tfm::file::StorageKind::LocalSsd:
        return StorageLogPolicy{32U * 1024U, 32U * 1024U, 250U, 250U};
    case tfm::file::StorageKind::NetworkShare:
        return StorageLogPolicy{64U * 1024U, 128U * 1024U, 1000U, 2500U};
    case tfm::file::StorageKind::Unknown:
    default:
        return StorageLogPolicy{32U * 1024U, 64U * 1024U, 500U, 1500U};
    }
}

bool StorageLogPolicy::shouldFlush(std::size_t bufferedBytes,
                                   std::uint32_t elapsedMs,
                                   bool sameDeviceScanActive,
                                   FlushUrgency urgency) const noexcept {
    if (bufferedBytes == 0U) {
        return false;
    }
    if (urgency == FlushUrgency::Immediate) {
        return true;
    }

    const std::size_t byteLimit{sameDeviceScanActive ? activeScanBytes : batchBytes};
    const std::uint32_t timeLimit{sameDeviceScanActive ? activeScanFlushMs : flushIntervalMs};
    return (bufferedBytes >= byteLimit) || (elapsedMs >= timeLimit);
}

bool LogFilter::matches(const LogRecord& rec) const noexcept {
    if (static_cast<std::uint8_t>(rec.level) < static_cast<std::uint8_t>(minLevel)) {
        return false;
    }
    if ((categoryMask & categoryBit(rec.category)) == 0U) {
        return false;
    }
    if ((storageKindMask & storageKindBit(rec.storageKind)) == 0U) {
        return false;
    }
    if (fromTimestampMs > 0 && rec.timestampMs < fromTimestampMs) {
        return false;
    }
    if (toTimestampMs > 0 && rec.timestampMs > toTimestampMs) {
        return false;
    }
    if (!devicePrefix.empty()) {
        const std::string_view tag{rec.deviceTagView()};
        if (tag.size() < devicePrefix.size()) {
            return false;
        }
        if (tag.substr(0U, devicePrefix.size()) != std::string_view{devicePrefix}) {
            return false;
        }
    }
    return true;
}

std::string_view logLevelName(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return "TRACE";
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warn:
        return "WARN";
    case LogLevel::Error:
        return "ERROR";
    case LogLevel::Fatal:
        return "FATAL";
    case LogLevel::Off:
        return "OFF";
    default:
        return "UNKNOWN";
    }
}

bool parseLogLevel(std::string_view text, LogLevel& outLevel) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "trace")) {
        outLevel = LogLevel::Trace;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "debug")) {
        outLevel = LogLevel::Debug;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "info")) {
        outLevel = LogLevel::Info;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "warn") ||
        tfm::file::equalsIgnoreCase(text, "warning")) {
        outLevel = LogLevel::Warn;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "error")) {
        outLevel = LogLevel::Error;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "fatal")) {
        outLevel = LogLevel::Fatal;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "off")) {
        outLevel = LogLevel::Off;
        return true;
    }
    return false;
}

std::string_view logCategoryName(LogCategory category) noexcept {
    switch (category) {
    case LogCategory::General:
        return "General";
    case LogCategory::Scanner:
        return "Scanner";
    case LogCategory::Storage:
        return "Storage";
    case LogCategory::Media:
        return "Media";
    case LogCategory::Scraper:
        return "Scraper";
    case LogCategory::Sync:
        return "Sync";
    case LogCategory::Renamer:
        return "Renamer";
    case LogCategory::Ui:
        return "Ui";
    default:
        return "General";
    }
}

bool parseLogCategory(std::string_view text, LogCategory& outCategory) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "general")) {
        outCategory = LogCategory::General;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "scanner")) {
        outCategory = LogCategory::Scanner;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "storage")) {
        outCategory = LogCategory::Storage;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "media")) {
        outCategory = LogCategory::Media;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "scraper")) {
        outCategory = LogCategory::Scraper;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "sync")) {
        outCategory = LogCategory::Sync;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "renamer")) {
        outCategory = LogCategory::Renamer;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "ui")) {
        outCategory = LogCategory::Ui;
        return true;
    }
    return false;
}

std::string_view overflowPolicyName(OverflowPolicy policy) noexcept {
    switch (policy) {
    case OverflowPolicy::DropNewest:
        return "drop_newest";
    case OverflowPolicy::PreserveCritical:
        return "preserve_critical";
    default:
        return "drop_newest";
    }
}

bool parseOverflowPolicy(std::string_view text, OverflowPolicy& outPolicy) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "drop_newest")) {
        outPolicy = OverflowPolicy::DropNewest;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "preserve_critical")) {
        outPolicy = OverflowPolicy::PreserveCritical;
        return true;
    }
    return false;
}

std::size_t formatUtcIso8601(std::int64_t timestampMs,
                             char* outBuf,
                             std::size_t bufSize) noexcept {
    constexpr std::size_t kIsoLen{24U}; // YYYY-MM-DDTHH:MM:SS.sssZ
    if (outBuf == nullptr || bufSize <= kIsoLen) {
        if (outBuf != nullptr && bufSize > 0U) {
            outBuf[0] = '\0';
        }
        return 0U;
    }

    const std::uint64_t clampedMs{(timestampMs > 0) ? static_cast<std::uint64_t>(timestampMs) : 0U};
    const std::uint64_t ms{clampedMs % 1000U};
    const std::uint64_t totalSec{clampedMs / 1000U};
    const std::uint64_t sec{totalSec % 60U};
    const std::uint64_t totalMin{totalSec / 60U};
    const std::uint64_t min{totalMin % 60U};
    const std::uint64_t totalHour{totalMin / 60U};
    const std::uint64_t hour{totalHour % 24U};
    const std::int64_t days{static_cast<std::int64_t>(totalHour / 24U)};

    std::uint32_t year{1970U};
    std::uint32_t month{1U};
    std::uint32_t day{1U};
    civilFromDays(days, year, month, day);

    writeDigits(outBuf + 0U, 4U, year);
    outBuf[4] = '-';
    writeDigits(outBuf + 5U, 2U, month);
    outBuf[7] = '-';
    writeDigits(outBuf + 8U, 2U, day);
    outBuf[10] = 'T';
    writeDigits(outBuf + 11U, 2U, hour);
    outBuf[13] = ':';
    writeDigits(outBuf + 14U, 2U, min);
    outBuf[16] = ':';
    writeDigits(outBuf + 17U, 2U, sec);
    outBuf[19] = '.';
    writeDigits(outBuf + 20U, 3U, ms);
    outBuf[23] = 'Z';
    outBuf[24] = '\0';
    return kIsoLen;
}

} // namespace tfm::log
