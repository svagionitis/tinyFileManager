/// @file BuiltinMediaProbe.cpp
/// @brief Top-level BuiltinMediaProbe dispatch over container parser TUs.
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
