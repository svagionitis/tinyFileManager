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
#include "IFileSystem.h"
#include "JsonLite.h"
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

bool readJsonAsString(const tfm::file::JsonValue* node, std::string& out) {
    if (node == nullptr) {
        return false;
    }
    if (node->isString()) {
        out = node->stringVal;
        return true;
    }
    std::uint64_t u{0U};
    if (node->readUint64(u)) {
        out = std::to_string(u);
        return true;
    }
    return false;
}

bool parseFormatObj(const tfm::file::JsonValue& obj, TechInfo& outInfo) {
    if (!obj.isObject()) {
        return false;
    }
    if (const auto* n{obj.find("format_name")}; n != nullptr) {
        if (!n->isString()) {
            return false;
        }
        const std::size_t comma{n->stringVal.find(',')};
        outInfo.container = (comma == std::string::npos)
                                ? n->stringVal
                                : n->stringVal.substr(0U, comma);
    }
    if (const auto* n{obj.find("duration")}; n != nullptr) {
        std::string durStr{};
        double sec{0.0};
        if (readJsonAsString(n, durStr) && parseDecimalDouble(durStr, sec)) {
            outInfo.durationMs = static_cast<std::uint64_t>(sec * 1000.0);
        }
    }
    if (const auto* n{obj.find("bit_rate")}; n != nullptr) {
        std::string brStr{};
        double bps{0.0};
        if (readJsonAsString(n, brStr) && parseDecimalDouble(brStr, bps)) {
            outInfo.overallBitrateKbps = static_cast<std::uint32_t>(bps / 1000.0);
        }
    }
    return true;
}

bool parseSideDataList(const tfm::file::JsonValue& arr, HdrFormat& hdr, Stereo3DFormat& s3d) {
    if (!arr.isArray() || (arr.arrayVal.size() > 128U)) {
        return false;
    }
    for (const tfm::file::JsonValue& item : arr.arrayVal) {
        if (!item.isObject()) {
            return false;
        }
        const std::string_view sdType{item.getString("side_data_type")};
        const std::string_view stereoType{item.getString("type")};
        if (containsIgnoreCase(sdType, "DOVI")) {
            hdr = HdrFormat::DolbyVision;
        } else if (containsIgnoreCase(sdType, "HDR Dynamic Metadata SMPTE2094-40") &&
                   (hdr != HdrFormat::DolbyVision)) {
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
    }
    return true;
}

bool parseStreamObj(const tfm::file::JsonValue& obj, TechInfo& outInfo) {
    if (!obj.isObject()) {
        return false;
    }
    const std::string codecType{obj.getString("codec_type")};
    const std::string codecName{obj.getString("codec_name")};
    const std::string pixFmt{obj.getString("pix_fmt")};
    const std::string colorTransfer{obj.getString("color_transfer")};
    const std::string avgFps{obj.getString("avg_frame_rate")};
    const std::string rFps{obj.getString("r_frame_rate")};
    const std::string darStr{obj.getString("display_aspect_ratio")};
    const std::string sarStr{obj.getString("sample_aspect_ratio")};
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

    if (const auto* n{obj.find("width")}; n != nullptr) {
        if (!n->readUint32(width)) {
            return false;
        }
    }
    if (const auto* n{obj.find("height")}; n != nullptr) {
        if (!n->readUint32(height)) {
            return false;
        }
    }
    if (const auto* n{obj.find("channels")}; n != nullptr) {
        std::uint32_t ch{0U};
        if (!n->readUint32(ch)) {
            return false;
        }
        channels = (ch <= 16U) ? static_cast<std::uint8_t>(ch) : 0U;
    }
    if (const auto* n{obj.find("sample_rate")}; n != nullptr) {
        std::string srStr{};
        double srVal{0.0};
        if (readJsonAsString(n, srStr) && parseDecimalDouble(srStr, srVal)) {
            sampleRate = static_cast<std::uint32_t>(srVal);
        }
    }
    if (const auto* n{obj.find("bit_rate")}; n != nullptr) {
        std::string brStr{};
        double brVal{0.0};
        if (readJsonAsString(n, brStr) && parseDecimalDouble(brStr, brVal)) {
            bitrateKbps = static_cast<std::uint32_t>(brVal / 1000.0);
        }
    }
    if (const auto* tags{obj.find("tags")}; (tags != nullptr) && tags->isObject()) {
        for (const auto& [tk, tv] : tags->objectVal) {
            if (!tv.isString()) {
                continue;
            }
            if (tfm::file::equalsIgnoreCase(tk, "language")) {
                lang = tv.stringVal;
            } else if (tfm::file::equalsIgnoreCase(tk, "title")) {
                title = tv.stringVal;
            }
        }
    }
    if (const auto* disp{obj.find("disposition")}; (disp != nullptr) && disp->isObject()) {
        std::uint32_t dv{0U};
        if (const auto* n{disp->find("default")}; (n != nullptr) && n->readUint32(dv)) {
            isDefault = (dv != 0U);
        }
        if (const auto* n{disp->find("forced")}; (n != nullptr) && n->readUint32(dv)) {
            isForced = (dv != 0U);
        }
        if (const auto* n{disp->find("hearing_impaired")}; (n != nullptr) && n->readUint32(dv)) {
            isHi = (dv != 0U);
        }
    }
    if (const auto* sd{obj.find("side_data_list")}; sd != nullptr) {
        if (!parseSideDataList(*sd, hdr, s3d)) {
            return false;
        }
    }

    if ((codecType == "video") && (outInfo.width == 0U)) {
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
        if ((parseRatio(avgFps, '/', fpsVal) && (fpsVal > 0.0)) ||
            (parseRatio(rFps, '/', fpsVal) && (fpsVal > 0.0))) {
            outInfo.frameRateFps = fpsVal;
        }
        double darVal{0.0};
        if (parseRatio(darStr, ':', darVal) && (darVal > 0.0)) {
            outInfo.aspectRatio = darVal;
        } else if ((width > 0U) && (height > 0U)) {
            double sarVal{1.0};
            (void)parseRatio(sarStr, ':', sarVal);
            outInfo.aspectRatio = (static_cast<double>(width) * sarVal) / static_cast<double>(height);
        }
    } else if ((codecType == "audio") &&
               (outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind)) {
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
    } else if ((codecType == "subtitle") &&
               (outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind)) {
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
    if (jsonText.empty() || (jsonText.size() > kMaxJsonBytes)) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    if (const auto* fmt{root.find("format")}; fmt != nullptr) {
        if (!parseFormatObj(*fmt, outInfo)) {
            return false;
        }
    }
    if (const auto* streams{root.find("streams")}; streams != nullptr) {
        if (!streams->isArray() || (streams->arrayVal.size() > 256U)) {
            return false;
        }
        for (const tfm::file::JsonValue& item : streams->arrayVal) {
            if (!parseStreamObj(item, outInfo)) {
                return false;
            }
        }
    }
    return true;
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
