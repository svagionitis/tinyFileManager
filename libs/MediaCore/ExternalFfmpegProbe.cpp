/// @file ExternalFfmpegProbe.cpp
/// @brief Implementation of CLI `ffprobe` JSON subprocess IMediaProbe.
#include "ExternalFfmpegProbe.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "BuiltinMediaProbe.h"
#include "CancelToken.h"
#include "ConfigJson.h"
#include "IFileSystem.h"
#include "ProcessPipe.h"

namespace tfm::media {

namespace {

bool parseDecimalDouble(std::string_view text, double& outVal) noexcept {
    if (text.empty() || text.size() > 64U) {
        return false;
    }
    char buf[65]{};
    for (std::size_t i{0U}; i < text.size(); ++i) {
        buf[i] = text[i];
    }
    char* endPtr{nullptr};
    const double val{std::strtod(buf, &endPtr)};
    if (endPtr == buf || !std::isfinite(val) || val < 0.0) {
        return false;
    }
    outVal = val;
    return true;
}

bool parseRatio(std::string_view text, char sep, double& outVal) noexcept {
    const std::size_t idx{text.find(sep)};
    if (idx == std::string_view::npos || idx == 0U || (idx + 1U) >= text.size()) {
        return parseDecimalDouble(text, outVal);
    }
    double num{0.0};
    double den{0.0};
    if (!parseDecimalDouble(text.substr(0U, idx), num) ||
        !parseDecimalDouble(text.substr(idx + 1U), den) || den <= 0.0) {
        return false;
    }
    const double res{num / den};
    if (!std::isfinite(res) || res <= 0.0) {
        return false;
    }
    outVal = res;
    return true;
}

bool containsIgnoreCase(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) {
        return false;
    }
    for (std::size_t i{0U}; i + needle.size() <= hay.size(); ++i) {
        if (tfm::file::equalsIgnoreCase(hay.substr(i, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

std::uint8_t bitDepthFromPixFmt(std::string_view pixFmt) noexcept {
    if (containsIgnoreCase(pixFmt, "12le") || containsIgnoreCase(pixFmt, "12be") ||
        containsIgnoreCase(pixFmt, "p12")) {
        return 12U;
    }
    if (containsIgnoreCase(pixFmt, "10le") || containsIgnoreCase(pixFmt, "10be") ||
        containsIgnoreCase(pixFmt, "p10") || containsIgnoreCase(pixFmt, "p010")) {
        return 10U;
    }
    if (!pixFmt.empty()) {
        return 8U;
    }
    return 0U;
}

bool parseJsonValueAsString(ConfigJsonReader& p, std::string& out) {
    if (p.peekChar('"')) {
        return p.parseString(out);
    }
    std::uint64_t u{0U};
    if (p.parseUint64(u)) {
        out = std::to_string(u);
        return true;
    }
    return p.skipValue(3U);
}

bool parseFormatObj(ConfigJsonReader& p, TechInfo& outInfo) {
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return true;
    }
    for (;;) {
        std::string k{};
        if (!p.parseString(k) || !p.consumeChar(':')) {
            return false;
        }
        if (k == "format_name") {
            std::string names{};
            if (!p.parseString(names)) {
                return false;
            }
            const std::size_t comma{names.find(',')};
            outInfo.container = (comma == std::string::npos) ? names : names.substr(0U, comma);
        } else if (k == "duration") {
            std::string durStr{};
            if (!parseJsonValueAsString(p, durStr)) {
                return false;
            }
            double sec{0.0};
            if (parseDecimalDouble(durStr, sec)) {
                outInfo.durationMs = static_cast<std::uint64_t>(sec * 1000.0);
            }
        } else if (k == "bit_rate") {
            std::string brStr{};
            if (!parseJsonValueAsString(p, brStr)) {
                return false;
            }
            double bps{0.0};
            if (parseDecimalDouble(brStr, bps)) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(bps / 1000.0);
            }
        } else {
            if (!p.skipValue(2U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            return true;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
}

bool parseSideDataList(ConfigJsonReader& p, HdrFormat& hdr, Stereo3DFormat& s3d) {
    if (!p.consumeChar('[')) {
        return false;
    }
    if (p.consumeChar(']')) {
        return true;
    }
    std::size_t count{0U};
    for (;;) {
        if (++count > 128U || !p.consumeChar('{')) {
            return false;
        }
        std::string sdType{};
        std::string stereoType{};
        if (!p.consumeChar('}')) {
            for (;;) {
                std::string k{};
                if (!p.parseString(k) || !p.consumeChar(':')) {
                    return false;
                }
                if (k == "side_data_type") {
                    if (!p.parseString(sdType)) {
                        return false;
                    }
                } else if (k == "type") {
                    if (!p.parseString(stereoType)) {
                        return false;
                    }
                } else {
                    if (!p.skipValue(4U)) {
                        return false;
                    }
                }
                if (p.consumeChar('}')) {
                    break;
                }
                if (!p.consumeChar(',')) {
                    return false;
                }
            }
        }
        if (containsIgnoreCase(sdType, "DOVI")) {
            hdr = HdrFormat::DolbyVision;
        } else if (containsIgnoreCase(sdType, "HDR Dynamic Metadata SMPTE2094-40") &&
                   hdr != HdrFormat::DolbyVision) {
            hdr = HdrFormat::Hdr10Plus;
        } else if (containsIgnoreCase(sdType, "Stereo 3D")) {
            if (containsIgnoreCase(stereoType, "side by side")) {
                s3d = Stereo3DFormat::Sbs;
            } else if (containsIgnoreCase(stereoType, "top and bottom")) {
                s3d = Stereo3DFormat::Tab;
            } else if (containsIgnoreCase(stereoType, "frame")) {
                s3d = Stereo3DFormat::FrameSequential;
            }
        }
        if (p.consumeChar(']')) {
            return true;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
}

bool parseStreamObj(ConfigJsonReader& p, TechInfo& outInfo) {
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return true;
    }
    std::string codecType{};
    std::string codecName{};
    std::string pixFmt{};
    std::string colorTransfer{};
    std::string avgFps{};
    std::string rFps{};
    std::string darStr{};
    std::string sarStr{};
    std::string lang{};
    std::string title{};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
    std::uint32_t sampleRate{0U};
    std::uint32_t bitrateKbps{0U};
    std::uint8_t channels{0U};
    bool isDefault{false};
    bool isForced{false};
    bool isHi{false};
    HdrFormat hdr{HdrFormat::Sdr};
    Stereo3DFormat s3d{Stereo3DFormat::None};

    for (;;) {
        std::string k{};
        if (!p.parseString(k) || !p.consumeChar(':')) {
            return false;
        }
        if (k == "codec_type") {
            if (!p.parseString(codecType)) {
                return false;
            }
        } else if (k == "codec_name") {
            if (!p.parseString(codecName)) {
                return false;
            }
        } else if (k == "pix_fmt") {
            if (!p.parseString(pixFmt)) {
                return false;
            }
        } else if (k == "color_transfer") {
            if (!p.parseString(colorTransfer)) {
                return false;
            }
        } else if (k == "avg_frame_rate") {
            if (!p.parseString(avgFps)) {
                return false;
            }
        } else if (k == "r_frame_rate") {
            if (!p.parseString(rFps)) {
                return false;
            }
        } else if (k == "display_aspect_ratio") {
            if (!p.parseString(darStr)) {
                return false;
            }
        } else if (k == "sample_aspect_ratio") {
            if (!p.parseString(sarStr)) {
                return false;
            }
        } else if (k == "width") {
            if (!p.parseUint32(width)) {
                return false;
            }
        } else if (k == "height") {
            if (!p.parseUint32(height)) {
                return false;
            }
        } else if (k == "channels") {
            std::uint32_t ch{0U};
            if (!p.parseUint32(ch)) {
                return false;
            }
            channels = (ch <= 16U) ? static_cast<std::uint8_t>(ch) : 0U;
        } else if (k == "sample_rate") {
            std::string srStr{};
            if (!parseJsonValueAsString(p, srStr)) {
                return false;
            }
            double srVal{0.0};
            if (parseDecimalDouble(srStr, srVal)) {
                sampleRate = static_cast<std::uint32_t>(srVal);
            }
        } else if (k == "bit_rate") {
            std::string brStr{};
            if (!parseJsonValueAsString(p, brStr)) {
                return false;
            }
            double brVal{0.0};
            if (parseDecimalDouble(brStr, brVal)) {
                bitrateKbps = static_cast<std::uint32_t>(brVal / 1000.0);
            }
        } else if (k == "tags") {
            if (!p.consumeChar('{')) {
                return false;
            }
            if (!p.consumeChar('}')) {
                for (;;) {
                    std::string tk{};
                    if (!p.parseString(tk) || !p.consumeChar(':')) {
                        return false;
                    }
                    if (tfm::file::equalsIgnoreCase(tk, "language")) {
                        if (!p.parseString(lang)) {
                            return false;
                        }
                    } else if (tfm::file::equalsIgnoreCase(tk, "title")) {
                        if (!p.parseString(title)) {
                            return false;
                        }
                    } else if (!p.skipValue(3U)) {
                        return false;
                    }
                    if (p.consumeChar('}')) {
                        break;
                    }
                    if (!p.consumeChar(',')) {
                        return false;
                    }
                }
            }
        } else if (k == "disposition") {
            if (!p.consumeChar('{')) {
                return false;
            }
            if (!p.consumeChar('}')) {
                for (;;) {
                    std::string dk{};
                    std::uint32_t dv{0U};
                    if (!p.parseString(dk) || !p.consumeChar(':')) {
                        return false;
                    }
                    if (dk == "default" && p.parseUint32(dv)) {
                        isDefault = (dv != 0U);
                    } else if (dk == "forced" && p.parseUint32(dv)) {
                        isForced = (dv != 0U);
                    } else if (dk == "hearing_impaired" && p.parseUint32(dv)) {
                        isHi = (dv != 0U);
                    } else if (!p.skipValue(3U)) {
                        return false;
                    }
                    if (p.consumeChar('}')) {
                        break;
                    }
                    if (!p.consumeChar(',')) {
                        return false;
                    }
                }
            }
        } else if (k == "side_data_list") {
            if (!parseSideDataList(p, hdr, s3d)) {
                return false;
            }
        } else {
            if (!p.skipValue(2U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }

    if (codecType == "video" && outInfo.width == 0U) {
        outInfo.videoCodec = codecName;
        outInfo.width = width;
        outInfo.height = height;
        outInfo.videoBitDepth = bitDepthFromPixFmt(pixFmt);
        if (hdr == HdrFormat::Sdr) {
            if (tfm::file::equalsIgnoreCase(colorTransfer, "smpte2084")) {
                hdr = HdrFormat::Hdr10;
            } else if (tfm::file::equalsIgnoreCase(colorTransfer, "arib-std-b67")) {
                hdr = HdrFormat::Hlg;
            }
        }
        outInfo.hdrFormat = hdr;
        outInfo.stereo3D = s3d;
        double fpsVal{0.0};
        if ((parseRatio(avgFps, '/', fpsVal) && fpsVal > 0.0) ||
            (parseRatio(rFps, '/', fpsVal) && fpsVal > 0.0)) {
            outInfo.frameRateFps = fpsVal;
        }
        double darVal{0.0};
        if (parseRatio(darStr, ':', darVal) && darVal > 0.0) {
            outInfo.aspectRatio = darVal;
        } else if (width > 0U && height > 0U) {
            double sarVal{1.0};
            (void)parseRatio(sarStr, ':', sarVal);
            outInfo.aspectRatio = (static_cast<double>(width) * sarVal) / static_cast<double>(height);
        }
    } else if (codecType == "audio" &&
               outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
        AudioStreamInfo a{};
        a.codec = codecName;
        a.language = lang;
        a.title = title;
        a.sampleRateHz = sampleRate;
        a.bitrateKbps = bitrateKbps;
        a.channels = channels;
        a.isDefault = isDefault;
        a.isForced = isForced;
        a.hasAtmos = containsIgnoreCase(title, "atmos");
        if (outInfo.audioCodec.empty() || a.isDefault) {
            outInfo.audioCodec = a.codec;
            outInfo.audioChannels = a.channels;
            outInfo.sampleRateHz = a.sampleRateHz;
            outInfo.bitrateKbps = a.bitrateKbps;
        }
        outInfo.audioStreams.push_back(std::move(a));
    } else if (codecType == "subtitle" &&
               outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
        SubtitleStreamInfo s{};
        s.codec = codecName;
        s.language = lang;
        s.title = title;
        s.isDefault = isDefault;
        s.isForced = isForced;
        s.isHearingImpaired = isHi || containsIgnoreCase(title, "sdh");
        outInfo.subtitleStreams.push_back(std::move(s));
    }
    return true;
}

} // namespace

ExternalFfmpegProbe::ExternalFfmpegProbe(std::string explicitBinary)
    : explicitBinary_{std::move(explicitBinary)} {}

bool ExternalFfmpegProbe::isAvailable() const {
    std::string resolved{};
    const std::string_view name{explicitBinary_.empty() ? std::string_view{"ffprobe"}
                                                        : std::string_view{explicitBinary_}};
    return findExecutableInPath(name, resolved);
}

std::string_view ExternalFfmpegProbe::backendName() const noexcept {
    return "ffprobe";
}

bool ExternalFfmpegProbe::parseFfprobeJson(std::string_view jsonText, TechInfo& outInfo) {
    outInfo = TechInfo{};
    if (jsonText.empty() || jsonText.size() > kMaxJsonBytes) {
        return false;
    }
    ConfigJsonReader p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }
    for (;;) {
        std::string k{};
        if (!p.parseString(k) || !p.consumeChar(':')) {
            return false;
        }
        if (k == "format") {
            if (!parseFormatObj(p, outInfo)) {
                return false;
            }
        } else if (k == "streams") {
            if (!p.consumeChar('[')) {
                return false;
            }
            if (!p.consumeChar(']')) {
                std::size_t streamCount{0U};
                for (;;) {
                    if (++streamCount > 256U || !parseStreamObj(p, outInfo)) {
                        return false;
                    }
                    if (p.consumeChar(']')) {
                        break;
                    }
                    if (!p.consumeChar(',')) {
                        return false;
                    }
                }
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }
        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }
    return p.atEnd();
}

ProbeError ExternalFfmpegProbe::probe(const tfm::file::IFileSystem& fs,
                                      std::string_view path,
                                      TechInfo& outInfo) const {
    outInfo = TechInfo{};
    if (path.empty() || !fs.exists(path)) {
        return ProbeError::IoError;
    }
    std::string exePath{};
    const std::string_view exeQuery{explicitBinary_.empty() ? std::string_view{"ffprobe"}
                                                            : std::string_view{explicitBinary_}};
    if (!findExecutableInPath(exeQuery, exePath)) {
        return ProbeError::UnsupportedFormat;
    }

    const std::vector<std::string> argv{
        exePath,
        "-v", "quiet",
        "-print_format", "json",
        "-show_format",
        "-show_streams",
        std::string{path}
    };
    ProcessPipeOpts opts{};
    opts.timeoutMs = 15000U;
    opts.maxStdoutBytes = kMaxJsonBytes;
    tfm::file::CancelToken cancel{};
    std::vector<std::uint8_t> stdoutBytes{};
    if (runProcessPipe(argv, opts, cancel, stdoutBytes) != DecodeError::Ok) {
        return ProbeError::IoError;
    }
    const std::string_view jsonText{reinterpret_cast<const char*>(stdoutBytes.data()), stdoutBytes.size()};
    return parseFfprobeJson(jsonText, outInfo) ? ProbeError::Ok : ProbeError::MalformedContainer;
}

} // namespace tfm::media
