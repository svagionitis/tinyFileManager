/// @file DisplayFormat.h
/// @brief Locale-independent human-readable file size and timestamp formatting helpers.
#pragma once

#include <cstdint>

#include <string>

namespace tfm::file {

/// @enum SizeUnitBase
/// @brief Unit step base for formatFileSize().
enum class SizeUnitBase : std::uint8_t {
    Binary = 0U, ///< 1024-based steps (B, KB, MB, GB, TB, PB).
    Decimal      ///< 1000-based SI steps (B, KB, MB, GB, TB, PB).
};

/// @enum TimeZoneMode
/// @brief Timezone selection for formatEpochMs().
enum class TimeZoneMode : std::uint8_t {
    Local = 0U, ///< Convert UTC epoch milliseconds to host local time.
    Utc         ///< Format UTC epoch milliseconds in UTC.
};

/// @brief Format a byte count into a human-readable size string (e.g. "1.50 KB", "4.25 MB").
/// @details Uses pure integer arithmetic to avoid floating-point and C-locale inconsistencies.
/// @param[in] bytes File size in bytes.
/// @param[in] base Binary (1024) or Decimal (1000) unit scaling.
/// @return Human-readable size string with unit suffix.
[[nodiscard]] std::string formatFileSize(std::uint64_t bytes,
                                         SizeUnitBase base = SizeUnitBase::Binary);

/// @brief Format a UTC epoch millisecond timestamp as "YYYY-MM-DD HH:MM:SS".
/// @details Returns "-" when epochMs <= 0 or conversion fails.
/// @param[in] epochMs UTC epoch milliseconds.
/// @param[in] tz Local or UTC timezone rendering.
/// @return Formatted ISO-like date-time string or "-".
[[nodiscard]] std::string formatEpochMs(std::int64_t epochMs,
                                        TimeZoneMode tz = TimeZoneMode::Local);

} // namespace tfm::file
