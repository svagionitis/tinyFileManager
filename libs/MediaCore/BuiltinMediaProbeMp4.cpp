/// @file BuiltinMediaProbeMp4.cpp
/// @brief ISOBMFF / MP4 / MOV box parser.
#include "BuiltinMediaProbe.h"
#include "BuiltinMediaProbeHelpers.h"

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


} // namespace tfm::media
