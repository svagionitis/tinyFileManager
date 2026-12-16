/// @file MediaBadgeFormatter.h
/// @brief Zero-heap stream badge classifiers and formatted badge/renamer helpers.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "RenamerEngine.h"

namespace tfm::media {

/// @enum BadgeCategory
/// @brief Semantic category for visual styling of a technical media badge.
enum class BadgeCategory : std::uint8_t {
    Resolution = 0U, ///< 4K, 1440p, 1080p, 720p, 576p, 480p, SD.
    DynamicRange,    ///< DV, HDR10+, HDR10, HLG, 10-bit, 12-bit.
    VideoCodec,      ///< AV1, HEVC, AVC, VP9, MPEG2.
    AudioCodec,      ///< Atmos, TrueHD, DTS-HD, DTS, EAC3, AC3, Opus, FLAC, AAC, MP3.
    AudioChannels,   ///< 7.1, 5.1, 2.1, 2.0, 1.0.
    AudioLanguage,   ///< EN, EL, JA, FR, etc.
    SubtitleCount    ///< Embedded subtitle summary (e.g. "SUB: EN, EL").
};

/// @struct MediaBadge
/// @brief Single categorized media capability pill/badge.
struct MediaBadge final {
    BadgeCategory category{BadgeCategory::Resolution}; ///< Semantic color group.
    std::string label{};                               ///< Compact display text.
};

/// @class MediaBadgeFormatter
/// @brief Pure C++17 badge classifier and renamer-metadata bridge for TechInfo.
class MediaBadgeFormatter final {
public:
    /// @brief Classify video dimensions into a canonical resolution badge (zero-heap).
    /// @param[in] width Video pixel width.
    /// @param[in] height Video pixel height.
    /// @return Static badge view ("4K", "1440p", "1080p", "720p", "576p", "480p", "SD", or "").
    [[nodiscard]] static std::string_view resolutionLabel(std::uint32_t width,
                                                          std::uint32_t height) noexcept;

    /// @brief Map HdrFormat to its display badge label (zero-heap).
    /// @param[in] fmt Dynamic range classification.
    /// @return Static badge view ("DV", "HDR10+", "HDR10", "HLG", or "" for SDR).
    [[nodiscard]] static std::string_view hdrLabel(HdrFormat fmt) noexcept;

    /// @brief Map Stereo3DFormat to its display badge label (zero-heap).
    /// @param[in] fmt Stereoscopic 3D classification.
    /// @return Static badge view ("3D MVC", "3D SBS", "3D TAB", "3D", or "" for 2D).
    [[nodiscard]] static std::string_view stereo3DLabel(Stereo3DFormat fmt) noexcept;

    /// @brief Map DiscFormat to its display badge label (zero-heap).
    /// @param[in] fmt Optical disc classification.
    /// @return Static badge view ("BDMV", "DVD", "ISO", or "" for standalone files).
    [[nodiscard]] static std::string_view discLabel(DiscFormat fmt) noexcept;

    /// @brief Map an audio channel count to canonical layout notation (zero-heap).
    /// @param[in] channels Number of channels.
    /// @return Static layout view ("7.1", "5.1", "2.1", "2.0", "1.0", or "").
    [[nodiscard]] static std::string_view channelLayoutLabel(std::uint8_t channels) noexcept;

    /// @brief Normalize raw MKV/MP4 video codec ID to short display label (zero-heap).
    /// @param[in] rawCodec Container codec string (e.g. "V_MPEGH/ISO/HEVC", "hvc1", "avc1").
    /// @return Static label ("AV1", "HEVC", "AVC", "VP9", "MPEG2", or "").
    [[nodiscard]] static std::string_view videoCodecLabel(std::string_view rawCodec) noexcept;

    /// @brief Normalize raw MKV/MP4 audio codec ID to short display label (zero-heap).
    /// @param[in] rawCodec Container codec string (e.g. "A_TRUEHD", "ec-3", "mp4a").
    /// @param[in] hasAtmos True if Dolby Atmos / JOC extension was detected.
    /// @return Static label ("Atmos", "TrueHD", "DTS-HD", "DTS", "EAC3", "AC3", etc.).
    [[nodiscard]] static std::string_view audioCodecLabel(std::string_view rawCodec,
                                                          bool hasAtmos = false) noexcept;

    /// @brief Map ISO 639-2/BCP-47 language code to uppercase 2-letter badge (zero-heap).
    /// @param[in] isoCode Raw language tag (e.g. "eng", "ell", "gre", "jpn", "en-US").
    /// @return Static 2-letter uppercase code ("EN", "EL", "JA", etc.) or "" if unknown/und.
    [[nodiscard]] static std::string_view shortLangLabel(std::string_view isoCode) noexcept;

    /// @brief Build the ordered list of categorized display badges for a TechInfo record.
    /// @param[in] info Probed technical metadata.
    /// @return Ordered vector of MediaBadge entries.
    [[nodiscard]] static std::vector<MediaBadge> buildBadges(const TechInfo& info);

    /// @brief Format a compact single-line badge summary (e.g. "4K | HDR10 | HEVC | EAC3 5.1").
    /// @param[in] info Probed technical metadata.
    /// @return Formatted summary string (empty if no technical metadata is present).
    [[nodiscard]] static std::string formatBadgeSummary(const TechInfo& info);

    /// @brief Populate empty technical fields in RenameMetadata from TechInfo.
    /// @param[in] info Probed technical metadata.
    /// @param[in,out] ioMeta RenameMetadata updated without overwriting caller-set fields.
    static void fillRenameMeta(const TechInfo& info, tfm::file::RenameMetadata& ioMeta);
};

} // namespace tfm::media
