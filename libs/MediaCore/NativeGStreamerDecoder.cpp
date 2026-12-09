/// @file NativeGStreamerDecoder.cpp
/// @brief Implementation of programmatic in-process GStreamer 1.0 (appsink) IMediaDecoder.
#include "NativeGStreamerDecoder.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IMediaDecoder.h"
#include "PerceptualHash.h"

#if defined(TFM_HAS_GSTREAMER)
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#endif

namespace tfm::media {

#if defined(TFM_HAS_GSTREAMER)

namespace {

void ensureGstInit() {
    static std::once_flag initOnce{};
    std::call_once(initOnce, []() {
        gst_init(nullptr, nullptr);
    });
}

class GstPipelineGuard final {
public:
    explicit GstPipelineGuard(GstElement* el = nullptr) noexcept : el_{el} {}
    ~GstPipelineGuard() {
        if (el_ != nullptr) {
            (void)gst_element_set_state(el_, GST_STATE_NULL);
            gst_object_unref(el_);
        }
    }
    GstPipelineGuard(const GstPipelineGuard&) = delete;
    GstPipelineGuard& operator=(const GstPipelineGuard&) = delete;

    [[nodiscard]] GstElement* get() const noexcept { return el_; }

private:
    GstElement* el_{nullptr};
};

class GstSampleGuard final {
public:
    explicit GstSampleGuard(GstSample* s = nullptr) noexcept : sample_{s} {}
    ~GstSampleGuard() {
        if (sample_ != nullptr) {
            gst_sample_unref(sample_);
        }
    }
    GstSampleGuard(const GstSampleGuard&) = delete;
    GstSampleGuard& operator=(const GstSampleGuard&) = delete;

    [[nodiscard]] GstSample* get() const noexcept { return sample_; }

private:
    GstSample* sample_{nullptr};
};

struct PadLinkCtx final {
    GstElement* target{nullptr};
    const char* mediaPrefix{nullptr};
};

void onDecodebinPadAdded(GstElement* /*src*/, GstPad* newPad, gpointer userData) {
    const auto* const ctx{static_cast<const PadLinkCtx*>(userData)};
    if ((ctx == nullptr) || (ctx->target == nullptr) || (ctx->mediaPrefix == nullptr)) {
        return;
    }

    GstPad* const sinkPad{gst_element_get_static_pad(ctx->target, "sink")};
    if (sinkPad == nullptr) {
        return;
    }
    if (gst_pad_is_linked(sinkPad) != FALSE) {
        gst_object_unref(sinkPad);
        return;
    }

    GstCaps* const padCaps{gst_pad_get_current_caps(newPad)};
    if (padCaps != nullptr) {
        const GstStructure* const st{gst_caps_get_structure(padCaps, 0U)};
        const char* const name{(st != nullptr) ? gst_structure_get_name(st) : nullptr};
        const std::size_t prefixLen{std::strlen(ctx->mediaPrefix)};
        if ((name != nullptr) && (std::strncmp(name, ctx->mediaPrefix, prefixLen) == 0)) {
            (void)gst_pad_link(newPad, sinkPad);
        }
        gst_caps_unref(padCaps);
    }
    gst_object_unref(sinkPad);
}

void appendLeS16(const std::uint8_t* raw,
                 std::size_t byteLen,
                 std::size_t maxSamples,
                 std::vector<std::int16_t>& outSamples) {
    const std::size_t avail{byteLen / 2U};
    const std::size_t rem{(outSamples.size() < maxSamples) ? (maxSamples - outSamples.size()) : 0U};
    const std::size_t take{(avail < rem) ? avail : rem};
    const std::size_t base{outSamples.size()};
    outSamples.resize(base + take);
    for (std::size_t i{0U}; i < take; ++i) {
        const std::uint16_t u16{static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(raw[i * 2U]) |
            (static_cast<std::uint16_t>(raw[(i * 2U) + 1U]) << 8U))};
        std::int16_t s16{0};
        std::memcpy(&s16, &u16, sizeof(s16));
        outSamples[base + i] = s16;
    }
}

} // namespace

bool NativeGStreamerDecoder::isAvailable() const noexcept {
    return true;
}

std::string_view NativeGStreamerDecoder::backendName() const noexcept {
    return "gstreamer-native";
}

DecodeError NativeGStreamerDecoder::decodeVideoFrames(
    std::string_view path,
    const std::vector<std::uint64_t>& timestampsMs,
    const tfm::file::CancelToken& cancel,
    std::vector<VideoFrame32>& outFrames) const {
    outFrames.clear();
    if (path.empty() || (path.find('\0') != std::string_view::npos)) {
        return DecodeError::IoError;
    }
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }
    if (timestampsMs.empty()) {
        return DecodeError::Ok;
    }

    ensureGstInit();

    GstPipelineGuard pipeline{gst_pipeline_new("tfm-vid-fp")};
    GstElement* const src{gst_element_factory_make("filesrc", "src")};
    GstElement* const dec{gst_element_factory_make("decodebin", "dec")};
    GstElement* const conv{gst_element_factory_make("videoconvert", "conv")};
    GstElement* const scale{gst_element_factory_make("videoscale", "scale")};
    GstElement* const capsf{gst_element_factory_make("capsfilter", "capsf")};
    GstElement* const sink{gst_element_factory_make("appsink", "sink")};
    if (!pipeline.get() || (src == nullptr) || (dec == nullptr) || (conv == nullptr) ||
        (scale == nullptr) || (capsf == nullptr) || (sink == nullptr)) {
        return DecodeError::Unavailable;
    }

    const std::string pathStr{path};
    g_object_set(src, "location", pathStr.c_str(), nullptr);

    GstCaps* const caps{gst_caps_new_simple(
        "video/x-raw",
        "format", G_TYPE_STRING, "GRAY8",
        "width", G_TYPE_INT, static_cast<int>(kVideoHashWidth),
        "height", G_TYPE_INT, static_cast<int>(kVideoHashHeight),
        nullptr)};
    g_object_set(capsf, "caps", caps, nullptr);
    gst_caps_unref(caps);

    g_object_set(sink, "sync", FALSE, "max-buffers", 2U, "drop", FALSE, nullptr);

    gst_bin_add_many(reinterpret_cast<GstBin*>(pipeline.get()),
                     src, dec, conv, scale, capsf, sink, nullptr);
    if ((gst_element_link(src, dec) == FALSE) ||
        (gst_element_link_many(conv, scale, capsf, sink, nullptr) == FALSE)) {
        return DecodeError::IoError;
    }

    PadLinkCtx linkCtx{conv, "video/"};
    (void)g_signal_connect(dec, "pad-added",
                           reinterpret_cast<GCallback>(onDecodebinPadAdded), &linkCtx);

    const GstStateChangeReturn stRet{gst_element_set_state(pipeline.get(), GST_STATE_PAUSED)};
    if (stRet == GST_STATE_CHANGE_FAILURE) {
        return DecodeError::IoError;
    }
    const GstStateChangeReturn prerollRet{
        gst_element_get_state(pipeline.get(), nullptr, nullptr, 5U * GST_SECOND)};
    if (prerollRet == GST_STATE_CHANGE_FAILURE) {
        return DecodeError::MalformedStream;
    }

    auto* const appSink{reinterpret_cast<GstAppSink*>(sink)};
    const std::size_t cap{std::min<std::size_t>(timestampsMs.size(), kMaxVideoFpFrames)};
    outFrames.reserve(cap);

    for (std::size_t i{0U}; i < cap; ++i) {
        if (cancel.isCanceled()) {
            outFrames.clear();
            return DecodeError::Canceled;
        }
        const gint64 seekNs{static_cast<gint64>(timestampsMs[i]) * static_cast<gint64>(GST_MSECOND)};
        const gboolean seekOk{gst_element_seek_simple(
            pipeline.get(),
            GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT),
            seekNs)};
        if (seekOk == FALSE) {
            continue;
        }

        const GstSampleGuard sample{gst_app_sink_try_pull_preroll(appSink, 3U * GST_SECOND)};
        if (sample.get() == nullptr) {
            continue;
        }
        GstBuffer* const buf{gst_sample_get_buffer(sample.get())};
        if (buf == nullptr) {
            continue;
        }
        GstMapInfo mapInfo{};
        if (gst_buffer_map(buf, &mapInfo, GST_MAP_READ) != FALSE) {
            if (mapInfo.size >= kVideoHashPixels) {
                VideoFrame32 frame{};
                frame.timestampMs = timestampsMs[i];
                std::memcpy(frame.gray.data(), mapInfo.data, kVideoHashPixels);
                outFrames.push_back(frame);
            }
            gst_buffer_unmap(buf, &mapInfo);
        }
    }

    return outFrames.empty() ? DecodeError::MalformedStream : DecodeError::Ok;
}

DecodeError NativeGStreamerDecoder::decodeAudioPcm(
    std::string_view path,
    std::uint32_t maxDurationSec,
    const tfm::file::CancelToken& cancel,
    AudioPcmBuffer& outPcm) const {
    outPcm = AudioPcmBuffer{};
    if (path.empty() || (path.find('\0') != std::string_view::npos)) {
        return DecodeError::IoError;
    }
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    ensureGstInit();

    GstPipelineGuard pipeline{gst_pipeline_new("tfm-aud-fp")};
    GstElement* const src{gst_element_factory_make("filesrc", "src")};
    GstElement* const dec{gst_element_factory_make("decodebin", "dec")};
    GstElement* const conv{gst_element_factory_make("audioconvert", "conv")};
    GstElement* const resamp{gst_element_factory_make("audioresample", "resamp")};
    GstElement* const capsf{gst_element_factory_make("capsfilter", "capsf")};
    GstElement* const sink{gst_element_factory_make("appsink", "sink")};
    if (!pipeline.get() || (src == nullptr) || (dec == nullptr) || (conv == nullptr) ||
        (resamp == nullptr) || (capsf == nullptr) || (sink == nullptr)) {
        return DecodeError::Unavailable;
    }

    const std::string pathStr{path};
    g_object_set(src, "location", pathStr.c_str(), nullptr);

    GstCaps* const caps{gst_caps_new_simple(
        "audio/x-raw",
        "format", G_TYPE_STRING, "S16LE",
        "channels", G_TYPE_INT, 1,
        "rate", G_TYPE_INT, static_cast<int>(kAudioSampleRateHz),
        nullptr)};
    g_object_set(capsf, "caps", caps, nullptr);
    gst_caps_unref(caps);

    g_object_set(sink, "sync", FALSE, "max-buffers", 8U, "drop", FALSE, nullptr);

    gst_bin_add_many(reinterpret_cast<GstBin*>(pipeline.get()),
                     src, dec, conv, resamp, capsf, sink, nullptr);
    if ((gst_element_link(src, dec) == FALSE) ||
        (gst_element_link_many(conv, resamp, capsf, sink, nullptr) == FALSE)) {
        return DecodeError::IoError;
    }

    PadLinkCtx linkCtx{conv, "audio/"};
    (void)g_signal_connect(dec, "pad-added",
                           reinterpret_cast<GCallback>(onDecodebinPadAdded), &linkCtx);

    if (gst_element_set_state(pipeline.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        return DecodeError::IoError;
    }

    auto* const appSink{reinterpret_cast<GstAppSink*>(sink)};
    const std::uint32_t maxSec{(maxDurationSec > 0U) ? maxDurationSec : 120U};
    const std::size_t maxSamples{
        static_cast<std::size_t>(maxSec) * static_cast<std::size_t>(kAudioSampleRateHz)};
    outPcm.sampleRateHz = kAudioSampleRateHz;

    while (outPcm.samples.size() < maxSamples) {
        if (cancel.isCanceled()) {
            outPcm.samples.clear();
            return DecodeError::Canceled;
        }
        const GstSampleGuard sample{gst_app_sink_try_pull_sample(appSink, 500U * GST_MSECOND)};
        if (sample.get() == nullptr) {
            if (gst_app_sink_is_eos(appSink) != FALSE) {
                break;
            }
            break;
        }
        GstBuffer* const buf{gst_sample_get_buffer(sample.get())};
        if (buf == nullptr) {
            continue;
        }
        GstMapInfo mapInfo{};
        if (gst_buffer_map(buf, &mapInfo, GST_MAP_READ) != FALSE) {
            appendLeS16(mapInfo.data, mapInfo.size, maxSamples, outPcm.samples);
            gst_buffer_unmap(buf, &mapInfo);
        }
    }

    if (outPcm.samples.empty()) {
        return DecodeError::MalformedStream;
    }
    outPcm.durationMs = (static_cast<std::uint64_t>(outPcm.samples.size()) * 1000U) /
                        static_cast<std::uint64_t>(kAudioSampleRateHz);
    return DecodeError::Ok;
}

#else

bool NativeGStreamerDecoder::isAvailable() const noexcept {
    return false;
}

std::string_view NativeGStreamerDecoder::backendName() const noexcept {
    return "gstreamer-native";
}

DecodeError NativeGStreamerDecoder::decodeVideoFrames(
    std::string_view /*path*/,
    const std::vector<std::uint64_t>& /*timestampsMs*/,
    const tfm::file::CancelToken& /*cancel*/,
    std::vector<VideoFrame32>& outFrames) const {
    outFrames.clear();
    return DecodeError::Unavailable;
}

DecodeError NativeGStreamerDecoder::decodeAudioPcm(
    std::string_view /*path*/,
    std::uint32_t /*maxDurationSec*/,
    const tfm::file::CancelToken& /*cancel*/,
    AudioPcmBuffer& outPcm) const {
    outPcm = AudioPcmBuffer{};
    return DecodeError::Unavailable;
}

#endif

} // namespace tfm::media
