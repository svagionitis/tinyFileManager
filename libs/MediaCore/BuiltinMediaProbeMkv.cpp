/// @file BuiltinMediaProbeMkv.cpp
/// @brief EBML / Matroska parser.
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
        if (elemId == 0x18538067ULL &&
            (sizeUnknown || elemSize > static_cast<std::uint64_t>(end - pos))) {
            // Streaming or head-truncated MKV files have Segment extending past kMaxProbeBytes.
            payloadLen = end - pos;
        } else if (elemId == 0x1F43B675ULL &&
                   (sizeUnknown || elemSize > static_cast<std::uint64_t>(end - pos))) {
            // Media clusters past the probe window carry no header metadata; stop cleanly.
            break;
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


} // namespace tfm::media
