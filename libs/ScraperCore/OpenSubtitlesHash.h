/// @file OpenSubtitlesHash.h
/// @brief Zero-Qt OpenSubtitles / VLsub 64-bit video file hash calculator over IFileSystem.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "FileTypes.h"

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::scraper {

/// @class OpenSubtitlesHash
/// @brief Computes the standard 64-bit OpenSubtitles/VLsub moviehash using O(1) 64 KiB head/tail reads.
class OpenSubtitlesHash final {
public:
    static constexpr std::uint64_t kChunkBytes{65536U};
    static constexpr std::size_t kHashHexLen{16U};

    /// @brief Compute the 64-bit OpenSubtitles hash for a video file via IFileSystem::readRange().
    /// @param[in] fs Filesystem seam.
    /// @param[in] path File path (must be a regular file >= 65536 bytes).
    /// @param[out] outHash Populated 64-bit OpenSubtitles hash on FileError::Ok.
    /// @param[out] outFileSize Populated file size in bytes on FileError::Ok.
    /// @return FileError::Ok on success, InvalidPath if directory or < 64 KiB, or I/O error.
    [[nodiscard]] static tfm::file::FileError compute(const tfm::file::IFileSystem& fs,
                                                      std::string_view path,
                                                      std::uint64_t& outHash,
                                                      std::uint64_t& outFileSize);

    /// @brief Sum consecutive little-endian 64-bit unsigned words across a byte buffer.
    /// @param[in] data Pointer to input bytes (may be nullptr when len == 0).
    /// @param[in] len Byte count (complete 8-byte words are summed).
    /// @return Wrapping 64-bit unsigned sum.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint64_t sumLe64Block(const std::uint8_t* data,
                                                    std::size_t len) noexcept;

    /// @brief Format a 64-bit hash into a 16-char lowercase ASCII hex buffer (no NUL terminator).
    /// @param[in] hash 64-bit hash value.
    /// @param[out] outBuf Caller-supplied 16-byte buffer.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    static void formatHex(std::uint64_t hash, char (&outBuf)[kHashHexLen]) noexcept;

    /// @brief Format a 64-bit hash as a 16-char lowercase ASCII hex std::string.
    /// @param[in] hash 64-bit hash value.
    /// @return 16-character lowercase hex string.
    [[nodiscard]] static std::string toHex(std::uint64_t hash);
};

} // namespace tfm::scraper
