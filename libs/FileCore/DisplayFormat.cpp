/// @file DisplayFormat.cpp
/// @brief Implementation of locale-independent human-readable size and timestamp formatters.
#include "DisplayFormat.h"

#include <cstddef>
#include <cstdint>
#include <ctime>

#include <array>
#include <string>
#include <string_view>

namespace tfm::file {

namespace {

void appendTwoDigits(std::string& out, int value) {
    const int clamped{(value < 0) ? 0 : ((value > 99) ? 99 : value)};
    out.push_back(static_cast<char>('0' + (clamped / 10)));
    out.push_back(static_cast<char>('0' + (clamped % 10)));
}

void appendFourDigits(std::string& out, int value) {
    const int clamped{(value < 0) ? 0 : ((value > 9999) ? 9999 : value)};
    appendTwoDigits(out, clamped / 100);
    appendTwoDigits(out, clamped % 100);
}

bool toCalendarTime(std::time_t secs, TimeZoneMode tz, std::tm& outTm) noexcept {
#if defined(_WIN32)
    const errno_t err{(tz == TimeZoneMode::Utc) ? ::gmtime_s(&outTm, &secs)
                                                : ::localtime_s(&outTm, &secs)};
    return err == 0;
#else
    const std::tm* res{(tz == TimeZoneMode::Utc) ? ::gmtime_r(&secs, &outTm)
                                                 : ::localtime_r(&secs, &outTm)};
    return res != nullptr;
#endif
}

} // namespace

std::string formatFileSize(std::uint64_t bytes, SizeUnitBase base) {
    static constexpr std::array<std::string_view, 6U> kUnits{
        "B", "KB", "MB", "GB", "TB", "PB"};
    const std::uint64_t divisor{(base == SizeUnitBase::Decimal) ? 1000ULL : 1024ULL};

    if (bytes < divisor) {
        return std::to_string(bytes) + " B";
    }

    std::uint64_t whole{bytes};
    std::uint64_t rem{0ULL};
    std::size_t unitIdx{0U};
    while ((whole >= divisor) && ((unitIdx + 1U) < kUnits.size())) {
        rem = whole % divisor;
        whole /= divisor;
        ++unitIdx;
    }

    // Round remainder to 2 decimal places using overflow-free integer math (rem < 1024).
    std::uint64_t hundredths{((rem * 100ULL) + (divisor / 2ULL)) / divisor};
    if (hundredths >= 100ULL) {
        hundredths = 0ULL;
        ++whole;
        if ((whole >= divisor) && ((unitIdx + 1U) < kUnits.size())) {
            whole /= divisor;
            ++unitIdx;
        }
    }

    std::string out{std::to_string(whole)};
    out.push_back('.');
    appendTwoDigits(out, static_cast<int>(hundredths));
    out.push_back(' ');
    out.append(kUnits[unitIdx]);
    return out;
}

std::string formatEpochMs(std::int64_t epochMs, TimeZoneMode tz) {
    if (epochMs <= 0) {
        return "-";
    }

    const std::time_t secs{static_cast<std::time_t>(epochMs / 1000)};
    std::tm tmVal{};
    if (!toCalendarTime(secs, tz, tmVal)) {
        return "-";
    }

    std::string out{};
    out.reserve(19U);
    appendFourDigits(out, tmVal.tm_year + 1900);
    out.push_back('-');
    appendTwoDigits(out, tmVal.tm_mon + 1);
    out.push_back('-');
    appendTwoDigits(out, tmVal.tm_mday);
    out.push_back(' ');
    appendTwoDigits(out, tmVal.tm_hour);
    out.push_back(':');
    appendTwoDigits(out, tmVal.tm_min);
    out.push_back(':');
    appendTwoDigits(out, tmVal.tm_sec);
    return out;
}

} // namespace tfm::file
