/// @file ZipInflate.h
/// @brief Zero-dependency, bounded RFC 1951 DEFLATE decompressor for ZIP subtitle entries.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

namespace tfm::scraper {

/// @enum InflateError
/// @brief Status codes returned by inflateDeflate().
enum class InflateError : std::uint8_t {
    Ok = 0U,        ///< Stream decompressed cleanly within maxOutBytes.
    InvalidStream,  ///< Malformed block header, Huffman table, or back-reference distance.
    OutputTooLarge, ///< Decompressed output would exceed maxOutBytes (zip-bomb guard).
    TruncatedInput  ///< Input ended before final end-of-block symbol.
};

/// @brief Decompress a raw RFC 1951 DEFLATE byte stream with strict output cap.
/// @param[in] src Pointer to compressed bytes (may be nullptr only if srcLen == 0).
/// @param[in] srcLen Length of compressed byte buffer.
/// @param[in] maxOutBytes Hard upper bound on decompressed output size.
/// @param[out] out Decompressed bytes (cleared on entry and on failure).
/// @return InflateError::Ok on success or deterministic error code.
[[nodiscard]] InflateError inflateDeflate(const std::uint8_t* src,
                                          std::size_t srcLen,
                                          std::size_t maxOutBytes,
                                          std::vector<std::uint8_t>& out);

} // namespace tfm::scraper
