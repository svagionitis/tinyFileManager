/// @file BuiltinMediaProbeHelpers.h
/// @brief Private binary readers and container forward declarations for BuiltinMediaProbe.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "BuiltinMediaProbe.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

inline std::uint16_t readBe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint32_t>(p[0]) << 8U) |
                                      static_cast<std::uint32_t>(p[1]));
}

inline std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) |
           (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) |
           static_cast<std::uint32_t>(p[3]);
}

inline std::uint64_t readBe64(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint64_t>(readBe32(p)) << 32U) |
           static_cast<std::uint64_t>(readBe32(p + 4U));
}

inline std::uint64_t readBeUint(const std::uint8_t* p, std::size_t len) noexcept {
    std::uint64_t acc{0U};
    for (std::size_t idx{0U}; idx < len; ++idx) {
        acc = (acc << 8U) | static_cast<std::uint64_t>(p[idx]);
    }
    return acc;
}

inline bool fourCcEq(const std::uint8_t* p, const char code[4]) noexcept {
    return (p[0] == static_cast<std::uint8_t>(code[0])) &&
           (p[1] == static_cast<std::uint8_t>(code[1])) &&
           (p[2] == static_cast<std::uint8_t>(code[2])) &&
           (p[3] == static_cast<std::uint8_t>(code[3]));
}

inline std::string sanitizeAsciiText(const std::uint8_t* data, std::size_t len, std::size_t maxLen) {
    const std::size_t cap{(len < maxLen) ? len : maxLen};
    std::string out{};
    out.reserve(cap);
    for (std::size_t i{0U}; i < cap; ++i) {
        const std::uint8_t b{data[i]};
        if (b == 0U) {
            break;
        }
        if (b >= 0x20U && b <= 0x7EU) {
            out.push_back(static_cast<char>(b));
        }
    }
    return out;
}

inline std::string normalizeLangTag(const std::uint8_t* data, std::size_t len) {
    const std::size_t cap{(len < 32U) ? len : 32U};
    std::string out{};
    out.reserve(cap);
    for (std::size_t i{0U}; i < cap; ++i) {
        const std::uint8_t b{data[i]};
        if (b == 0U) {
            break;
        }
        const char ch{static_cast<char>(b)};
        if (tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) || ch == '-' || ch == '_') {
            out.push_back(tfm::file::toLowerAscii(ch));
        }
    }
    if (out == "und") {
        return {};
    }
    return out;
}

inline bool containsWordAscii(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    for (std::size_t i{0U}; i + needle.size() <= haystack.size(); ++i) {
        bool match{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(haystack[i + j]) != tfm::file::toLowerAscii(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            const bool leftOk{(i == 0U) || !tfm::file::isAsciiAlpha(haystack[i - 1U])};
            const std::size_t end{i + needle.size()};
            const bool rightOk{(end == haystack.size()) || !tfm::file::isAsciiAlpha(haystack[end])};
            if (leftOk && rightOk) {
                return true;
            }
        }
    }
    return false;
}

inline HdrFormat mergeHdr(HdrFormat cur, HdrFormat next) noexcept {
    // Priority: DolbyVision > Hdr10Plus > Hdr10 > Hlg > Sdr.
    auto rank = [](HdrFormat f) noexcept -> std::uint8_t {
        switch (f) {
            case HdrFormat::Sdr:
                return 0U;
            case HdrFormat::Hlg:
                return 1U;
            case HdrFormat::Hdr10:
                return 2U;
            case HdrFormat::Hdr10Plus:
                return 3U;
            case HdrFormat::DolbyVision:
                return 4U;
        }
        return 0U;
    };
    return (rank(next) > rank(cur)) ? next : cur;
}

inline void syncPrimaryAudio(TechInfo& outInfo, const AudioStreamInfo& stream) {
    if (outInfo.audioCodec.empty() || stream.isDefault) {
        if (!stream.codec.empty()) {
            outInfo.audioCodec = stream.codec;
        }
        if (stream.channels > 0U) {
            outInfo.audioChannels = stream.channels;
        }
        if (stream.sampleRateHz > 0U) {
            outInfo.sampleRateHz = stream.sampleRateHz;
        }
    }
}

struct Mp4TrackDraft final {
    std::uint8_t kind{0U}; // 0=unknown, 1=vide, 2=soun, 3=subt
    std::string codec{};
    std::string language{};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
    std::uint32_t displayWidth{0U};
    std::uint32_t displayHeight{0U};
    std::uint64_t defaultDurationNs{0U};
    Stereo3DFormat stereo3D{Stereo3DFormat::None};
    std::uint32_t sampleRateHz{0U};
    std::uint8_t channels{0U};
    std::uint8_t bitDepth{0U};
    HdrFormat hdr{HdrFormat::Sdr};
    bool hasAtmos{false};
};

inline std::string unpackMp4Lang(std::uint16_t packed) {
    const std::uint8_t c0{static_cast<std::uint8_t>((packed >> 10U) & 0x1FU)};
    const std::uint8_t c1{static_cast<std::uint8_t>((packed >> 5U) & 0x1FU)};
    const std::uint8_t c2{static_cast<std::uint8_t>(packed & 0x1FU)};
    if (c0 < 1U || c0 > 26U || c1 < 1U || c1 > 26U || c2 < 1U || c2 > 26U) {
        return {};
    }
    std::string lang{};
    lang.push_back(static_cast<char>(c0 + 0x60U));
    lang.push_back(static_cast<char>(c1 + 0x60U));
    lang.push_back(static_cast<char>(c2 + 0x60U));
    if (lang == "und") {
        return {};
    }
    return lang;
}

struct MkvTrackDraft final {
    std::uint8_t trackType{0U}; // 1=video, 2=audio, 17=subtitle
    std::string codecId{};
    std::string language{"eng"}; // Matroska spec default is "eng".
    std::string languageBcp47{};
    std::string name{};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
    std::uint32_t displayWidth{0U};
    std::uint32_t displayHeight{0U};
    std::uint64_t defaultDurationNs{0U};
    Stereo3DFormat stereo3D{Stereo3DFormat::None};
    std::uint32_t sampleRateHz{0U};
    std::uint8_t channels{1U}; // Matroska spec default for Audio/Channels is 1.
    std::uint8_t bitDepth{0U};
    HdrFormat hdr{HdrFormat::Sdr};
    bool isDefault{true}; // Matroska spec default for FlagDefault is 1.
    bool isForced{false};
    bool isHearingImpaired{false};
    bool hasAudioBlock{false};
    bool hasExplicitLang{false};
};

struct MkvContext final {
    std::uint64_t timestampScale{1000000U};
    double rawDuration{0.0};
    bool hasDuration{false};
};

// Shared low-level readers and container entry points across BuiltinMediaProbe*.cpp TUs.
std::uint16_t readLe16(const std::uint8_t* p) noexcept;
std::uint32_t readLe32(const std::uint8_t* p) noexcept;
std::uint64_t readLe64(const std::uint8_t* p) noexcept;
std::string sanitizeFourCc(const std::uint8_t* p);
bool readEbmlFloat(const std::uint8_t* data, std::size_t len, double& outVal) noexcept;
bool guidEq(const std::uint8_t* p, const std::array<std::uint8_t, 16U>& g) noexcept;
bool hasTsSync(const std::uint8_t* data, std::size_t len, std::size_t offset, std::size_t stride) noexcept;

ProbeError parseMp4Range(const std::uint8_t* data, std::size_t start, std::size_t end, std::size_t depth, Mp4TrackDraft* activeTrack, TechInfo& outInfo);
ProbeError parseEbmlRange(const std::uint8_t* data, std::size_t start, std::size_t end, std::size_t depth, MkvContext& ctx, MkvTrackDraft* activeTrack, TechInfo& outInfo);
ProbeError parseFlacHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo);
ProbeError parseMp3Header(const std::uint8_t* data, std::size_t len, TechInfo& outInfo);
bool tryParseMp4TailMoov(const std::vector<std::uint8_t>& tail, TechInfo& outInfo);
ProbeError parseAviHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo);
ProbeError parseFlvHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo);
ProbeError parseAsfHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo);
ProbeError parseMpegTsHeader(const std::uint8_t* data, std::size_t len, std::size_t syncOffset, std::size_t stride, TechInfo& outInfo);
bool isIso9660OrUdf(const std::uint8_t* data, std::size_t len) noexcept;

} // namespace tfm::media
