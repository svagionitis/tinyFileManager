/// @file BuiltinMediaProbe.cpp
/// @brief Implementation of zero-dependency MP4 (ISO BMFF) and MKV (EBML) header probing.
#include "BuiltinMediaProbe.h"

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
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

std::uint16_t readBe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint32_t>(p[0]) << 8U) |
                                      static_cast<std::uint32_t>(p[1]));
}

std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) |
           (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) |
           static_cast<std::uint32_t>(p[3]);
}

std::uint64_t readBe64(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint64_t>(readBe32(p)) << 32U) |
           static_cast<std::uint64_t>(readBe32(p + 4U));
}

std::uint64_t readBeUint(const std::uint8_t* p, std::size_t len) noexcept {
    std::uint64_t acc{0U};
    for (std::size_t idx{0U}; idx < len; ++idx) {
        acc = (acc << 8U) | static_cast<std::uint64_t>(p[idx]);
    }
    return acc;
}

bool fourCcEq(const std::uint8_t* p, const char code[4]) noexcept {
    return (p[0] == static_cast<std::uint8_t>(code[0])) &&
           (p[1] == static_cast<std::uint8_t>(code[1])) &&
           (p[2] == static_cast<std::uint8_t>(code[2])) &&
           (p[3] == static_cast<std::uint8_t>(code[3]));
}

std::string sanitizeAsciiText(const std::uint8_t* data, std::size_t len, std::size_t maxLen) {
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

std::string normalizeLangTag(const std::uint8_t* data, std::size_t len) {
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

bool containsWordAscii(std::string_view haystack, std::string_view needle) noexcept {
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

HdrFormat mergeHdr(HdrFormat cur, HdrFormat next) noexcept {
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

void syncPrimaryAudio(TechInfo& outInfo, const AudioStreamInfo& stream) {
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

std::string unpackMp4Lang(std::uint16_t packed) {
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

void parseMp4VideoChildren(const std::uint8_t* data,
                           std::size_t start,
                           std::size_t end,
                           Mp4TrackDraft& track) {
    std::size_t pos{start};
    std::size_t boxes{0U};
    while (pos + 8U <= end && boxes < 32U) {
        const std::uint32_t rawSize{readBe32(data + pos)};
        if (rawSize < 8U || rawSize > static_cast<std::uint32_t>(end - pos)) {
            break;
        }
        const std::uint8_t* const t{data + pos + 4U};
        const std::size_t pStart{pos + 8U};
        const std::size_t pLen{static_cast<std::size_t>(rawSize) - 8U};

        if (fourCcEq(t, "dvcC") || fourCcEq(t, "dvvC") || fourCcEq(t, "dvwC")) {
            track.hdr = mergeHdr(track.hdr, HdrFormat::DolbyVision);
        } else if (fourCcEq(t, "colr") && pLen >= 10U && fourCcEq(data + pStart, "nclx")) {
            const std::uint16_t transfer{readBe16(data + pStart + 6U)};
            if (transfer == 16U) {
                track.hdr = mergeHdr(track.hdr, HdrFormat::Hdr10);
            } else if (transfer == 18U) {
                track.hdr = mergeHdr(track.hdr, HdrFormat::Hlg);
            }
        } else if (fourCcEq(t, "hvcC") && pLen >= 18U) {
            const std::uint8_t bd{static_cast<std::uint8_t>((data[pStart + 17U] & 0x07U) + 8U)};
            if (bd == 8U || bd == 10U || bd == 12U) {
                track.bitDepth = bd;
            }
        } else if (fourCcEq(t, "av1C") && pLen >= 4U) {
            const bool highBd{(data[pStart + 2U] & 0x40U) != 0U};
            const bool twelve{(data[pStart + 2U] & 0x20U) != 0U};
            track.bitDepth = highBd ? (twelve ? 12U : 10U) : 8U;
        } else if (fourCcEq(t, "vpcC") && pLen >= 8U) {
            const std::uint8_t bd{static_cast<std::uint8_t>((data[pStart + 6U] >> 4U) & 0x0FU)};
            if (bd == 8U || bd == 10U || bd == 12U) {
                track.bitDepth = bd;
            }
        }

        pos += static_cast<std::size_t>(rawSize);
        ++boxes;
    }
}

void parseMp4AudioChildren(const std::uint8_t* data,
                           std::size_t start,
                           std::size_t end,
                           Mp4TrackDraft& track) {
    std::size_t pos{start};
    std::size_t boxes{0U};
    while (pos + 8U <= end && boxes < 16U) {
        const std::uint32_t rawSize{readBe32(data + pos)};
        if (rawSize < 8U || rawSize > static_cast<std::uint32_t>(end - pos)) {
            break;
        }
        const std::uint8_t* const t{data + pos + 4U};
        const std::size_t pStart{pos + 8U};
        const std::size_t pLen{static_cast<std::size_t>(rawSize) - 8U};

        // dec3: E-AC-3 specific box. Byte 3 bits [3:1] acmod, bit 0 lfeon; trailing JOC flag.
        if (fourCcEq(t, "dec3") && pLen >= 5U) {
            static constexpr std::array<std::uint8_t, 8U> kAcmodCh{2U, 1U, 2U, 3U, 3U, 4U, 4U, 5U};
            const std::uint8_t acmod{static_cast<std::uint8_t>((data[pStart + 3U] >> 1U) & 0x07U)};
            const std::uint8_t lfe{static_cast<std::uint8_t>(data[pStart + 3U] & 0x01U)};
            track.channels = static_cast<std::uint8_t>(kAcmodCh[acmod] + lfe);
            if (pLen >= 7U && (data[pStart + 5U] & 0x01U) != 0U) {
                track.hasAtmos = true;
            }
        } else if (fourCcEq(t, "dac3") && pLen >= 3U) {
            static constexpr std::array<std::uint8_t, 8U> kAcmodCh{2U, 1U, 2U, 3U, 3U, 4U, 4U, 5U};
            const std::uint8_t acmod{static_cast<std::uint8_t>((data[pStart + 1U] >> 3U) & 0x07U)};
            const std::uint8_t lfe{static_cast<std::uint8_t>((data[pStart + 1U] >> 2U) & 0x01U)};
            track.channels = static_cast<std::uint8_t>(kAcmodCh[acmod] + lfe);
        }

        pos += static_cast<std::size_t>(rawSize);
        ++boxes;
    }
}

void parseMp4Stsd(const std::uint8_t* data,
                  std::size_t payloadStart,
                  std::size_t payloadLen,
                  Mp4TrackDraft& track) {
    if (payloadLen < 16U) {
        return;
    }
    const std::uint32_t entryCount{readBe32(data + payloadStart + 4U)};
    const std::uint32_t capped{(entryCount > 8U) ? 8U : entryCount};
    std::size_t pos{payloadStart + 8U};
    const std::size_t end{payloadStart + payloadLen};

    for (std::uint32_t i{0U}; i < capped && pos + 8U <= end; ++i) {
        const std::uint32_t entrySize{readBe32(data + pos)};
        if (entrySize < 8U || entrySize > static_cast<std::uint32_t>(end - pos)) {
            break;
        }
        const std::uint8_t* const fcc{data + pos + 4U};
        const std::size_t entryEnd{pos + static_cast<std::size_t>(entrySize)};
        const std::string codecStr{sanitizeAsciiText(fcc, 4U, 4U)};

        if (track.codec.empty()) {
            track.codec = codecStr;
        }

        if (track.kind == 1U && entrySize >= 86U) {
            // VisualSampleEntry: width at +32, height at +34, child boxes start at +86.
            const std::uint16_t w{readBe16(data + pos + 32U)};
            const std::uint16_t h{readBe16(data + pos + 34U)};
            if (track.width == 0U && w > 0U && h > 0U) {
                track.width = w;
                track.height = h;
            }
            parseMp4VideoChildren(data, pos + 86U, entryEnd, track);
        } else if (track.kind == 2U && entrySize >= 36U) {
            // AudioSampleEntry: channelcount at +24 (be16), samplerate at +32 (16.16 fixed).
            const std::uint16_t ch{readBe16(data + pos + 24U)};
            const std::uint32_t sr{readBe32(data + pos + 32U) >> 16U};
            if (ch > 0U && ch <= 16U) {
                track.channels = static_cast<std::uint8_t>(ch);
            }
            if (sr > 0U) {
                track.sampleRateHz = sr;
            }
            parseMp4AudioChildren(data, pos + 36U, entryEnd, track);
        }

        pos = entryEnd;
    }
}

void commitMp4Track(const Mp4TrackDraft& track, TechInfo& outInfo) {
    if (track.kind == 1U || (track.kind == 0U && track.width > 0U && track.height > 0U)) {
        if (outInfo.width == 0U && track.width > 0U && track.height > 0U) {
            outInfo.width = track.width;
            outInfo.height = track.height;
        }
        if (outInfo.videoCodec.empty() && !track.codec.empty()) {
            outInfo.videoCodec = track.codec;
        }
        if (track.bitDepth > outInfo.videoBitDepth) {
            outInfo.videoBitDepth = track.bitDepth;
        }
        outInfo.hdrFormat = mergeHdr(outInfo.hdrFormat, track.hdr);
        if (outInfo.frameRateFps <= 0.0 && track.defaultDurationNs > 0U) {
            outInfo.frameRateFps = 1000000000.0 / static_cast<double>(track.defaultDurationNs);
        }
        if (outInfo.aspectRatio <= 0.0 && track.displayWidth > 0U && track.displayHeight > 0U) {
            outInfo.aspectRatio =
                static_cast<double>(track.displayWidth) / static_cast<double>(track.displayHeight);
        }
        if (outInfo.stereo3D == Stereo3DFormat::None && track.stereo3D != Stereo3DFormat::None) {
            outInfo.stereo3D = track.stereo3D;
        }
        return;
    }

    if (track.kind == 2U && outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
        AudioStreamInfo a{};
        a.codec = track.codec;
        a.language = track.language;
        a.channels = track.channels;
        a.sampleRateHz = track.sampleRateHz;
        a.isDefault = outInfo.audioStreams.empty();
        a.hasAtmos = track.hasAtmos;
        syncPrimaryAudio(outInfo, a);
        outInfo.audioStreams.push_back(std::move(a));
        return;
    }

    if (track.kind == 3U && outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
        SubtitleStreamInfo s{};
        s.codec = track.codec;
        s.language = track.language;
        outInfo.subtitleStreams.push_back(std::move(s));
    }
}

ProbeError parseMp4Range(const std::uint8_t* data,
                         std::size_t start,
                         std::size_t end,
                         std::size_t depth,
                         Mp4TrackDraft* activeTrack,
                         TechInfo& outInfo) {
    // Internal recursion depth bound inside the recursive parser.
    if (depth > BuiltinMediaProbe::kMaxBoxDepth) {
        return ProbeError::DepthLimitExceeded;
    }

    std::size_t pos{start};
    while (pos < end) {
        if ((end - pos) < 8U) {
            return ProbeError::MalformedContainer;
        }

        const std::uint32_t rawSize{readBe32(data + pos)};
        const std::uint8_t* const typePtr{data + pos + 4U};

        std::uint64_t boxSize{rawSize};
        std::size_t headerLen{8U};
        if (rawSize == 1U) {
            if ((end - pos) < 16U) {
                return ProbeError::MalformedContainer;
            }
            boxSize = readBe64(data + pos + 8U);
            headerLen = 16U;
        }

        if (boxSize < headerLen || boxSize > static_cast<std::uint64_t>(end - pos)) {
            return ProbeError::MalformedContainer;
        }

        const std::size_t payloadStart{pos + headerLen};
        const std::size_t payloadLen{static_cast<std::size_t>(boxSize) - headerLen};
        const std::size_t boxEnd{pos + static_cast<std::size_t>(boxSize)};

        if (fourCcEq(typePtr, "trak")) {
            Mp4TrackDraft track{};
            const ProbeError subErr{
                parseMp4Range(data, payloadStart, boxEnd, depth + 1U, &track, outInfo)};
            if (subErr != ProbeError::Ok) {
                return subErr;
            }
            commitMp4Track(track, outInfo);
        } else if (fourCcEq(typePtr, "moov") || fourCcEq(typePtr, "mdia") ||
                   fourCcEq(typePtr, "minf") || fourCcEq(typePtr, "stbl")) {
            const ProbeError subErr{
                parseMp4Range(data, payloadStart, boxEnd, depth + 1U, activeTrack, outInfo)};
            if (subErr != ProbeError::Ok) {
                return subErr;
            }
        } else if (fourCcEq(typePtr, "mvhd")) {
            if (payloadLen >= 20U && data[payloadStart] == 0U) {
                const std::uint32_t timescale{readBe32(data + payloadStart + 12U)};
                const std::uint32_t duration{readBe32(data + payloadStart + 16U)};
                if (timescale > 0U) {
                    outInfo.durationMs = (static_cast<std::uint64_t>(duration) * 1000U) / timescale;
                }
            } else if (payloadLen >= 32U && data[payloadStart] == 1U) {
                const std::uint32_t timescale{readBe32(data + payloadStart + 20U)};
                const std::uint64_t duration{readBe64(data + payloadStart + 24U)};
                if (timescale > 0U) {
                    outInfo.durationMs = (duration / timescale) * 1000U;
                }
            }
        } else if (fourCcEq(typePtr, "tkhd")) {
            std::size_t wOff{0U};
            if (payloadLen >= 84U && data[payloadStart] == 0U) {
                wOff = 76U;
            } else if (payloadLen >= 96U && data[payloadStart] == 1U) {
                wOff = 88U;
            }
            if (wOff > 0U) {
                const std::uint32_t w{readBe32(data + payloadStart + wOff) >> 16U};
                const std::uint32_t h{readBe32(data + payloadStart + wOff + 4U) >> 16U};
                if (w > 0U && h > 0U) {
                    if (activeTrack != nullptr) {
                        activeTrack->width = w;
                        activeTrack->height = h;
                    } else {
                        outInfo.width = w;
                        outInfo.height = h;
                    }
                }
            }
        } else if (fourCcEq(typePtr, "mdhd") && activeTrack != nullptr) {
            if (payloadLen >= 22U && data[payloadStart] == 0U) {
                activeTrack->language = unpackMp4Lang(readBe16(data + payloadStart + 20U));
            } else if (payloadLen >= 34U && data[payloadStart] == 1U) {
                activeTrack->language = unpackMp4Lang(readBe16(data + payloadStart + 32U));
            }
        } else if (fourCcEq(typePtr, "hdlr") && activeTrack != nullptr && payloadLen >= 12U) {
            const std::uint8_t* const h{data + payloadStart + 8U};
            if (fourCcEq(h, "vide")) {
                activeTrack->kind = 1U;
            } else if (fourCcEq(h, "soun")) {
                activeTrack->kind = 2U;
            } else if (fourCcEq(h, "subt") || fourCcEq(h, "sbtl") || fourCcEq(h, "text")) {
                activeTrack->kind = 3U;
            }
        } else if (fourCcEq(typePtr, "stsd") && activeTrack != nullptr) {
            parseMp4Stsd(data, payloadStart, payloadLen, *activeTrack);
        }

        pos = boxEnd;
    }

    return ProbeError::Ok;
}

bool readEbmlVint(const std::uint8_t* data,
                  std::size_t pos,
                  std::size_t end,
                  bool keepMarker,
                  std::uint64_t& outValue,
                  std::size_t& outLen,
                  bool& outUnknown) noexcept {
    outUnknown = false;
    if (pos >= end) {
        return false;
    }

    const std::uint8_t first{data[pos]};
    if (first == 0U) {
        return false;
    }

    std::size_t len{1U};
    std::uint8_t mask{0x80U};
    while (len <= 8U && (first & mask) == 0U) {
        mask = static_cast<std::uint8_t>(mask >> 1U);
        ++len;
    }
    if (len > 8U || (end - pos) < len) {
        return false;
    }

    const std::uint64_t maskedFirst{
        static_cast<std::uint64_t>(first & static_cast<std::uint8_t>(mask - 1U))};
    std::uint64_t rawPayload{maskedFirst};
    std::uint64_t val{keepMarker ? static_cast<std::uint64_t>(first) : maskedFirst};
    for (std::size_t idx{1U}; idx < len; ++idx) {
        val = (val << 8U) | static_cast<std::uint64_t>(data[pos + idx]);
        rawPayload = (rawPayload << 8U) | static_cast<std::uint64_t>(data[pos + idx]);
    }

    if (!keepMarker) {
        const std::uint64_t allOnes{(1ULL << (7U * len)) - 1ULL};
        outUnknown = (rawPayload == allOnes);
    }

    outValue = val;
    outLen = len;
    return true;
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

void commitMkvTrack(const MkvTrackDraft& track, TechInfo& outInfo) {
    std::uint8_t effectiveType{track.trackType};
    if (effectiveType == 0U) {
        if (track.codecId.rfind("V_", 0U) == 0U) {
            effectiveType = 1U;
        } else if (track.codecId.rfind("A_", 0U) == 0U) {
            effectiveType = 2U;
        } else if (track.codecId.rfind("S_", 0U) == 0U) {
            effectiveType = 17U;
        }
    }

    const std::string& chosenLang{
        !track.languageBcp47.empty()
            ? track.languageBcp47
            : (track.hasExplicitLang ? track.language : std::string{"eng"})};

    if (effectiveType == 1U) {
        if (outInfo.width == 0U && track.width > 0U && track.height > 0U) {
            outInfo.width = track.width;
            outInfo.height = track.height;
        }
        if (outInfo.videoCodec.empty() && !track.codecId.empty()) {
            outInfo.videoCodec = track.codecId;
        }
        if (track.bitDepth > outInfo.videoBitDepth) {
            outInfo.videoBitDepth = track.bitDepth;
        }
        outInfo.hdrFormat = mergeHdr(outInfo.hdrFormat, track.hdr);
        if (outInfo.frameRateFps <= 0.0 && track.defaultDurationNs > 0U) {
            outInfo.frameRateFps = 1000000000.0 / static_cast<double>(track.defaultDurationNs);
        }
        if (outInfo.aspectRatio <= 0.0 && track.displayWidth > 0U && track.displayHeight > 0U) {
            outInfo.aspectRatio =
                static_cast<double>(track.displayWidth) / static_cast<double>(track.displayHeight);
        }
        if (outInfo.stereo3D == Stereo3DFormat::None && track.stereo3D != Stereo3DFormat::None) {
            outInfo.stereo3D = track.stereo3D;
        }
        return;
    }

    if (effectiveType == 2U && outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
        AudioStreamInfo a{};
        a.codec = track.codecId;
        a.language = chosenLang;
        a.title = track.name;
        a.channels = track.hasAudioBlock ? track.channels : 0U;
        a.sampleRateHz = track.sampleRateHz;
        a.isDefault = track.isDefault;
        a.isForced = track.isForced;
        a.hasAtmos = containsWordAscii(track.name, "atmos");
        syncPrimaryAudio(outInfo, a);
        outInfo.audioStreams.push_back(std::move(a));
        return;
    }

    if (effectiveType == 17U &&
        outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
        SubtitleStreamInfo s{};
        s.codec = track.codecId;
        s.language = chosenLang;
        s.title = track.name;
        s.isDefault = track.isDefault;
        s.isForced = track.isForced;
        s.isHearingImpaired = track.isHearingImpaired ||
                              containsWordAscii(track.name, "sdh") ||
                              containsWordAscii(track.name, "cc") ||
                              containsWordAscii(track.name, "hi");
        outInfo.subtitleStreams.push_back(std::move(s));
    }
}

bool readEbmlFloat(const std::uint8_t* data, std::size_t len, double& outVal) noexcept {
    if (len == 4U) {
        const std::uint32_t bits{readBe32(data)};
        float fval{0.0F};
        std::memcpy(&fval, &bits, sizeof(fval));
        if (std::isfinite(fval) && fval >= 0.0F) {
            outVal = static_cast<double>(fval);
            return true;
        }
        return false;
    }
    if (len == 8U) {
        const std::uint64_t bits{readBe64(data)};
        double dval{0.0};
        std::memcpy(&dval, &bits, sizeof(dval));
        if (std::isfinite(dval) && dval >= 0.0) {
            outVal = dval;
            return true;
        }
    }
    return false;
}

ProbeError parseEbmlRange(const std::uint8_t* data,
                          std::size_t start,
                          std::size_t end,
                          std::size_t depth,
                          MkvContext& ctx,
                          MkvTrackDraft* activeTrack,
                          TechInfo& outInfo) {
    if (depth > BuiltinMediaProbe::kMaxBoxDepth) {
        return ProbeError::DepthLimitExceeded;
    }

    std::size_t pos{start};
    while (pos < end) {
        std::uint64_t elemId{0U};
        std::size_t idLen{0U};
        bool idUnknown{false};
        if (!readEbmlVint(data, pos, end, true, elemId, idLen, idUnknown)) {
            return ProbeError::MalformedContainer;
        }
        pos += idLen;

        std::uint64_t elemSize{0U};
        std::size_t sizeLen{0U};
        bool sizeUnknown{false};
        if (!readEbmlVint(data, pos, end, false, elemSize, sizeLen, sizeUnknown)) {
            return ProbeError::MalformedContainer;
        }
        pos += sizeLen;

        std::size_t payloadLen{0U};
        if (sizeUnknown && elemId == 0x18538067ULL) {
            // Streaming MKV files encode Segment with unknown size; clamp to buffer end.
            payloadLen = end - pos;
        } else if (sizeUnknown || elemSize > static_cast<std::uint64_t>(end - pos)) {
            return ProbeError::MalformedContainer;
        } else {
            payloadLen = static_cast<std::size_t>(elemSize);
        }
        const std::size_t payloadEnd{pos + payloadLen};

        if (elemId == 0xAEULL) {
            MkvTrackDraft draft{};
            const ProbeError subErr{
                parseEbmlRange(data, pos, payloadEnd, depth + 1U, ctx, &draft, outInfo)};
            if (subErr != ProbeError::Ok) {
                return subErr;
            }
            commitMkvTrack(draft, outInfo);
        } else if (elemId == 0xE1ULL && activeTrack != nullptr) {
            activeTrack->hasAudioBlock = true;
            const ProbeError subErr{
                parseEbmlRange(data, pos, payloadEnd, depth + 1U, ctx, activeTrack, outInfo)};
            if (subErr != ProbeError::Ok) {
                return subErr;
            }
        } else if (elemId == 0x18538067ULL || elemId == 0x1549A966ULL ||
                   elemId == 0x1654AE6BULL || elemId == 0xE0ULL ||
                   elemId == 0x55B0ULL || elemId == 0x41E4ULL) {
            const ProbeError subErr{
                parseEbmlRange(data, pos, payloadEnd, depth + 1U, ctx, activeTrack, outInfo)};
            if (subErr != ProbeError::Ok) {
                return subErr;
            }
        } else if (elemId == 0x2AD7B1ULL && payloadLen >= 1U && payloadLen <= 8U) {
            ctx.timestampScale = readBeUint(data + pos, payloadLen);
        } else if (elemId == 0x4489ULL && (payloadLen == 4U || payloadLen == 8U)) {
            double durVal{0.0};
            if (readEbmlFloat(data + pos, payloadLen, durVal)) {
                ctx.rawDuration = durVal;
                ctx.hasDuration = true;
            }
        } else if (activeTrack != nullptr) {
            if (elemId == 0x83ULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->trackType = static_cast<std::uint8_t>(readBeUint(data + pos, payloadLen));
            } else if (elemId == 0x86ULL && payloadLen > 0U && payloadLen <= 64U) {
                activeTrack->codecId = sanitizeAsciiText(data + pos, payloadLen, 64U);
            } else if (elemId == 0x22B59CULL && payloadLen > 0U && payloadLen <= 32U) {
                activeTrack->language = normalizeLangTag(data + pos, payloadLen);
                activeTrack->hasExplicitLang = true;
            } else if (elemId == 0x22B59DULL && payloadLen > 0U && payloadLen <= 32U) {
                activeTrack->languageBcp47 = normalizeLangTag(data + pos, payloadLen);
            } else if (elemId == 0x536EULL && payloadLen > 0U) {
                activeTrack->name = sanitizeAsciiText(
                    data + pos, payloadLen, BuiltinMediaProbe::kMaxTrackNameLen);
            } else if (elemId == 0x88ULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->isDefault = (readBeUint(data + pos, payloadLen) != 0U);
            } else if (elemId == 0x55AAULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->isForced = (readBeUint(data + pos, payloadLen) != 0U);
            } else if (elemId == 0x55ABULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->isHearingImpaired = (readBeUint(data + pos, payloadLen) != 0U);
            } else if (elemId == 0xB0ULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->width = static_cast<std::uint32_t>(readBeUint(data + pos, payloadLen));
            } else if (elemId == 0xBAULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->height = static_cast<std::uint32_t>(readBeUint(data + pos, payloadLen));
            } else if (elemId == 0x55B2ULL && payloadLen >= 1U && payloadLen <= 4U) {
                const std::uint64_t bd{readBeUint(data + pos, payloadLen)};
                if (bd >= 8U && bd <= 16U) {
                    activeTrack->bitDepth = static_cast<std::uint8_t>(bd);
                }
            } else if (elemId == 0x55BAULL && payloadLen >= 1U && payloadLen <= 4U) {
                const std::uint64_t xfer{readBeUint(data + pos, payloadLen)};
                if (xfer == 16U) {
                    activeTrack->hdr = mergeHdr(activeTrack->hdr, HdrFormat::Hdr10);
                } else if (xfer == 18U) {
                    activeTrack->hdr = mergeHdr(activeTrack->hdr, HdrFormat::Hlg);
                }
            } else if (elemId == 0x41E7ULL && payloadLen >= 1U && payloadLen <= 4U) {
                const std::uint64_t addType{readBeUint(data + pos, payloadLen)};
                if (addType == 0x64766343ULL || addType == 0x64767643ULL) {
                    activeTrack->hdr = mergeHdr(activeTrack->hdr, HdrFormat::DolbyVision);
                }
            } else if (elemId == 0x23E383ULL && payloadLen >= 1U && payloadLen <= 8U) {
                activeTrack->defaultDurationNs = readBeUint(data + pos, payloadLen);
            } else if (elemId == 0x54B0ULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->displayWidth = static_cast<std::uint32_t>(readBeUint(data + pos, payloadLen));
            } else if (elemId == 0x54BAULL && payloadLen >= 1U && payloadLen <= 4U) {
                activeTrack->displayHeight = static_cast<std::uint32_t>(readBeUint(data + pos, payloadLen));
            } else if (elemId == 0x53B8ULL && payloadLen >= 1U && payloadLen <= 2U) {
                const std::uint64_t sm{readBeUint(data + pos, payloadLen)};
                if (sm == 1U || sm == 11U) {
                    activeTrack->stereo3D = Stereo3DFormat::Sbs;
                } else if (sm == 2U || sm == 3U) {
                    activeTrack->stereo3D = Stereo3DFormat::Tab;
                } else if (sm == 13U || sm == 14U) {
                    activeTrack->stereo3D = Stereo3DFormat::FrameSequential;
                } else if (sm == 6U || sm == 7U) {
                    activeTrack->stereo3D = Stereo3DFormat::Anaglyph;
                }
            } else if (elemId == 0x9FULL && payloadLen >= 1U && payloadLen <= 4U) {
                const std::uint64_t ch{readBeUint(data + pos, payloadLen)};
                if (ch > 0U && ch <= 16U) {
                    activeTrack->channels = static_cast<std::uint8_t>(ch);
                }
            } else if (elemId == 0xB5ULL && (payloadLen == 4U || payloadLen == 8U)) {
                double srVal{0.0};
                if (readEbmlFloat(data + pos, payloadLen, srVal) && srVal <= 384000.0) {
                    activeTrack->sampleRateHz = static_cast<std::uint32_t>(srVal);
                }
            }
        }

        pos = payloadEnd;
    }

    return ProbeError::Ok;
}

ProbeError parseFlacHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    // 4-byte "fLaC" + 4-byte block header + 34-byte STREAMINFO minimum.
    if (len < 42U) {
        return ProbeError::MalformedContainer;
    }

    const std::uint8_t blockType{static_cast<std::uint8_t>(data[4] & 0x7FU)};
    const std::uint32_t blockLen{
        (static_cast<std::uint32_t>(data[5]) << 16U) |
        (static_cast<std::uint32_t>(data[6]) << 8U) |
        static_cast<std::uint32_t>(data[7])};
    if (blockType != 0U || blockLen < 34U || (len - 8U) < blockLen) {
        return ProbeError::MalformedContainer;
    }

    const std::uint8_t* const si{data + 8U};
    const std::uint32_t sampleRate{
        (static_cast<std::uint32_t>(si[10]) << 12U) |
        (static_cast<std::uint32_t>(si[11]) << 4U) |
        (static_cast<std::uint32_t>(si[12]) >> 4U)};
    const std::uint8_t channels{static_cast<std::uint8_t>(((si[12] >> 1U) & 0x07U) + 1U)};
    const std::uint64_t totalSamples{
        (static_cast<std::uint64_t>(si[13] & 0x0FU) << 32U) |
        static_cast<std::uint64_t>(readBe32(si + 14U))};

    if (sampleRate == 0U) {
        return ProbeError::MalformedContainer;
    }

    outInfo.container = "flac";
    outInfo.audioCodec = "flac";
    outInfo.sampleRateHz = sampleRate;
    outInfo.audioChannels = channels;
    outInfo.durationMs = (totalSamples * 1000ULL) / static_cast<std::uint64_t>(sampleRate);

    AudioStreamInfo a{};
    a.codec = "flac";
    a.sampleRateHz = sampleRate;
    a.channels = channels;
    a.isDefault = true;
    outInfo.audioStreams.push_back(std::move(a));
    return ProbeError::Ok;
}

ProbeError parseMp3Header(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    std::size_t frameOff{0U};
    if (len >= 3U && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
        if (len < 10U) {
            return ProbeError::MalformedContainer;
        }
        // Validate synchsafe 7-bit size bytes (MSB must be 0).
        if ((data[6] & 0x80U) != 0U || (data[7] & 0x80U) != 0U ||
            (data[8] & 0x80U) != 0U || (data[9] & 0x80U) != 0U) {
            return ProbeError::MalformedContainer;
        }
        const std::uint32_t tagSize{
            (static_cast<std::uint32_t>(data[6]) << 21U) |
            (static_cast<std::uint32_t>(data[7]) << 14U) |
            (static_cast<std::uint32_t>(data[8]) << 7U) |
            static_cast<std::uint32_t>(data[9])};
        if (tagSize > (len - 10U)) {
            return ProbeError::MalformedContainer;
        }
        frameOff = 10U + static_cast<std::size_t>(tagSize);
    }

    outInfo.container = "mp3";
    outInfo.audioCodec = "mp3";

    if ((len - frameOff) < 4U) {
        return ProbeError::Ok;
    }

    const std::uint8_t* const hdr{data + frameOff};
    if (hdr[0] != 0xFFU || (hdr[1] & 0xE0U) != 0xE0U) {
        return ProbeError::Ok;
    }

    const std::uint8_t versionBits{static_cast<std::uint8_t>((hdr[1] >> 3U) & 0x03U)};
    const std::uint8_t layerBits{static_cast<std::uint8_t>((hdr[1] >> 1U) & 0x03U)};
    const std::size_t brIdx{static_cast<std::size_t>((hdr[2] >> 4U) & 0x0FU)};
    const std::size_t srIdx{static_cast<std::size_t>((hdr[2] >> 2U) & 0x03U)};

    // Reject reserved/invalid MPEG frame header fields when no ID3 tag was present.
    if ((frameOff == 0U) &&
        ((versionBits == 1U) || (layerBits == 0U) || (brIdx == 15U) || (srIdx == 3U))) {
        outInfo = TechInfo{};
        return ProbeError::MalformedContainer;
    }

    if (versionBits == 3U && layerBits == 1U) {
        static constexpr std::array<std::uint32_t, 16U> kBitrates{
            0U, 32U, 40U, 48U, 56U, 64U, 80U, 96U,
            112U, 128U, 160U, 192U, 224U, 256U, 320U, 0U
        };
        static constexpr std::array<std::uint32_t, 4U> kSampleRates{
            44100U, 48000U, 32000U, 0U
        };
        const std::uint8_t chanMode{static_cast<std::uint8_t>((hdr[3] >> 6U) & 0x03U)};
        outInfo.bitrateKbps = kBitrates[brIdx];
        outInfo.sampleRateHz = kSampleRates[srIdx];
        outInfo.audioChannels = (chanMode == 3U) ? 1U : 2U;

        AudioStreamInfo a{};
        a.codec = "mp3";
        a.bitrateKbps = outInfo.bitrateKbps;
        a.sampleRateHz = outInfo.sampleRateHz;
        a.channels = outInfo.audioChannels;
        a.isDefault = true;
        outInfo.audioStreams.push_back(std::move(a));
    }
    return ProbeError::Ok;
}

bool tryParseMp4TailMoov(const std::vector<std::uint8_t>& tail, TechInfo& outInfo) {
    if (tail.size() < 16U) {
        return false;
    }
    // Scan for a valid top-level "moov" box header inside the bounded tail chunk.
    for (std::size_t i{0U}; i + 8U <= tail.size(); ++i) {
        if (fourCcEq(tail.data() + i + 4U, "moov")) {
            const std::uint32_t boxSize{readBe32(tail.data() + i)};
            if (boxSize >= 8U && static_cast<std::size_t>(boxSize) <= (tail.size() - i)) {
                TechInfo candidate{outInfo};
                if (parseMp4Range(tail.data(), i, i + static_cast<std::size_t>(boxSize),
                                  1U, nullptr, candidate) == ProbeError::Ok) {
                    outInfo = std::move(candidate);
                    return true;
                }
            }
        }
    }
    return false;
}

std::uint16_t readLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(p[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8U));
}

std::uint32_t readLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) |
           (static_cast<std::uint32_t>(p[3]) << 24U);
}

std::uint64_t readLe64(const std::uint8_t* p) noexcept {
    return static_cast<std::uint64_t>(readLe32(p)) |
           (static_cast<std::uint64_t>(readLe32(p + 4U)) << 32U);
}

std::string sanitizeFourCc(const std::uint8_t* p) {
    std::string out{};
    out.reserve(4U);
    for (std::size_t i{0U}; i < 4U; ++i) {
        const std::uint8_t b{p[i]};
        if (b >= 0x20U && b <= 0x7EU) {
            out.push_back(static_cast<char>(b));
        }
    }
    return out;
}

ProbeError parseAviHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    if (len < 12U || !fourCcEq(data, "RIFF") || !fourCcEq(data + 8U, "AVI ")) {
        return ProbeError::MalformedContainer;
    }
    outInfo.container = "avi";

    std::size_t pos{12U};
    std::string lastStreamType{};
    while (pos + 8U <= len) {
        const std::uint8_t* const hdr{data + pos};
        const std::uint32_t chunkSize{readLe32(hdr + 4U)};
        if (fourCcEq(hdr, "LIST")) {
            if (pos + 12U > len) {
                break;
            }
            pos += 12U;
            continue;
        }
        const std::size_t payloadStart{pos + 8U};
        if (chunkSize > (len - payloadStart)) {
            break;
        }
        if (fourCcEq(hdr, "avih") && chunkSize >= 40U) {
            const std::uint8_t* const avih{data + payloadStart};
            const std::uint32_t usPerFrame{readLe32(avih)};
            const std::uint32_t maxBps{readLe32(avih + 4U)};
            const std::uint32_t totalFrames{readLe32(avih + 16U)};
            outInfo.width = readLe32(avih + 32U);
            outInfo.height = readLe32(avih + 36U);
            if (usPerFrame > 0U) {
                outInfo.frameRateFps = 1000000.0 / static_cast<double>(usPerFrame);
                if (totalFrames > 0U) {
                    outInfo.durationMs =
                        (static_cast<std::uint64_t>(totalFrames) * static_cast<std::uint64_t>(usPerFrame)) / 1000ULL;
                }
            }
            if (maxBps > 0U) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(maxBps) * 8ULL) / 1000ULL);
            }
        } else if (fourCcEq(hdr, "strh") && chunkSize >= 8U) {
            const std::uint8_t* const strh{data + payloadStart};
            lastStreamType = sanitizeFourCc(strh);
            const std::string handler{sanitizeFourCc(strh + 4U)};
            if (lastStreamType == "vids" && outInfo.videoCodec.empty() && !handler.empty()) {
                outInfo.videoCodec = handler;
            }
        } else if (fourCcEq(hdr, "strf")) {
            const std::uint8_t* const strf{data + payloadStart};
            if (lastStreamType == "vids" && chunkSize >= 20U) {
                const std::string comp{sanitizeFourCc(strf + 16U)};
                if (!comp.empty()) {
                    outInfo.videoCodec = comp;
                }
            } else if (lastStreamType == "auds" && chunkSize >= 14U &&
                       outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
                const std::uint16_t fmtTag{readLe16(strf)};
                const std::uint16_t channels{readLe16(strf + 2U)};
                const std::uint32_t sampleRate{readLe32(strf + 4U)};
                const std::uint32_t avgBps{readLe32(strf + 8U)};
                AudioStreamInfo a{};
                if (fmtTag == 0x0055U) {
                    a.codec = "mp3";
                } else if (fmtTag == 0x2000U) {
                    a.codec = "ac3";
                } else if (fmtTag == 0x0001U) {
                    a.codec = "pcm";
                } else if (fmtTag == 0x00FFU) {
                    a.codec = "aac";
                } else {
                    a.codec = "audio";
                }
                a.channels = (channels <= 16U) ? static_cast<std::uint8_t>(channels) : 0U;
                a.sampleRateHz = sampleRate;
                a.bitrateKbps = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(avgBps) * 8ULL) / 1000ULL);
                a.isDefault = outInfo.audioStreams.empty();
                syncPrimaryAudio(outInfo, a);
                outInfo.audioStreams.push_back(std::move(a));
            }
        }

        const std::size_t padded{static_cast<std::size_t>(chunkSize) + (chunkSize & 1U)};
        if (padded > (len - payloadStart)) {
            break;
        }
        pos = payloadStart + padded;
    }
    return ProbeError::Ok;
}

ProbeError parseFlvHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    if (len < 13U || data[0] != 'F' || data[1] != 'L' || data[2] != 'V' || data[3] != 0x01U) {
        return ProbeError::MalformedContainer;
    }
    const std::uint32_t dataOffset{readBe32(data + 5U)};
    if (dataOffset < 9U || static_cast<std::size_t>(dataOffset) > len) {
        return ProbeError::MalformedContainer;
    }
    outInfo.container = "flv";

    std::size_t pos{static_cast<std::size_t>(dataOffset) + 4U};
    if (pos + 11U <= len && data[pos] == 18U) {
        const std::uint32_t tagSize{
            (static_cast<std::uint32_t>(data[pos + 1U]) << 16U) |
            (static_cast<std::uint32_t>(data[pos + 2U]) << 8U) |
            static_cast<std::uint32_t>(data[pos + 3U])};
        const std::size_t bodyStart{pos + 11U};
        const std::size_t bodyEnd{
            (tagSize <= (len - bodyStart)) ? (bodyStart + static_cast<std::size_t>(tagSize)) : len};
        std::size_t p{bodyStart};
        if (p + 3U <= bodyEnd && data[p] == 0x02U) {
            const std::uint16_t nameLen{
                static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[p + 1U]) << 8U) | data[p + 2U])};
            p += 3U;
            if (nameLen <= (bodyEnd - p)) {
                p += nameLen;
            }
        }
        if (p < bodyEnd && (data[p] == 0x08U || data[p] == 0x03U)) {
            const bool isEcma{data[p] == 0x08U};
            ++p;
            if (isEcma && (p + 4U <= bodyEnd)) {
                p += 4U;
            }
            double videoKbps{0.0};
            double audioKbps{0.0};
            while (p + 3U <= bodyEnd) {
                const std::uint16_t kLen{
                    static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[p]) << 8U) | data[p + 1U])};
                p += 2U;
                if (kLen == 0U && p < bodyEnd && data[p] == 0x09U) {
                    break;
                }
                if (kLen > (bodyEnd - p)) {
                    break;
                }
                const std::string_view key{reinterpret_cast<const char*>(data + p), kLen};
                p += kLen;
                if (p >= bodyEnd) {
                    break;
                }
                const std::uint8_t vType{data[p++]};
                if (vType == 0x00U && (p + 8U <= bodyEnd)) {
                    double num{0.0};
                    if (readEbmlFloat(data + p, 8U, num)) {
                        if (key == "duration") {
                            outInfo.durationMs = static_cast<std::uint64_t>(num * 1000.0);
                        } else if (key == "width") {
                            outInfo.width = static_cast<std::uint32_t>(num);
                        } else if (key == "height") {
                            outInfo.height = static_cast<std::uint32_t>(num);
                        } else if (key == "framerate") {
                            outInfo.frameRateFps = num;
                        } else if (key == "videodatarate") {
                            videoKbps = num;
                        } else if (key == "audiodatarate") {
                            audioKbps = num;
                            outInfo.bitrateKbps = static_cast<std::uint32_t>(num);
                        } else if (key == "audiosamplerate") {
                            outInfo.sampleRateHz = static_cast<std::uint32_t>(num);
                        } else if (key == "videocodecid") {
                            if (static_cast<int>(num) == 7) {
                                outInfo.videoCodec = "avc1";
                            } else if (static_cast<int>(num) == 12) {
                                outInfo.videoCodec = "hvc1";
                            }
                        } else if (key == "audiocodecid") {
                            if (static_cast<int>(num) == 10) {
                                outInfo.audioCodec = "aac";
                            } else if (static_cast<int>(num) == 2) {
                                outInfo.audioCodec = "mp3";
                            }
                        }
                    }
                    p += 8U;
                } else if (vType == 0x01U && (p + 1U <= bodyEnd)) {
                    const bool bVal{data[p++] != 0U};
                    if (key == "stereo") {
                        outInfo.audioChannels = bVal ? 2U : 1U;
                    }
                } else if (vType == 0x02U && (p + 2U <= bodyEnd)) {
                    const std::uint16_t sLen{
                        static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[p]) << 8U) | data[p + 1U])};
                    p += 2U;
                    if (sLen > (bodyEnd - p)) {
                        break;
                    }
                    p += sLen;
                } else {
                    break;
                }
            }
            const double sumKbps{videoKbps + audioKbps};
            if (sumKbps > 0.0) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(sumKbps);
            }
        }
    }
    return ProbeError::Ok;
}

bool guidEq(const std::uint8_t* p, const std::array<std::uint8_t, 16U>& g) noexcept {
    return std::memcmp(p, g.data(), 16U) == 0;
}

ProbeError parseAsfHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) {
    static constexpr std::array<std::uint8_t, 16U> kFilePropsGuid{
        0xA1U, 0xDCU, 0xABU, 0x8CU, 0x47U, 0xA9U, 0xCFU, 0x11U,
        0x8EU, 0xE4U, 0x00U, 0xC0U, 0x0CU, 0x20U, 0x53U, 0x65U};
    static constexpr std::array<std::uint8_t, 16U> kStreamPropsGuid{
        0x91U, 0x07U, 0xDCU, 0xB7U, 0xB7U, 0xA9U, 0xCFU, 0x11U,
        0x8EU, 0xE6U, 0x00U, 0xC0U, 0x0CU, 0x20U, 0x53U, 0x65U};
    static constexpr std::array<std::uint8_t, 16U> kVideoMediaGuid{
        0xC0U, 0xEFU, 0x19U, 0xBCU, 0x4DU, 0x5BU, 0xCFU, 0x11U,
        0xA8U, 0xFDU, 0x00U, 0x80U, 0x5FU, 0x5CU, 0x44U, 0x2BU};
    static constexpr std::array<std::uint8_t, 16U> kAudioMediaGuid{
        0x40U, 0x9EU, 0x69U, 0xF8U, 0x4DU, 0x5BU, 0xCFU, 0x11U,
        0xA8U, 0xFDU, 0x00U, 0x80U, 0x5FU, 0x5CU, 0x44U, 0x2BU};

    if (len < 30U) {
        return ProbeError::MalformedContainer;
    }
    outInfo.container = "wmv";
    const std::uint64_t hdrSize{readLe64(data + 16U)};
    const std::size_t hdrEnd{(hdrSize <= len) ? static_cast<std::size_t>(hdrSize) : len};
    std::size_t pos{30U};
    while (pos + 24U <= hdrEnd) {
        const std::uint8_t* const obj{data + pos};
        const std::uint64_t objSize{readLe64(obj + 16U)};
        if (objSize < 24U || objSize > static_cast<std::uint64_t>(hdrEnd - pos)) {
            break;
        }
        if (guidEq(obj, kFilePropsGuid) && objSize >= 104U) {
            const std::uint64_t playDur100ns{readLe64(obj + 64U)};
            const std::uint64_t prerollMs{readLe64(obj + 80U)};
            const std::uint32_t maxBitrate{readLe32(obj + 100U)};
            const std::uint64_t totalMs{playDur100ns / 10000ULL};
            outInfo.durationMs = (totalMs > prerollMs) ? (totalMs - prerollMs) : totalMs;
            outInfo.overallBitrateKbps = maxBitrate / 1000U;
        } else if (guidEq(obj, kStreamPropsGuid) && objSize >= 78U) {
            const std::uint8_t* const typeData{obj + 78U};
            const std::size_t typeLen{static_cast<std::size_t>(objSize - 78U)};
            if (guidEq(obj + 24U, kVideoMediaGuid) && typeLen >= 31U) {
                outInfo.width = readLe32(typeData);
                outInfo.height = readLe32(typeData + 4U);
                const std::string comp{sanitizeFourCc(typeData + 27U)};
                outInfo.videoCodec = comp.empty() ? std::string{"wmv"} : comp;
            } else if (guidEq(obj + 24U, kAudioMediaGuid) && typeLen >= 14U &&
                       outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
                AudioStreamInfo a{};
                a.codec = "wma";
                const std::uint16_t ch{readLe16(typeData + 2U)};
                a.channels = (ch <= 16U) ? static_cast<std::uint8_t>(ch) : 0U;
                a.sampleRateHz = readLe32(typeData + 4U);
                a.bitrateKbps = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(readLe32(typeData + 8U)) * 8ULL) / 1000ULL);
                a.isDefault = outInfo.audioStreams.empty();
                syncPrimaryAudio(outInfo, a);
                outInfo.audioStreams.push_back(std::move(a));
            }
        }
        pos += static_cast<std::size_t>(objSize);
    }
    return ProbeError::Ok;
}

bool hasTsSync(const std::uint8_t* data, std::size_t len, std::size_t offset, std::size_t stride) noexcept {
    if (len < offset + (stride * 2U) + 1U) {
        return false;
    }
    return (data[offset] == 0x47U) && (data[offset + stride] == 0x47U) &&
           (data[offset + (stride * 2U)] == 0x47U);
}

ProbeError parseMpegTsHeader(const std::uint8_t* data, std::size_t len,
                             std::size_t syncOffset, std::size_t stride, TechInfo& outInfo) {
    outInfo.container = (stride == 192U) ? "m2ts" : "ts";
    std::uint16_t pmtPid{0xFFFFU};

    for (int pass{0}; pass < 2; ++pass) {
        for (std::size_t off{syncOffset}; off + 188U <= len; off += stride) {
            const std::uint8_t* const pkt{data + off};
            if (pkt[0] != 0x47U) {
                continue;
            }
            const bool pusi{(pkt[1] & 0x40U) != 0U};
            const std::uint16_t pid{
                static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[1] & 0x1FU)) << 8U) | pkt[2])};
            const std::uint8_t afc{static_cast<std::uint8_t>((pkt[3] >> 4U) & 0x03U)};
            if ((afc & 0x01U) == 0U || !pusi) {
                continue;
            }
            std::size_t p{4U};
            if ((afc & 0x02U) != 0U) {
                const std::uint8_t afLen{pkt[4U]};
                p = 5U + static_cast<std::size_t>(afLen);
            }
            if (p >= 188U) {
                continue;
            }
            const std::uint8_t ptrField{pkt[p++]};
            p += static_cast<std::size_t>(ptrField);
            if (p + 8U >= 188U) {
                continue;
            }
            const std::uint8_t tableId{pkt[p]};
            const std::uint16_t secLen{
                static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[p + 1U] & 0x0FU)) << 8U) | pkt[p + 2U])};
            const std::size_t secEnd{std::min<std::size_t>(188U, p + 3U + static_cast<std::size_t>(secLen))};

            if (pass == 0 && pid == 0U && tableId == 0x00U && (p + 12U <= secEnd)) {
                for (std::size_t e{p + 8U}; e + 8U <= secEnd; e += 4U) {
                    const std::uint16_t progNum{
                        static_cast<std::uint16_t>((static_cast<std::uint16_t>(pkt[e]) << 8U) | pkt[e + 1U])};
                    if (progNum != 0U) {
                        pmtPid = static_cast<std::uint16_t>(
                            ((static_cast<std::uint16_t>(pkt[e + 2U] & 0x1FU)) << 8U) | pkt[e + 3U]);
                        break;
                    }
                }
                if (pmtPid != 0xFFFFU) {
                    break;
                }
            } else if (pass == 1 && pid == pmtPid && tableId == 0x02U && (p + 12U <= secEnd)) {
                const std::uint16_t progInfoLen{
                    static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[p + 10U] & 0x0FU)) << 8U) | pkt[p + 11U])};
                std::size_t es{p + 12U + static_cast<std::size_t>(progInfoLen)};
                while (es + 9U <= secEnd) {
                    const std::uint8_t stype{pkt[es]};
                    const std::uint16_t esInfoLen{
                        static_cast<std::uint16_t>(((static_cast<std::uint16_t>(pkt[es + 3U] & 0x0FU)) << 8U) | pkt[es + 4U])};
                    if (stype == 0x1BU && outInfo.videoCodec.empty()) {
                        outInfo.videoCodec = "avc1";
                    } else if (stype == 0x24U && outInfo.videoCodec.empty()) {
                        outInfo.videoCodec = "hvc1";
                    } else if (stype == 0x02U && outInfo.videoCodec.empty()) {
                        outInfo.videoCodec = "mpeg2";
                    } else if (stype == 0x20U) {
                        outInfo.stereo3D = Stereo3DFormat::Mvc;
                        if (outInfo.videoCodec.empty()) {
                            outInfo.videoCodec = "avc1";
                        }
                    } else if ((stype == 0x81U || stype == 0x82U || stype == 0x83U ||
                                stype == 0x84U || stype == 0x0FU) &&
                               outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
                        AudioStreamInfo a{};
                        if (stype == 0x81U) {
                            a.codec = "ac-3";
                        } else if (stype == 0x82U) {
                            a.codec = "dts";
                        } else if (stype == 0x83U) {
                            a.codec = "truehd";
                        } else if (stype == 0x84U) {
                            a.codec = "ec-3";
                        } else {
                            a.codec = "aac";
                        }
                        a.isDefault = outInfo.audioStreams.empty();
                        syncPrimaryAudio(outInfo, a);
                        outInfo.audioStreams.push_back(std::move(a));
                    }
                    es += 5U + static_cast<std::size_t>(esInfoLen);
                }
                break;
            }
        }
        if (pmtPid == 0xFFFFU) {
            break;
        }
    }
    return ProbeError::Ok;
}

bool isIso9660OrUdf(const std::uint8_t* data, std::size_t len) noexcept {
    constexpr std::size_t kIsoMagicOff{0x8001U};
    if (len < kIsoMagicOff + 5U) {
        return false;
    }
    const std::string_view sig{reinterpret_cast<const char*>(data + kIsoMagicOff), 5U};
    return (sig == "CD001") || (sig == "BEA01") || (sig == "NSR02") || (sig == "NSR03");
}

} // namespace

ProbeError BuiltinMediaProbe::probe(const tfm::file::IFileSystem& fs,
                                    std::string_view path,
                                    TechInfo& outInfo) const {
    tfm::file::FileStat st{};
    if (fs.stat(path, st) != tfm::file::FileError::Ok) {
        return ProbeError::IoError;
    }

    std::vector<std::uint8_t> head{};
    const std::size_t headLen{
        (st.sizeBytes > kMaxProbeBytes) ? kMaxProbeBytes : static_cast<std::size_t>(st.sizeBytes)};
    if (fs.readRange(path, 0U, headLen, head) != tfm::file::FileError::Ok) {
        return ProbeError::IoError;
    }

    ProbeError err{probeBytes(head.data(), head.size(), outInfo)};
    const bool isMp4Head{(head.size() >= 8U) && fourCcEq(head.data() + 4U, "ftyp")};
    const bool needsTailMoov{
        isMp4Head && (st.sizeBytes > kMaxProbeBytes) &&
        ((err == ProbeError::MalformedContainer) ||
         (err == ProbeError::Ok && outInfo.durationMs == 0U &&
          outInfo.width == 0U && outInfo.audioStreams.empty()))};
    if (needsTailMoov) {
        std::vector<std::uint8_t> tail{};
        const std::uint64_t tailOff{st.sizeBytes - kMaxProbeBytes};
        if (fs.readRange(path, tailOff, kMaxProbeBytes, tail) == tfm::file::FileError::Ok) {
            outInfo.container = "mp4";
            if (tryParseMp4TailMoov(tail, outInfo)) {
                err = ProbeError::Ok;
            }
        }
    }
    if (err == ProbeError::Ok) {
        if (outInfo.overallBitrateKbps == 0U && outInfo.durationMs > 0U && st.sizeBytes > 0U) {
            const std::uint64_t kbps{(st.sizeBytes * 8ULL) / outInfo.durationMs};
            if (kbps <= 0xFFFFFFFFULL) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(kbps);
            }
        }
        if (outInfo.aspectRatio <= 0.0 && outInfo.width > 0U && outInfo.height > 0U) {
            outInfo.aspectRatio =
                static_cast<double>(outInfo.width) / static_cast<double>(outInfo.height);
        }
    }
    return err;
}

ProbeError BuiltinMediaProbe::probeBytes(const std::uint8_t* data,
                                         std::size_t len,
                                         TechInfo& outInfo) {
    outInfo = TechInfo{};
    if (data == nullptr || len < 8U) {
        return ProbeError::UnsupportedFormat;
    }

    if (fourCcEq(data + 4U, "ftyp")) {
        outInfo.container = "mp4";
        return parseMp4Range(data, 0U, len, 1U, nullptr, outInfo);
    }

    if (data[0] == 0x1AU && data[1] == 0x45U && data[2] == 0xDFU && data[3] == 0xA3U) {
        outInfo.container = "mkv";
        MkvContext ctx{};
        const ProbeError err{parseEbmlRange(data, 0U, len, 1U, ctx, nullptr, outInfo)};
        if (err != ProbeError::Ok) {
            return err;
        }
        if (ctx.hasDuration && ctx.timestampScale > 0U) {
            const double ms{(ctx.rawDuration * static_cast<double>(ctx.timestampScale)) / 1000000.0};
            if (std::isfinite(ms) && ms >= 0.0) {
                outInfo.durationMs = static_cast<std::uint64_t>(ms);
            }
        }
        return ProbeError::Ok;
    }

    if (len >= 12U && fourCcEq(data, "RIFF") && fourCcEq(data + 8U, "AVI ")) {
        return parseAviHeader(data, len, outInfo);
    }

    if (data[0] == 'F' && data[1] == 'L' && data[2] == 'V' && data[3] == 0x01U) {
        return parseFlvHeader(data, len, outInfo);
    }

    static constexpr std::array<std::uint8_t, 16U> kAsfHeaderGuid{
        0x30U, 0x26U, 0xB2U, 0x75U, 0x8EU, 0x66U, 0xCFU, 0x11U,
        0xA6U, 0xD9U, 0x00U, 0xAAU, 0x00U, 0x62U, 0xCEU, 0x6CU};
    if (len >= 16U && guidEq(data, kAsfHeaderGuid)) {
        return parseAsfHeader(data, len, outInfo);
    }

    if (hasTsSync(data, len, 0U, 188U)) {
        return parseMpegTsHeader(data, len, 0U, 188U, outInfo);
    }
    if (hasTsSync(data, len, 4U, 192U)) {
        return parseMpegTsHeader(data, len, 4U, 192U, outInfo);
    }

    if (isIso9660OrUdf(data, len)) {
        outInfo.container = "iso";
        outInfo.discFormat = DiscFormat::IsoImage;
        return ProbeError::Ok;
    }

    if (fourCcEq(data, "fLaC")) {
        return parseFlacHeader(data, len, outInfo);
    }

    if ((data[0] == 'I' && data[1] == 'D' && data[2] == '3') ||
        (data[0] == 0xFFU && (data[1] & 0xE0U) == 0xE0U)) {
        return parseMp3Header(data, len, outInfo);
    }

    return ProbeError::UnsupportedFormat;
}

} // namespace tfm::media
