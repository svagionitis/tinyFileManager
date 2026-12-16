/// @file ExternalGStreamerProbe.cpp
/// @brief Implementation of CLI `gst-discoverer-1.0 -v` subprocess IMediaProbe.
#include "ExternalGStreamerProbe.h"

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
#include "ProcessPipe.h"

namespace tfm::media {

namespace {

enum class SectionKind : std::uint8_t {
    None = 0U,
    Container,
    Video,
    Audio,
    Subtitle
};

std::string_view trimAscii(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1U);
    }
    return s;
}

bool startsWithIgnoreCase(std::string_view text, std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) &&
           tfm::file::equalsIgnoreCase(text.substr(0U, prefix.size()), prefix);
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

bool parseU64Prefix(std::string_view s, std::uint64_t& out) noexcept {
    s = trimAscii(s);
    if (s.empty() || !tfm::file::isAsciiDigit(s.front())) {
        return false;
    }
    std::uint64_t acc{0U};
    for (const char ch : s) {
        if (!tfm::file::isAsciiDigit(ch)) {
            break;
        }
        const std::uint64_t d{static_cast<std::uint64_t>(ch - '0')};
        if (acc > (0xFFFFFFFFFFFFFFFFULL - d) / 10ULL) {
            return false;
        }
        acc = (acc * 10ULL) + d;
    }
    out = acc;
    return true;
}

bool parseFraction(std::string_view s, double& out) noexcept {
    s = trimAscii(s);
    const std::size_t slash{s.find('/')};
    if (slash == std::string_view::npos) {
        return false;
    }
    std::uint64_t num{0U};
    std::uint64_t den{0U};
    if (!parseU64Prefix(s.substr(0U, slash), num) ||
        !parseU64Prefix(s.substr(slash + 1U), den) || den == 0U) {
        return false;
    }
    out = static_cast<double>(num) / static_cast<double>(den);
    return std::isfinite(out) && out > 0.0;
}

bool parseHmsDurationMs(std::string_view s, std::uint64_t& outMs) noexcept {
    // Format: H:MM:SS.nnnnnnnnn
    s = trimAscii(s);
    const std::size_t c1{s.find(':')};
    if (c1 == std::string_view::npos) {
        return false;
    }
    const std::size_t c2{s.find(':', c1 + 1U)};
    if (c2 == std::string_view::npos) {
        return false;
    }
    std::uint64_t hh{0U};
    std::uint64_t mm{0U};
    std::uint64_t ss{0U};
    if (!parseU64Prefix(s.substr(0U, c1), hh) ||
        !parseU64Prefix(s.substr(c1 + 1U, c2 - c1 - 1U), mm) ||
        !parseU64Prefix(s.substr(c2 + 1U), ss)) {
        return false;
    }
    std::uint64_t fracMs{0U};
    const std::size_t dot{s.find('.', c2 + 1U)};
    if (dot != std::string_view::npos && (dot + 1U) < s.size()) {
        std::string_view f{s.substr(dot + 1U)};
        std::uint64_t scale{100U};
        for (std::size_t i{0U}; i < f.size() && i < 3U && tfm::file::isAsciiDigit(f[i]); ++i) {
            fracMs += static_cast<std::uint64_t>(f[i] - '0') * scale;
            scale /= 10U;
        }
    }
    outMs = ((hh * 3600ULL) + (mm * 60ULL) + ss) * 1000ULL + fracMs;
    return true;
}

std::string extractCapsName(std::string_view val) {
    val = trimAscii(val);
    const std::size_t comma{val.find(',')};
    if (comma != std::string_view::npos) {
        val = val.substr(0U, comma);
    }
    const std::size_t slash{val.rfind('/')};
    if (slash != std::string_view::npos) {
        val = val.substr(slash + 1U);
    }
    if (val.size() > 2U && val.substr(0U, 2U) == "x-") {
        val.remove_prefix(2U);
    }
    return std::string{trimAscii(val)};
}

} // namespace

ExternalGStreamerProbe::ExternalGStreamerProbe(std::string explicitBinary)
    : explicitBinary_{std::move(explicitBinary)} {}

bool ExternalGStreamerProbe::isAvailable() const {
    std::string resolved{};
    const std::string_view name{explicitBinary_.empty() ? std::string_view{"gst-discoverer-1.0"}
                                                        : std::string_view{explicitBinary_}};
    return findExecutableInPath(name, resolved);
}

std::string_view ExternalGStreamerProbe::backendName() const noexcept {
    return "gst-discoverer";
}

bool ExternalGStreamerProbe::parseDiscovererOutput(std::string_view text, TechInfo& outInfo) {
    outInfo = TechInfo{};
    if (text.empty() || text.size() > kMaxOutputBytes) {
        return false;
    }

    SectionKind section{SectionKind::None};
    bool hasAny{false};
    double parVal{1.0};
    AudioStreamInfo curAudio{};
    bool hasCurAudio{false};
    SubtitleStreamInfo curSub{};
    bool hasCurSub{false};

    auto flushPending = [&]() {
        if (hasCurAudio && outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
            curAudio.isDefault = outInfo.audioStreams.empty();
            if (outInfo.audioCodec.empty()) {
                outInfo.audioCodec = curAudio.codec;
                outInfo.audioChannels = curAudio.channels;
                outInfo.sampleRateHz = curAudio.sampleRateHz;
                outInfo.bitrateKbps = curAudio.bitrateKbps;
            }
            outInfo.audioStreams.push_back(std::move(curAudio));
            curAudio = AudioStreamInfo{};
            hasCurAudio = false;
        }
        if (hasCurSub && outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
            curSub.isDefault = outInfo.subtitleStreams.empty();
            outInfo.subtitleStreams.push_back(std::move(curSub));
            curSub = SubtitleStreamInfo{};
            hasCurSub = false;
        }
    };

    std::size_t pos{0U};
    while (pos < text.size()) {
        std::size_t nl{text.find('\n', pos)};
        if (nl == std::string_view::npos) {
            nl = text.size();
        }
        const std::string_view line{trimAscii(text.substr(pos, nl - pos))};
        pos = (nl < text.size()) ? (nl + 1U) : text.size();
        if (line.empty()) {
            continue;
        }

        if (startsWithIgnoreCase(line, "container:")) {
            flushPending();
            section = SectionKind::Container;
            outInfo.container = extractCapsName(line.substr(10U));
            hasAny = hasAny || !outInfo.container.empty();
        } else if (startsWithIgnoreCase(line, "video:")) {
            flushPending();
            section = SectionKind::Video;
            const std::string_view rest{line.substr(6U)};
            if (outInfo.videoCodec.empty()) {
                outInfo.videoCodec = extractCapsName(rest);
            }
            if (containsIgnoreCase(rest, "side-by-side")) {
                outInfo.stereo3D = Stereo3DFormat::Sbs;
            } else if (containsIgnoreCase(rest, "top-bottom")) {
                outInfo.stereo3D = Stereo3DFormat::Tab;
            } else if (containsIgnoreCase(rest, "frame-by-frame")) {
                outInfo.stereo3D = Stereo3DFormat::FrameSequential;
            }
            hasAny = true;
        } else if (startsWithIgnoreCase(line, "audio:")) {
            flushPending();
            section = SectionKind::Audio;
            curAudio = AudioStreamInfo{};
            curAudio.codec = extractCapsName(line.substr(6U));
            hasCurAudio = true;
            hasAny = true;
        } else if (startsWithIgnoreCase(line, "subtitles:")) {
            flushPending();
            section = SectionKind::Subtitle;
            curSub = SubtitleStreamInfo{};
            curSub.codec = extractCapsName(line.substr(10U));
            hasCurSub = true;
            hasAny = true;
        } else if (startsWithIgnoreCase(line, "Duration:")) {
            std::uint64_t ms{0U};
            if (parseHmsDurationMs(line.substr(9U), ms)) {
                outInfo.durationMs = ms;
                hasAny = true;
            }
        } else if (section == SectionKind::Video) {
            if (startsWithIgnoreCase(line, "Width:")) {
                std::uint64_t w{0U};
                if (parseU64Prefix(line.substr(6U), w) && outInfo.width == 0U) {
                    outInfo.width = static_cast<std::uint32_t>(w);
                }
            } else if (startsWithIgnoreCase(line, "Height:")) {
                std::uint64_t h{0U};
                if (parseU64Prefix(line.substr(7U), h) && outInfo.height == 0U) {
                    outInfo.height = static_cast<std::uint32_t>(h);
                }
            } else if (startsWithIgnoreCase(line, "Depth:")) {
                std::uint64_t d{0U};
                if (parseU64Prefix(line.substr(6U), d) && d >= 8U && d <= 16U) {
                    outInfo.videoBitDepth = static_cast<std::uint8_t>(d);
                }
            } else if (startsWithIgnoreCase(line, "Frame rate:")) {
                double fps{0.0};
                if (parseFraction(line.substr(11U), fps) && outInfo.frameRateFps <= 0.0) {
                    outInfo.frameRateFps = fps;
                }
            } else if (startsWithIgnoreCase(line, "Pixel aspect ratio:")) {
                (void)parseFraction(line.substr(19U), parVal);
            } else if (startsWithIgnoreCase(line, "Bitrate:")) {
                std::uint64_t br{0U};
                if (parseU64Prefix(line.substr(8U), br) && br > 0U && outInfo.overallBitrateKbps == 0U) {
                    outInfo.overallBitrateKbps = static_cast<std::uint32_t>(br / 1000ULL);
                }
            }
        } else if (section == SectionKind::Audio && hasCurAudio) {
            if (startsWithIgnoreCase(line, "Channels:")) {
                std::uint64_t ch{0U};
                if (parseU64Prefix(line.substr(9U), ch) && ch <= 16U) {
                    curAudio.channels = static_cast<std::uint8_t>(ch);
                }
            } else if (startsWithIgnoreCase(line, "Sample rate:")) {
                std::uint64_t sr{0U};
                if (parseU64Prefix(line.substr(12U), sr)) {
                    curAudio.sampleRateHz = static_cast<std::uint32_t>(sr);
                }
            } else if (startsWithIgnoreCase(line, "Bitrate:")) {
                std::uint64_t br{0U};
                if (parseU64Prefix(line.substr(8U), br)) {
                    curAudio.bitrateKbps = static_cast<std::uint32_t>(br / 1000ULL);
                }
            } else if (startsWithIgnoreCase(line, "Language code:")) {
                curAudio.language = std::string{trimAscii(line.substr(14U))};
            }
        } else if (section == SectionKind::Subtitle && hasCurSub) {
            if (startsWithIgnoreCase(line, "Language code:")) {
                curSub.language = std::string{trimAscii(line.substr(14U))};
            }
        }
    }

    flushPending();
    if (outInfo.aspectRatio <= 0.0 && outInfo.width > 0U && outInfo.height > 0U) {
        outInfo.aspectRatio = (static_cast<double>(outInfo.width) * parVal) /
                              static_cast<double>(outInfo.height);
    }
    return hasAny;
}

ProbeError ExternalGStreamerProbe::probe(const tfm::file::IFileSystem& fs,
                                         std::string_view path,
                                         TechInfo& outInfo) const {
    outInfo = TechInfo{};
    if (path.empty() || !fs.exists(path)) {
        return ProbeError::IoError;
    }
    std::string exePath{};
    const std::string_view exeQuery{explicitBinary_.empty() ? std::string_view{"gst-discoverer-1.0"}
                                                            : std::string_view{explicitBinary_}};
    if (!findExecutableInPath(exeQuery, exePath)) {
        return ProbeError::UnsupportedFormat;
    }

    const std::vector<std::string> argv{exePath, "-v", std::string{path}};
    ProcessPipeOpts opts{};
    opts.timeoutMs = 15000U;
    opts.maxStdoutBytes = kMaxOutputBytes;
    tfm::file::CancelToken cancel{};
    std::vector<std::uint8_t> stdoutBytes{};
    if (runProcessPipe(argv, opts, cancel, stdoutBytes) != DecodeError::Ok) {
        return ProbeError::IoError;
    }
    const std::string_view text{reinterpret_cast<const char*>(stdoutBytes.data()), stdoutBytes.size()};
    return parseDiscovererOutput(text, outInfo) ? ProbeError::Ok : ProbeError::MalformedContainer;
}

} // namespace tfm::media
