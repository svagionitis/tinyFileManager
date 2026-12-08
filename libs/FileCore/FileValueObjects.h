/// @file FileValueObjects.h
/// @brief Strongly-typed FileCore value objects enforcing path and hash invariants.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace tfm::file {

/// @enum MediaFileKind
/// @brief High-level classification for primary media files, sidecars, and generic files.
enum class MediaFileKind : std::uint8_t {
    Video = 0U,   ///< Primary video container (e.g. .mkv, .mp4, .avi).
    Audio,        ///< Standalone audio file (e.g. .flac, .mp3, .aac).
    Subtitle,     ///< Subtitle sidecar (e.g. .srt, .ass, .vtt).
    Artwork,      ///< Image artwork (e.g. poster.jpg, fanart.png).
    Nfo,          ///< Kodi/Jellyfin/Plex XML metadata file (.nfo).
    Trailer,      ///< Video trailer sidecar (e.g. *-trailer.mkv).
    Sample,       ///< Video sample clip (e.g. *-sample.mkv).
    Document,     ///< Text or document file (e.g. .pdf, .txt, .md).
    Archive,      ///< Compressed archive (e.g. .zip, .7z, .tar).
    Extra,        ///< Bonus/extra video asset (e.g. extras/featurette.mkv).
    Lyrics,       ///< Synchronized or plain song lyrics (.lrc).
    CueSheet,     ///< Audio cue sheet or rip log (.cue, .log).
    DiscStructure,///< Optical disc metadata file (.ifo, .bup, .bdmv, .mpls).
    Other         ///< Unclassified generic file.
};

/// @class FileSize
/// @brief Strongly-typed non-negative file byte count.
class FileSize final {
public:
    /// @brief Construct a FileSize from a raw byte count.
    /// @param[in] bytes Byte count.
    explicit constexpr FileSize(std::uint64_t bytes = 0U) noexcept : bytes_{bytes} {}

    /// @brief Return raw byte count.
    /// @return Number of bytes.
    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return bytes_; }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(FileSize other) const noexcept { return bytes_ == other.bytes_; }

    /// @brief Ordering comparison.
    [[nodiscard]] constexpr bool operator<(FileSize other) const noexcept { return bytes_ < other.bytes_; }

private:
    std::uint64_t bytes_{0U};
};

/// @class FileTimestamp
/// @brief Strongly-typed UTC epoch millisecond timestamp.
class FileTimestamp final {
public:
    /// @brief Construct a FileTimestamp from UTC epoch milliseconds.
    /// @param[in] epochMs Milliseconds since 1970-01-01T00:00:00Z.
    explicit constexpr FileTimestamp(std::int64_t epochMs = 0) noexcept : epochMs_{epochMs} {}

    /// @brief Return raw UTC epoch milliseconds.
    /// @return Milliseconds since Unix epoch.
    [[nodiscard]] constexpr std::int64_t value() const noexcept { return epochMs_; }

    /// @brief Equality comparison.
    [[nodiscard]] constexpr bool operator==(FileTimestamp other) const noexcept { return epochMs_ == other.epochMs_; }

    /// @brief Ordering comparison.
    [[nodiscard]] constexpr bool operator<(FileTimestamp other) const noexcept { return epochMs_ < other.epochMs_; }

private:
    std::int64_t epochMs_{0};
};

/// @class ContentHash
/// @brief 32-byte SHA-256 content digest value object.
class ContentHash final {
public:
    static constexpr std::size_t kDigestSize{32U};
    static constexpr std::size_t kHexLength{64U};

    using DigestArray = std::array<std::uint8_t, kDigestSize>;

    /// @brief Default-construct an all-zero digest.
    constexpr ContentHash() noexcept = default;

    /// @brief Construct from a raw 32-byte SHA-256 digest.
    /// @param[in] digest Raw digest bytes.
    explicit constexpr ContentHash(const DigestArray& digest) noexcept : digest_{digest} {}

    /// @brief Parse a 64-character hexadecimal string into a ContentHash.
    /// @param[in] hex 64-char ASCII hex string.
    /// @return Populated ContentHash on success; std::nullopt on invalid input.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::optional<ContentHash> fromHex(std::string_view hex) noexcept;

    /// @brief Format digest as 64 lowercase ASCII hex characters into caller buffer.
    /// @param[out] outHex Destination 64-byte buffer (not NUL-terminated).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    void toHex(std::array<char, kHexLength>& outHex) const noexcept;

    /// @brief Format digest as a 64-character std::string.
    /// @return Lowercase hexadecimal string.
    [[nodiscard]] std::string toHexString() const;

    /// @brief Check whether every byte of the digest is zero.
    /// @return True if all 32 bytes are 0x00.
    [[nodiscard]] bool isZero() const noexcept;

    /// @brief Access raw 32-byte digest array.
    /// @return Const reference to underlying bytes.
    [[nodiscard]] const DigestArray& bytes() const noexcept { return digest_; }

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const ContentHash& other) const noexcept { return digest_ == other.digest_; }

    /// @brief Inequality comparison.
    [[nodiscard]] bool operator!=(const ContentHash& other) const noexcept { return digest_ != other.digest_; }

    /// @brief Lexicographical ordering comparison.
    [[nodiscard]] bool operator<(const ContentHash& other) const noexcept { return digest_ < other.digest_; }

private:
    DigestArray digest_{};
};

/// @class RelativePath
/// @brief Validated, normalized POSIX relative path rejecting traversal and roots.
/// @details Guarantees no leading '/', no Windows drive prefix ('C:'), no NUL bytes,
///          no '..' segments, and normalized '/' separators.
class RelativePath final {
public:
    /// @brief Validate and normalize a raw relative path string.
    /// @param[in] raw Untrusted path candidate.
    /// @return Validated RelativePath, or std::nullopt if invariants fail.
    [[nodiscard]] static std::optional<RelativePath> create(std::string_view raw);

    /// @brief Return normalized POSIX path view.
    /// @return Non-empty normalized path view.
    [[nodiscard]] std::string_view view() const noexcept { return path_; }

    /// @brief Return normalized POSIX path string.
    /// @return Const reference to stored path string.
    [[nodiscard]] const std::string& str() const noexcept { return path_; }

    /// @brief Return the final filename segment (after last '/').
    /// @return Filename view.
    [[nodiscard]] std::string_view fileName() const noexcept;

    /// @brief Return the parent directory portion (empty if top-level file).
    /// @return Parent path view.
    [[nodiscard]] std::string_view parentView() const noexcept;

    /// @brief Equality comparison.
    [[nodiscard]] bool operator==(const RelativePath& other) const noexcept { return path_ == other.path_; }

    /// @brief Ordering comparison.
    [[nodiscard]] bool operator<(const RelativePath& other) const noexcept { return path_ < other.path_; }

private:
    explicit RelativePath(std::string normalized) noexcept;

    std::string path_{};
};

} // namespace tfm::file
