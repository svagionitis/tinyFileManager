/// @file SevenZDecode.h
/// @brief Zero-Qt, bounded in-memory .7z decoder backed by vendored LZMA SDK.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "SubtitleArchive.h"

namespace tfm::scraper {

/// @enum SevenZError
/// @brief Deterministic status codes returned by built-in .7z decoder functions.
enum class SevenZError : std::uint8_t {
    Ok = 0U,         ///< Archive parsed or entry extracted within bounds.
    Unavailable,     ///< Built without TFM_HAS_LZMASDK.
    InvalidArchive,  ///< Bad magic, corrupt header, truncated stream, or CRC mismatch.
    Encrypted,       ///< Archive uses encryption (unsupported).
    InputTooLarge,   ///< Input exceeds kMax7zArchiveBytes (16 MiB).
    OutputTooLarge,  ///< Entry exceeds hard output cap (bomb guard).
    AllocLimit,      ///< Decoder heap allocation exceeded budget.
    EntryNotFound,   ///< Entry index out of bounds, directory, or unsafe path.
    UnsupportedCodec ///< Unsupported compression method or filter.
};

/// @brief List up to 256 safe, non-directory entries from an in-memory .7z archive.
/// @param[in] rawBytes Raw .7z archive bytes (<= 16 MiB).
/// @param[out] outEntries Discovered entries (cleared on entry and on failure).
/// @return SevenZError::Ok on success or deterministic error code.
[[nodiscard]] SevenZError list7zEntries(std::string_view rawBytes,
                                        std::vector<ArchiveEntry>& outEntries);

/// @brief Extract one entry from an in-memory .7z archive with strict output cap.
/// @param[in] rawBytes Raw .7z archive bytes (<= 16 MiB).
/// @param[in] entryIndex 0-based file index inside the .7z archive.
/// @param[in] maxOutBytes Caller upper bound on extracted bytes (clamped to 4 MiB).
/// @param[out] outBytes Extracted bytes (cleared on entry and on failure).
/// @return SevenZError::Ok on success or deterministic error code.
[[nodiscard]] SevenZError extract7zEntry(std::string_view rawBytes,
                                         std::size_t entryIndex,
                                         std::size_t maxOutBytes,
                                         std::vector<std::uint8_t>& outBytes);

/// @brief Extract the best matching subtitle entry from a multi-entry .7z archive.
/// @param[in] rawBytes Raw .7z archive bytes (<= 16 MiB).
/// @param[in] query Ranking hints (videoName, season, episode, language).
/// @param[in] maxOutBytes Hard upper bound on extracted subtitle size (clamped to 4 MiB).
/// @param[out] outText Extracted subtitle text (guaranteed NUL-free on success).
/// @param[out] outEntryName Optional winning entry name inside the archive.
/// @return True iff a safe subtitle entry was selected and extracted cleanly.
[[nodiscard]] bool extractBest7zSub(std::string_view rawBytes,
                                    const ArchiveSelectQuery& query,
                                    std::size_t maxOutBytes,
                                    std::string& outText,
                                    std::string* outEntryName = nullptr);

} // namespace tfm::scraper
