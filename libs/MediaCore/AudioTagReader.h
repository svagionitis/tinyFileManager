/// @file AudioTagReader.h
/// @brief Zero-dependency ID3v1/v2 and Vorbis/Opus comment tag reader (zero Qt, zero regex).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::file {
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @struct AudioTags
/// @brief Normalized metadata tags extracted from MP3, FLAC, or Ogg/Opus headers.
struct AudioTags final {
    std::string title{};
    std::string artist{};
    std::string album{};
    std::string albumArtist{};
    std::string genre{};
    std::string comment{};
    std::string lyrics{};
    std::uint16_t year{0U};
    std::uint16_t trackNumber{0U};
    std::uint16_t trackTotal{0U};
    std::uint16_t discNumber{0U};
    std::uint16_t discTotal{0U};

    /// @brief Return true when no tag field was populated.
    [[nodiscard]] bool empty() const noexcept;
};

/// @class AudioTagReader
/// @brief Bounded binary parser for ID3v1/v1.1, ID3v2.2/v2.3/v2.4, FLAC Vorbis, and Ogg/Opus tags.
class AudioTagReader final {
public:
    static constexpr std::size_t kMaxHeaderBytes{256U * 1024U};
    static constexpr std::size_t kMaxFrames{256U};
    static constexpr std::size_t kMaxComments{256U};
    static constexpr std::size_t kMaxValueLen{4096U};

    /// @brief Parse audio tags directly from an in-memory header buffer.
    /// @param[in] data Pointer to header bytes (may be nullptr when len == 0).
    /// @param[in] len Number of valid bytes.
    /// @param[out] outTags Populated with any recognized tags.
    /// @return True if a supported tag block was parsed (even if partial); false otherwise.
    [[nodiscard]] static bool parseBytes(const std::uint8_t* data,
                                         std::size_t len,
                                         AudioTags& outTags);

    /// @brief Parse an ID3v1 / ID3v1.1 128-byte tail block starting with "TAG".
    /// @param[in] data Pointer to the 128-byte tail buffer.
    /// @param[in] len Must be >= 128.
    /// @param[out] outTags Populated with Latin-1 decoded ID3v1 fields.
    /// @return True if "TAG" magic matched and fields were extracted.
    [[nodiscard]] static bool parseId3v1(const std::uint8_t* data,
                                         std::size_t len,
                                         AudioTags& outTags);

    /// @brief Read header (and optional 128-byte ID3v1 tail) via IFileSystem and parse tags.
    /// @param[in] fs Read-only filesystem seam.
    /// @param[in] path Audio file path.
    /// @param[out] outTags Populated with extracted tags.
    /// @return True if any tags were parsed; false on I/O error or untagged file.
    [[nodiscard]] static bool readTags(const tfm::file::IFileSystem& fs,
                                       std::string_view path,
                                       AudioTags& outTags);
};

} // namespace tfm::media
