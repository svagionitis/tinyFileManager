/// @file NativeGStreamerProbe.cpp
/// @brief Implementation of programmatic in-process GStreamer 1.0 (GstDiscoverer) IMediaProbe.
#include "NativeGStreamerProbe.h"

#include <cmath>
#include <cstdint>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include "AsciiUtils.h"
#include "BuiltinMediaProbe.h"
#include "IFileSystem.h"

#if defined(TFM_HAS_GSTREAMER)
#include <gst/gst.h>
#include <gst/pbutils/pbutils.h>
#endif

namespace tfm::media {

bool NativeGStreamerProbe::isAvailable() const noexcept {
#if defined(TFM_HAS_GSTREAMER)
    return true;
#else
    return false;
#endif
}

std::string_view NativeGStreamerProbe::backendName() const noexcept {
    return "native-gstreamer";
}

#if defined(TFM_HAS_GSTREAMER)
namespace {

void ensureGstInit() {
    static std::once_flag initFlag{};
    std::call_once(initFlag, []() {
        int argc{0};
        char** argv{nullptr};
        gst_init(&argc, &argv);
    });
}

struct GObjectDeleter final {
    void operator()(gpointer ptr) const noexcept {
        if (ptr != nullptr) {
            g_object_unref(ptr);
        }
    }
};

struct GstCapsDeleter final {
    void operator()(GstCaps* caps) const noexcept {
        if (caps != nullptr) {
            gst_caps_unref(caps);
        }
    }
};

struct GErrorDeleter final {
    void operator()(GError* err) const noexcept {
        if (err != nullptr) {
            g_error_free(err);
        }
    }
};

struct GCharDeleter final {
    void operator()(gchar* s) const noexcept {
        if (s != nullptr) {
            g_free(s);
        }
    }
};

std::string capsCodecSlug(const GstCaps* caps) {
    if (caps == nullptr || gst_caps_get_size(caps) == 0U) {
        return {};
    }
    const GstStructure* const st{gst_caps_get_structure(caps, 0U)};
    if (st == nullptr) {
        return {};
    }
    const char* const name{gst_structure_get_name(st)};
    if (name == nullptr) {
        return {};
    }
    const std::string_view sv{name};
    const std::size_t slash{sv.rfind('/')};
    std::string_view tail{(slash == std::string_view::npos) ? sv : sv.substr(slash + 1U)};
    if (tail.size() > 2U && tail.substr(0U, 2U) == "x-") {
        tail.remove_prefix(2U);
    }
    return std::string{tail};
}

Stereo3DFormat mapGstMultiview(std::string_view mv) noexcept {
    if (tfm::file::equalsIgnoreCase(mv, "side-by-side") ||
        tfm::file::equalsIgnoreCase(mv, "side-by-side-quincunx")) {
        return Stereo3DFormat::Sbs;
    }
    if (tfm::file::equalsIgnoreCase(mv, "top-bottom")) {
        return Stereo3DFormat::Tab;
    }
    if (tfm::file::equalsIgnoreCase(mv, "frame-by-frame")) {
        return Stereo3DFormat::FrameSequential;
    }
    return Stereo3DFormat::None;
}

} // namespace
#endif

ProbeError NativeGStreamerProbe::probe(const tfm::file::IFileSystem& fs,
                                       std::string_view path,
                                       TechInfo& outInfo) const {
    outInfo = TechInfo{};
#if defined(TFM_HAS_GSTREAMER)
    if (path.empty() || !fs.exists(path)) {
        return ProbeError::IoError;
    }
    ensureGstInit();

    GError* rawErr{nullptr};
    const std::unique_ptr<GstDiscoverer, GObjectDeleter> disc{
        gst_discoverer_new(15U * GST_SECOND, &rawErr)};
    const std::unique_ptr<GError, GErrorDeleter> initErr{rawErr};
    if (!disc) {
        return ProbeError::IoError;
    }

    const std::string pathStr{path};
    GError* uriErrRaw{nullptr};
    const std::unique_ptr<gchar, GCharDeleter> uri{gst_filename_to_uri(pathStr.c_str(), &uriErrRaw)};
    const std::unique_ptr<GError, GErrorDeleter> uriErr{uriErrRaw};
    if (!uri) {
        return ProbeError::IoError;
    }

    GError* runErrRaw{nullptr};
    const std::unique_ptr<GstDiscovererInfo, GObjectDeleter> info{
        gst_discoverer_discover_uri(disc.get(), uri.get(), &runErrRaw)};
    const std::unique_ptr<GError, GErrorDeleter> runErr{runErrRaw};
    if (!info || gst_discoverer_info_get_result(info.get()) != GST_DISCOVERER_OK) {
        return ProbeError::UnsupportedFormat;
    }

    const GstClockTime durNs{gst_discoverer_info_get_duration(info.get())};
    if (durNs != GST_CLOCK_TIME_NONE) {
        outInfo.durationMs = static_cast<std::uint64_t>(durNs) / 1000000ULL;
    }

    if (GstDiscovererStreamInfo* const rootStream{gst_discoverer_info_get_stream_info(info.get())}) {
        const std::unique_ptr<GstCaps, GstCapsDeleter> rootCaps{
            gst_discoverer_stream_info_get_caps(rootStream)};
        outInfo.container = capsCodecSlug(rootCaps.get());
        gst_discoverer_stream_info_unref(rootStream);
    }

    GList* const videoList{gst_discoverer_info_get_video_streams(info.get())};
    if (videoList != nullptr && videoList->data != nullptr) {
        auto* const vInfo{static_cast<GstDiscovererVideoInfo*>(videoList->data)};
        outInfo.width = static_cast<std::uint32_t>(gst_discoverer_video_info_get_width(vInfo));
        outInfo.height = static_cast<std::uint32_t>(gst_discoverer_video_info_get_height(vInfo));
        const guint fpsN{gst_discoverer_video_info_get_framerate_num(vInfo)};
        const guint fpsD{gst_discoverer_video_info_get_framerate_denom(vInfo)};
        if (fpsN > 0U && fpsD > 0U) {
            outInfo.frameRateFps = static_cast<double>(fpsN) / static_cast<double>(fpsD);
        }
        const guint parN{gst_discoverer_video_info_get_par_num(vInfo)};
        const guint parD{gst_discoverer_video_info_get_par_denom(vInfo)};
        if (outInfo.width > 0U && outInfo.height > 0U) {
            const double par{(parN > 0U && parD > 0U)
                                 ? (static_cast<double>(parN) / static_cast<double>(parD))
                                 : 1.0};
            outInfo.aspectRatio =
                (static_cast<double>(outInfo.width) * par) / static_cast<double>(outInfo.height);
        }
        const guint depth{gst_discoverer_video_info_get_depth(vInfo)};
        if (depth >= 8U && depth <= 16U) {
            outInfo.videoBitDepth = static_cast<std::uint8_t>(depth);
        }
        const guint vBr{gst_discoverer_video_info_get_bitrate(vInfo)};
        if (vBr > 0U) {
            outInfo.overallBitrateKbps = static_cast<std::uint32_t>(vBr / 1000U);
        }
        const std::unique_ptr<GstCaps, GstCapsDeleter> vCaps{
            gst_discoverer_stream_info_get_caps(GST_DISCOVERER_STREAM_INFO(vInfo))};
        outInfo.videoCodec = capsCodecSlug(vCaps.get());
        if (vCaps && gst_caps_get_size(vCaps.get()) > 0U) {
            const GstStructure* const st{gst_caps_get_structure(vCaps.get(), 0U)};
            if (st != nullptr) {
                const char* const mv{gst_structure_get_string(st, "multiview-mode")};
                if (mv != nullptr) {
                    outInfo.stereo3D = mapGstMultiview(mv);
                }
            }
        }
    }
    gst_discoverer_stream_info_list_free(videoList);

    GList* const audioList{gst_discoverer_info_get_audio_streams(info.get())};
    for (GList* it{audioList};
         it != nullptr && outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind;
         it = it->next) {
        auto* const aInfo{static_cast<GstDiscovererAudioInfo*>(it->data)};
        if (aInfo == nullptr) {
            continue;
        }
        AudioStreamInfo a{};
        const std::unique_ptr<GstCaps, GstCapsDeleter> aCaps{
            gst_discoverer_stream_info_get_caps(GST_DISCOVERER_STREAM_INFO(aInfo))};
        a.codec = capsCodecSlug(aCaps.get());
        const char* const lang{gst_discoverer_audio_info_get_language(aInfo)};
        if (lang != nullptr) {
            a.language = lang;
        }
        const guint ch{gst_discoverer_audio_info_get_channels(aInfo)};
        a.channels = (ch <= 16U) ? static_cast<std::uint8_t>(ch) : 0U;
        a.sampleRateHz = static_cast<std::uint32_t>(gst_discoverer_audio_info_get_sample_rate(aInfo));
        a.bitrateKbps = static_cast<std::uint32_t>(gst_discoverer_audio_info_get_bitrate(aInfo) / 1000U);
        a.isDefault = outInfo.audioStreams.empty();
        if (outInfo.audioCodec.empty()) {
            outInfo.audioCodec = a.codec;
            outInfo.audioChannels = a.channels;
            outInfo.sampleRateHz = a.sampleRateHz;
            outInfo.bitrateKbps = a.bitrateKbps;
        }
        outInfo.audioStreams.push_back(std::move(a));
    }
    gst_discoverer_stream_info_list_free(audioList);

    GList* const subList{gst_discoverer_info_get_subtitle_streams(info.get())};
    for (GList* it{subList};
         it != nullptr && outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind;
         it = it->next) {
        auto* const sInfo{static_cast<GstDiscovererSubtitleInfo*>(it->data)};
        if (sInfo == nullptr) {
            continue;
        }
        SubtitleStreamInfo s{};
        const std::unique_ptr<GstCaps, GstCapsDeleter> sCaps{
            gst_discoverer_stream_info_get_caps(GST_DISCOVERER_STREAM_INFO(sInfo))};
        s.codec = capsCodecSlug(sCaps.get());
        const char* const lang{gst_discoverer_subtitle_info_get_language(sInfo)};
        if (lang != nullptr) {
            s.language = lang;
        }
        s.isDefault = outInfo.subtitleStreams.empty();
        outInfo.subtitleStreams.push_back(std::move(s));
    }
    gst_discoverer_stream_info_list_free(subList);
    return ProbeError::Ok;
#else
    (void)fs;
    (void)path;
    return ProbeError::UnsupportedFormat;
#endif
}

} // namespace tfm::media
