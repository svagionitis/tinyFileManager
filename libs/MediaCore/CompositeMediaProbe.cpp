/// @file CompositeMediaProbe.cpp
/// @brief Implementation of 5-backend CompositeMediaProbe with disc resolution and post-normalization.
#include "CompositeMediaProbe.h"

#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "AsciiUtils.h"
#include "DiscProbeHelper.h"
#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

CompositeMediaProbe::CompositeMediaProbe(CompositeProbeConfig config)
    : config_{std::move(config)}
    , extFfmpeg_{config_.ffprobePath}
    , extGst_{config_.gstDiscovererPath} {}

std::string_view CompositeMediaProbe::probeBackendName(MediaProbeBackend backend) noexcept {
    switch (backend) {
        case MediaProbeBackend::Auto:
            return "auto";
        case MediaProbeBackend::NativeFfmpeg:
            return "native-ffmpeg";
        case MediaProbeBackend::NativeGStreamer:
            return "native-gstreamer";
        case MediaProbeBackend::ExternalFfmpeg:
            return "ffprobe";
        case MediaProbeBackend::ExternalGStreamer:
            return "gst-discoverer";
        case MediaProbeBackend::BuiltinOnly:
            return "builtin";
    }
    return "auto";
}

bool CompositeMediaProbe::parseProbeBackend(std::string_view text,
                                            MediaProbeBackend& outBackend) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "auto")) {
        outBackend = MediaProbeBackend::Auto;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "native-ffmpeg") ||
        tfm::file::equalsIgnoreCase(text, "libav")) {
        outBackend = MediaProbeBackend::NativeFfmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "native-gstreamer") ||
        tfm::file::equalsIgnoreCase(text, "gst")) {
        outBackend = MediaProbeBackend::NativeGStreamer;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "ffprobe") ||
        tfm::file::equalsIgnoreCase(text, "external-ffmpeg")) {
        outBackend = MediaProbeBackend::ExternalFfmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "gst-discoverer") ||
        tfm::file::equalsIgnoreCase(text, "external-gstreamer")) {
        outBackend = MediaProbeBackend::ExternalGStreamer;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "builtin")) {
        outBackend = MediaProbeBackend::BuiltinOnly;
        return true;
    }
    return false;
}

ProbeError CompositeMediaProbe::runSingleBackend(MediaProbeBackend backend,
                                                 const tfm::file::IFileSystem& fs,
                                                 std::string_view targetPath,
                                                 TechInfo& outInfo) const {
    switch (backend) {
        case MediaProbeBackend::NativeFfmpeg:
            return nativeFfmpeg_.isAvailable() ? nativeFfmpeg_.probe(fs, targetPath, outInfo)
                                               : ProbeError::UnsupportedFormat;
        case MediaProbeBackend::NativeGStreamer:
            return nativeGst_.isAvailable() ? nativeGst_.probe(fs, targetPath, outInfo)
                                            : ProbeError::UnsupportedFormat;
        case MediaProbeBackend::ExternalFfmpeg:
            return extFfmpeg_.isAvailable() ? extFfmpeg_.probe(fs, targetPath, outInfo)
                                            : ProbeError::UnsupportedFormat;
        case MediaProbeBackend::ExternalGStreamer:
            return extGst_.isAvailable() ? extGst_.probe(fs, targetPath, outInfo)
                                         : ProbeError::UnsupportedFormat;
        case MediaProbeBackend::BuiltinOnly:
        case MediaProbeBackend::Auto:
        default:
            return builtin_.probe(fs, targetPath, outInfo);
    }
}

ProbeError CompositeMediaProbe::probe(const tfm::file::IFileSystem& fs,
                                      std::string_view path,
                                      TechInfo& outInfo) const {
    outInfo = TechInfo{};
    if (path.empty()) {
        return ProbeError::IoError;
    }

    DiscResolution disc{};
    const bool isDisc{DiscProbeHelper::resolve(fs, path, disc)};
    const std::string_view targetPath{
        (isDisc && !disc.mainStreamPath.empty()) ? std::string_view{disc.mainStreamPath} : path};

    ProbeError err{ProbeError::UnsupportedFormat};
    if (config_.backend != MediaProbeBackend::Auto) {
        err = runSingleBackend(config_.backend, fs, targetPath, outInfo);
    } else {
        static constexpr std::array<MediaProbeBackend, 5U> kCascade{
            MediaProbeBackend::NativeFfmpeg,
            MediaProbeBackend::NativeGStreamer,
            MediaProbeBackend::ExternalFfmpeg,
            MediaProbeBackend::ExternalGStreamer,
            MediaProbeBackend::BuiltinOnly};
        for (const MediaProbeBackend cand : kCascade) {
            TechInfo attempt{};
            const ProbeError candErr{runSingleBackend(cand, fs, targetPath, attempt)};
            if (candErr == ProbeError::Ok) {
                outInfo = std::move(attempt);
                err = ProbeError::Ok;
                break;
            }
            if (err == ProbeError::UnsupportedFormat) {
                err = candErr;
            }
        }
    }

    if (err != ProbeError::Ok) {
        return err;
    }

    if (isDisc) {
        outInfo.discFormat = disc.format;
        outInfo.discMainStream = disc.mainStreamPath;
        if (disc.hasBluRay3DSsif) {
            outInfo.stereo3D = Stereo3DFormat::Mvc;
        }
    }
    if (outInfo.aspectRatio <= 0.0 && outInfo.width > 0U && outInfo.height > 0U) {
        outInfo.aspectRatio =
            static_cast<double>(outInfo.width) / static_cast<double>(outInfo.height);
    }
    if (outInfo.overallBitrateKbps == 0U && outInfo.durationMs > 0U) {
        tfm::file::FileStat st{};
        if (fs.stat(targetPath, st) == tfm::file::FileError::Ok && st.sizeBytes > 0U) {
            const std::uint64_t kbps{(st.sizeBytes * 8ULL) / outInfo.durationMs};
            if (kbps <= 0xFFFFFFFFULL) {
                outInfo.overallBitrateKbps = static_cast<std::uint32_t>(kbps);
            }
        }
    }
    return ProbeError::Ok;
}

} // namespace tfm::media
