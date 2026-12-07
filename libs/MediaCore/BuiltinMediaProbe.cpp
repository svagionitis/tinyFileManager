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
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"

namespace tfm::media {

namespace {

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

ProbeError parseMp4Range(const std::uint8_t* data,
                         std::size_t start,
                         std::size_t end,
                         std::size_t depth,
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

        if (fourCcEq(typePtr, "moov") || fourCcEq(typePtr, "trak")) {
            const ProbeError subErr{parseMp4Range(data, payloadStart, boxEnd, depth + 1U, outInfo)};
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
                    outInfo.width = w;
                    outInfo.height = h;
                }
            }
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
                  std::size_t& outLen) noexcept {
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

    std::uint64_t val{keepMarker ? static_cast<std::uint64_t>(first)
                                 : static_cast<std::uint64_t>(first & static_cast<std::uint8_t>(mask - 1U))};
    for (std::size_t idx{1U}; idx < len; ++idx) {
        val = (val << 8U) | static_cast<std::uint64_t>(data[pos + idx]);
    }

    outValue = val;
    outLen = len;
    return true;
}

struct MkvContext final {
    std::uint64_t timestampScale{1000000U};
    double rawDuration{0.0};
    bool hasDuration{false};
};

ProbeError parseEbmlRange(const std::uint8_t* data,
                          std::size_t start,
                          std::size_t end,
                          std::size_t depth,
                          MkvContext& ctx,
                          TechInfo& outInfo) {
    if (depth > BuiltinMediaProbe::kMaxBoxDepth) {
        return ProbeError::DepthLimitExceeded;
    }

    std::size_t pos{start};
    while (pos < end) {
        std::uint64_t elemId{0U};
        std::size_t idLen{0U};
        if (!readEbmlVint(data, pos, end, true, elemId, idLen)) {
            return ProbeError::MalformedContainer;
        }
        pos += idLen;

        std::uint64_t elemSize{0U};
        std::size_t sizeLen{0U};
        if (!readEbmlVint(data, pos, end, false, elemSize, sizeLen)) {
            return ProbeError::MalformedContainer;
        }
        pos += sizeLen;

        if (elemSize > static_cast<std::uint64_t>(end - pos)) {
            return ProbeError::MalformedContainer;
        }

        const std::size_t payloadLen{static_cast<std::size_t>(elemSize)};
        const std::size_t payloadEnd{pos + payloadLen};

        // Master container elements to descend into.
        if (elemId == 0x18538067ULL || elemId == 0x1549A966ULL ||
            elemId == 0x1654AE6BULL || elemId == 0xAEULL || elemId == 0xE0ULL) {
            const ProbeError subErr{
                parseEbmlRange(data, pos, payloadEnd, depth + 1U, ctx, outInfo)};
            if (subErr != ProbeError::Ok) {
                return subErr;
            }
        } else if (elemId == 0x2AD7B1ULL && payloadLen >= 1U && payloadLen <= 8U) {
            ctx.timestampScale = readBeUint(data + pos, payloadLen);
        } else if (elemId == 0x4489ULL && (payloadLen == 4U || payloadLen == 8U)) {
            if (payloadLen == 4U) {
                const std::uint32_t bits{readBe32(data + pos)};
                float fval{0.0F};
                std::memcpy(&fval, &bits, sizeof(fval));
                if (std::isfinite(fval) && fval >= 0.0F) {
                    ctx.rawDuration = static_cast<double>(fval);
                    ctx.hasDuration = true;
                }
            } else {
                const std::uint64_t bits{readBe64(data + pos)};
                double dval{0.0};
                std::memcpy(&dval, &bits, sizeof(dval));
                if (std::isfinite(dval) && dval >= 0.0) {
                    ctx.rawDuration = dval;
                    ctx.hasDuration = true;
                }
            }
        } else if (elemId == 0xB0ULL && payloadLen >= 1U && payloadLen <= 4U) {
            outInfo.width = static_cast<std::uint32_t>(readBeUint(data + pos, payloadLen));
        } else if (elemId == 0xBAULL && payloadLen >= 1U && payloadLen <= 4U) {
            outInfo.height = static_cast<std::uint32_t>(readBeUint(data + pos, payloadLen));
        } else if (elemId == 0x86ULL && payloadLen > 0U && payloadLen <= 64U) {
            const std::string codec{reinterpret_cast<const char*>(data + pos), payloadLen};
            if (codec.rfind("V_", 0U) == 0U) {
                outInfo.videoCodec = codec;
            } else if (codec.rfind("A_", 0U) == 0U) {
                outInfo.audioCodec = codec;
            }
        }

        pos = payloadEnd;
    }

    return ProbeError::Ok;
}

ProbeError parseFlacHeader(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) noexcept {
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
    return ProbeError::Ok;
}

ProbeError parseMp3Header(const std::uint8_t* data, std::size_t len, TechInfo& outInfo) noexcept {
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
    }
    return ProbeError::Ok;
}

} // namespace

ProbeError BuiltinMediaProbe::probe(const tfm::file::IFileSystem& fs,
                                    std::string_view path,
                                    TechInfo& outInfo) const {
    std::vector<std::uint8_t> bytes{};
    if (fs.readBytes(path, bytes) != tfm::file::FileError::Ok) {
        return ProbeError::IoError;
    }
    const std::size_t len{(bytes.size() > kMaxProbeBytes) ? kMaxProbeBytes : bytes.size()};
    return probeBytes(bytes.data(), len, outInfo);
}

ProbeError BuiltinMediaProbe::probeBytes(const std::uint8_t* data,
                                         std::size_t len,
                                         TechInfo& outInfo) {
    outInfo = TechInfo{};
    if (data == nullptr || len < 8U) {
        return ProbeError::UnsupportedFormat;
    }

    // Check MP4 / ISO BMFF signature: [size:4]["ftyp":4].
    if (fourCcEq(data + 4U, "ftyp")) {
        outInfo.container = "mp4";
        return parseMp4Range(data, 0U, len, 1U, outInfo);
    }

    // Check Matroska / WebM EBML header magic: 0x1A 0x45 0xDF 0xA3.
    if (data[0] == 0x1AU && data[1] == 0x45U && data[2] == 0xDFU && data[3] == 0xA3U) {
        outInfo.container = "mkv";
        MkvContext ctx{};
        const ProbeError err{parseEbmlRange(data, 0U, len, 1U, ctx, outInfo)};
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

    // Check FLAC signature: "fLaC".
    if (fourCcEq(data, "fLaC")) {
        return parseFlacHeader(data, len, outInfo);
    }

    // Check MP3 ID3v2 header ("ID3") or raw MPEG sync frame (0xFF 0xE0).
    if ((data[0] == 'I' && data[1] == 'D' && data[2] == '3') ||
        (data[0] == 0xFFU && (data[1] & 0xE0U) == 0xE0U)) {
        return parseMp3Header(data, len, outInfo);
    }

    return ProbeError::UnsupportedFormat;
}

} // namespace tfm::media
