/// @file MediaBadgeFormatter.cpp
/// @brief Implementation of zero-heap stream badge classifiers and renamer metadata bridge.
#include "MediaBadgeFormatter.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "RenamerEngine.h"

namespace tfm::media {

namespace {

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    for (std::size_t i{0U}; i + needle.size() <= haystack.size(); ++i) {
        bool ok{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(haystack[i + j]) != tfm::file::toLowerAscii(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

std::string joinUniqueLangs(const std::vector<std::string>& langs,
                            std::string_view sep,
                            bool uppercase,
                            std::size_t maxCount) {
    std::vector<std::string> seen{};
    std::string out{};
    for (const std::string& raw : langs) {
        const std::string_view code{MediaBadgeFormatter::shortLangLabel(raw)};
        if (code.empty()) {
            continue;
        }
        std::string item{};
        item.reserve(code.size());
        for (char ch : code) {
            item.push_back(uppercase ? ch : tfm::file::toLowerAscii(ch));
        }
        bool dup{false};
        for (const std::string& prev : seen) {
            if (prev == item) {
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }
        seen.push_back(item);
        if (seen.size() <= maxCount) {
            if (!out.empty()) {
                out.append(sep);
            }
            out.append(item);
        }
    }
    return out;
}

} // namespace

std::string_view MediaBadgeFormatter::resolutionLabel(std::uint32_t width,
                                                      std::uint32_t height) noexcept {
    if (width == 0U && height == 0U) {
        return {};
    }
    if (width >= 7600U || height >= 4300U) {
        return "8K";
    }
    if (width >= 3800U || height >= 2100U) {
        return "4K";
    }
    if (width >= 2500U || height >= 1400U) {
        return "1440p";
    }
    if (width >= 1900U || height >= 1000U) {
        return "1080p";
    }
    if (width >= 1260U || height >= 700U) {
        return "720p";
    }
    if (height >= 540U) {
        return "576p";
    }
    if (height >= 440U) {
        return "480p";
    }
    return "SD";
}

std::string_view MediaBadgeFormatter::hdrLabel(HdrFormat fmt) noexcept {
    switch (fmt) {
        case HdrFormat::Sdr:
            return {};
        case HdrFormat::Hdr10:
            return "HDR10";
        case HdrFormat::Hdr10Plus:
            return "HDR10+";
        case HdrFormat::Hlg:
            return "HLG";
        case HdrFormat::DolbyVision:
            return "DV";
    }
    return {};
}

std::string_view MediaBadgeFormatter::stereo3DLabel(Stereo3DFormat fmt) noexcept {
    switch (fmt) {
        case Stereo3DFormat::None:
            return {};
        case Stereo3DFormat::Sbs:
            return "3D SBS";
        case Stereo3DFormat::Tab:
            return "3D TAB";
        case Stereo3DFormat::Mvc:
            return "3D MVC";
        case Stereo3DFormat::FrameSequential:
        case Stereo3DFormat::Anaglyph:
            return "3D";
    }
    return {};
}

std::string_view MediaBadgeFormatter::discLabel(DiscFormat fmt) noexcept {
    switch (fmt) {
        case DiscFormat::None:
            return {};
        case DiscFormat::Bdmv:
            return "BDMV";
        case DiscFormat::VideoTs:
            return "DVD";
        case DiscFormat::IsoImage:
            return "ISO";
    }
    return {};
}

std::string_view MediaBadgeFormatter::channelLayoutLabel(std::uint8_t channels) noexcept {
    switch (channels) {
        case 1U:
            return "1.0";
        case 2U:
            return "2.0";
        case 3U:
            return "2.1";
        case 4U:
            return "4.0";
        case 5U:
            return "5.0";
        case 6U:
            return "5.1";
        case 7U:
            return "6.1";
        case 8U:
            return "7.1";
        default:
            return {};
    }
}

std::string_view MediaBadgeFormatter::videoCodecLabel(std::string_view rawCodec) noexcept {
    if (rawCodec.empty()) {
        return {};
    }
    if (containsIgnoreCase(rawCodec, "hevc") || containsIgnoreCase(rawCodec, "hvc1") ||
        containsIgnoreCase(rawCodec, "hev1") || containsIgnoreCase(rawCodec, "h265") ||
        containsIgnoreCase(rawCodec, "x265") || containsIgnoreCase(rawCodec, "mpegh")) {
        return "HEVC";
    }
    if (containsIgnoreCase(rawCodec, "av01") || containsIgnoreCase(rawCodec, "av1")) {
        return "AV1";
    }
    if (containsIgnoreCase(rawCodec, "avc") || containsIgnoreCase(rawCodec, "h264") ||
        containsIgnoreCase(rawCodec, "x264")) {
        return "AVC";
    }
    if (containsIgnoreCase(rawCodec, "vp09") || containsIgnoreCase(rawCodec, "vp9")) {
        return "VP9";
    }
    if (containsIgnoreCase(rawCodec, "mpeg2") || containsIgnoreCase(rawCodec, "mp2v")) {
        return "MPEG2";
    }
    if (containsIgnoreCase(rawCodec, "mpeg4") || containsIgnoreCase(rawCodec, "mp4v")) {
        return "MPEG4";
    }
    return {};
}

std::string_view MediaBadgeFormatter::audioCodecLabel(std::string_view rawCodec,
                                                      bool hasAtmos) noexcept {
    if (hasAtmos) {
        return "Atmos";
    }
    if (rawCodec.empty()) {
        return {};
    }
    if (containsIgnoreCase(rawCodec, "truehd") || containsIgnoreCase(rawCodec, "mlpa")) {
        return "TrueHD";
    }
    if (containsIgnoreCase(rawCodec, "dtsh") || containsIgnoreCase(rawCodec, "dts-hd") ||
        containsIgnoreCase(rawCodec, "dts_hd")) {
        return "DTS-HD";
    }
    if (containsIgnoreCase(rawCodec, "dts")) {
        return "DTS";
    }
    if (containsIgnoreCase(rawCodec, "eac3") || containsIgnoreCase(rawCodec, "ec-3") ||
        containsIgnoreCase(rawCodec, "e-ac-3")) {
        return "EAC3";
    }
    if (containsIgnoreCase(rawCodec, "ac3") || containsIgnoreCase(rawCodec, "ac-3")) {
        return "AC3";
    }
    if (containsIgnoreCase(rawCodec, "opus")) {
        return "Opus";
    }
    if (containsIgnoreCase(rawCodec, "flac")) {
        return "FLAC";
    }
    if (containsIgnoreCase(rawCodec, "alac")) {
        return "ALAC";
    }
    if (containsIgnoreCase(rawCodec, "vorbis")) {
        return "Vorbis";
    }
    if (containsIgnoreCase(rawCodec, "aac") || containsIgnoreCase(rawCodec, "mp4a")) {
        return "AAC";
    }
    if (containsIgnoreCase(rawCodec, "mp3") || containsIgnoreCase(rawCodec, "mpeg/l3")) {
        return "MP3";
    }
    if (containsIgnoreCase(rawCodec, "pcm") || containsIgnoreCase(rawCodec, "wav")) {
        return "PCM";
    }
    return {};
}

std::string_view MediaBadgeFormatter::shortLangLabel(std::string_view isoCode) noexcept {
    if (isoCode.empty()) {
        return {};
    }
    // Strip BCP-47 region subtag (e.g. "en-US" -> "en").
    const std::size_t dash{isoCode.find_first_of("-_")};
    const std::string_view base{(dash == std::string_view::npos) ? isoCode : isoCode.substr(0U, dash)};

    struct LangMap final {
        std::string_view tag;
        std::string_view out;
    };
    static constexpr std::array<LangMap, 37U> kLangTable{{
        {"en", "EN"}, {"eng", "EN"},
        {"el", "EL"}, {"ell", "EL"}, {"gre", "EL"},
        {"ja", "JA"}, {"jpn", "JA"},
        {"fr", "FR"}, {"fra", "FR"}, {"fre", "FR"},
        {"de", "DE"}, {"deu", "DE"}, {"ger", "DE"},
        {"es", "ES"}, {"spa", "ES"},
        {"it", "IT"}, {"ita", "IT"},
        {"pt", "PT"}, {"por", "PT"},
        {"ru", "RU"}, {"rus", "RU"},
        {"zh", "ZH"}, {"zho", "ZH"}, {"chi", "ZH"},
        {"ko", "KO"}, {"kor", "KO"},
        {"nl", "NL"}, {"nld", "NL"}, {"dut", "NL"},
        {"pl", "PL"}, {"pol", "PL"},
        {"tr", "TR"}, {"tur", "TR"},
        {"ar", "AR"}, {"ara", "AR"},
        {"hi", "HI"}, {"hin", "HI"}
    }};

    for (const LangMap& entry : kLangTable) {
        if (tfm::file::equalsIgnoreCase(base, entry.tag)) {
            return entry.out;
        }
    }
    return {};
}

std::vector<MediaBadge> MediaBadgeFormatter::buildBadges(const TechInfo& info) {
    std::vector<MediaBadge> badges{};

    const std::string_view res{resolutionLabel(info.width, info.height)};
    if (!res.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::Resolution, std::string{res}});
    }

    const std::string_view hdr{hdrLabel(info.hdrFormat)};
    if (!hdr.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::DynamicRange, std::string{hdr}});
    } else if (info.videoBitDepth >= 10U) {
        badges.push_back(MediaBadge{
            BadgeCategory::DynamicRange,
            std::to_string(static_cast<unsigned>(info.videoBitDepth)) + "-bit"});
    }

    const std::string_view vCodec{videoCodecLabel(info.videoCodec)};
    if (!vCodec.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::VideoCodec, std::string{vCodec}});
    }

    // Select primary audio track (default track if present, otherwise first or legacy fields).
    std::string_view rawAudio{info.audioCodec};
    std::uint8_t channels{info.audioChannels};
    bool hasAtmos{false};
    for (const AudioStreamInfo& a : info.audioStreams) {
        if (a.isDefault) {
            rawAudio = a.codec;
            channels = (a.channels > 0U) ? a.channels : channels;
            hasAtmos = a.hasAtmos;
            break;
        }
    }
    if (!info.audioStreams.empty() && rawAudio.empty()) {
        rawAudio = info.audioStreams.front().codec;
        channels = info.audioStreams.front().channels;
        hasAtmos = info.audioStreams.front().hasAtmos;
    }

    const std::string_view aCodec{audioCodecLabel(rawAudio, hasAtmos)};
    if (!aCodec.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::AudioCodec, std::string{aCodec}});
    }

    const std::string_view chLabel{channelLayoutLabel(channels)};
    if (!chLabel.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::AudioChannels, std::string{chLabel}});
    }

    // Audio-only tracks (songs) display sample rate and bitrate badges.
    if (info.width == 0U && info.height == 0U && info.videoCodec.empty()) {
        std::uint32_t sr{info.sampleRateHz};
        std::uint32_t br{info.bitrateKbps};
        if (sr == 0U && !info.audioStreams.empty()) {
            sr = info.audioStreams.front().sampleRateHz;
        }
        if (br == 0U && !info.audioStreams.empty()) {
            br = info.audioStreams.front().bitrateKbps;
        }
        if (br == 0U) {
            br = info.overallBitrateKbps;
        }
        if (sr > 0U) {
            const std::uint32_t khzWhole{sr / 1000U};
            const std::uint32_t khzTenth{(sr % 1000U) / 100U};
            std::string srLabel{std::to_string(khzWhole)};
            if (khzTenth > 0U) {
                srLabel.push_back('.');
                srLabel.append(std::to_string(khzTenth));
            }
            srLabel.append(" kHz");
            badges.push_back(MediaBadge{BadgeCategory::AudioChannels, std::move(srLabel)});
        }
        if (br > 0U) {
            badges.push_back(MediaBadge{
                BadgeCategory::AudioCodec,
                std::to_string(br) + " kbps"});
        }
    }

    std::vector<std::string> audioLangs{};
    audioLangs.reserve(info.audioStreams.size());
    for (const AudioStreamInfo& a : info.audioStreams) {
        audioLangs.push_back(a.language);
    }
    const std::string audioLangStr{joinUniqueLangs(audioLangs, "/", true, 3U)};
    if (!audioLangStr.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::AudioLanguage, audioLangStr});
    }

    if (!info.subtitleStreams.empty()) {
        std::vector<std::string> subLangs{};
        subLangs.reserve(info.subtitleStreams.size());
        for (const SubtitleStreamInfo& s : info.subtitleStreams) {
            subLangs.push_back(s.language);
        }
        const std::string subLangStr{joinUniqueLangs(subLangs, ",", true, 3U)};
        if (!subLangStr.empty()) {
            badges.push_back(MediaBadge{BadgeCategory::SubtitleCount, "SUB:" + subLangStr});
        } else {
            badges.push_back(MediaBadge{
                BadgeCategory::SubtitleCount,
                "SUB:" + std::to_string(info.subtitleStreams.size())});
        }
    }

    const std::string_view s3d{stereo3DLabel(info.stereo3D)};
    if (!s3d.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::DynamicRange, std::string{s3d}});
    }

    const std::string_view disc{discLabel(info.discFormat)};
    if (!disc.empty()) {
        badges.push_back(MediaBadge{BadgeCategory::VideoCodec, std::string{disc}});
    }

    return badges;
}

std::string MediaBadgeFormatter::formatBadgeSummary(const TechInfo& info) {
    const std::vector<MediaBadge> badges{buildBadges(info)};
    std::string out{};
    for (std::size_t i{0U}; i < badges.size(); ++i) {
        if (i > 0U) {
            out.append(" | ");
        }
        out.append(badges[i].label);
    }
    return out;
}

void MediaBadgeFormatter::fillRenameMeta(const TechInfo& info, tfm::file::RenameMetadata& ioMeta) {
    if (ioMeta.resolution.empty()) {
        const std::string_view res{resolutionLabel(info.width, info.height)};
        if (!res.empty()) {
            ioMeta.resolution = std::string{res};
        }
    }
    if (ioMeta.codec.empty()) {
        const std::string_view vc{videoCodecLabel(info.videoCodec)};
        if (!vc.empty()) {
            ioMeta.codec = std::string{vc};
        }
    }
    if (ioMeta.hdr.empty()) {
        const std::string_view hdr{hdrLabel(info.hdrFormat)};
        if (!hdr.empty()) {
            ioMeta.hdr = std::string{hdr};
        }
    }
    if (ioMeta.bitDepth.empty() && info.videoBitDepth >= 8U) {
        ioMeta.bitDepth = std::to_string(static_cast<unsigned>(info.videoBitDepth)) + "bit";
    }

    bool hasAtmos{false};
    std::string_view rawAudio{info.audioCodec};
    std::uint8_t channels{info.audioChannels};
    for (const AudioStreamInfo& a : info.audioStreams) {
        if (a.isDefault) {
            rawAudio = a.codec;
            channels = (a.channels > 0U) ? a.channels : channels;
            hasAtmos = a.hasAtmos;
            break;
        }
    }
    if (ioMeta.audioCodec.empty()) {
        const std::string_view ac{audioCodecLabel(rawAudio, hasAtmos)};
        if (!ac.empty()) {
            ioMeta.audioCodec = std::string{ac};
        }
    }
    if (ioMeta.audioChannels.empty()) {
        const std::string_view ch{channelLayoutLabel(channels)};
        if (!ch.empty()) {
            ioMeta.audioChannels = std::string{ch};
        }
    }
    if (ioMeta.audioLangs.empty() && !info.audioStreams.empty()) {
        std::vector<std::string> langs{};
        langs.reserve(info.audioStreams.size());
        for (const AudioStreamInfo& a : info.audioStreams) {
            langs.push_back(a.language);
        }
        ioMeta.audioLangs = joinUniqueLangs(langs, "-", false, 4U);
    }
    if (ioMeta.subLangs.empty() && !info.subtitleStreams.empty()) {
        std::vector<std::string> langs{};
        langs.reserve(info.subtitleStreams.size());
        for (const SubtitleStreamInfo& s : info.subtitleStreams) {
            langs.push_back(s.language);
        }
        ioMeta.subLangs = joinUniqueLangs(langs, "-", false, 4U);
    }
}

} // namespace tfm::media
