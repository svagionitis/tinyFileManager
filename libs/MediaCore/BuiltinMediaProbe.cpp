/// @file BuiltinMediaProbe.cpp
/// @brief Implementation of zero-dependency MP4 (ISO BMFF) and MKV (EBML) header probing.
#include "BuiltinMediaProbe.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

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

    return ProbeError::UnsupportedFormat;
}

} // namespace tfm::media
