/// @file StillFrameGrabber.cpp
/// @brief Implementation of 4-backend (FFmpeg & GStreamer, programmatic & CLI) still/thumb frame-grabber.
#include "StillFrameGrabber.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <array>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CancelToken.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "ProcessPipe.h"

#if defined(TFM_HAS_FFMPEG)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#endif

#if defined(TFM_HAS_GSTREAMER)
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#endif

namespace tfm::media {

namespace {

std::string formatSec(std::uint64_t ms) {
    const std::uint64_t sec{ms / 1000ULL};
    const std::uint64_t frac{ms % 1000ULL};
    std::string out{std::to_string(sec)};
    out.push_back('.');
    if (frac < 100ULL) {
        out.push_back('0');
    }
    if (frac < 10ULL) {
        out.push_back('0');
    }
    out.append(std::to_string(frac));
    return out;
}

std::uint32_t readBe32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) |
           (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) |
           static_cast<std::uint32_t>(p[3]);
}

StillGrabError grabNativeFfmpeg(std::string_view videoPath,
                                std::uint64_t timestampMs,
                                const StillGrabOpts& opts,
                                const tfm::file::CancelToken& cancel,
                                std::vector<std::uint8_t>& outBytes,
                                std::uint32_t& outW,
                                std::uint32_t& outH) {
#if defined(TFM_HAS_FFMPEG)
    if (cancel.isCanceled()) {
        return StillGrabError::Canceled;
    }
    struct FmtDel final {
        void operator()(AVFormatContext* c) const noexcept {
            if (c != nullptr) {
                avformat_close_input(&c);
            }
        }
    };
    struct CodecDel final {
        void operator()(AVCodecContext* c) const noexcept {
            if (c != nullptr) {
                avcodec_free_context(&c);
            }
        }
    };
    struct FrameDel final {
        void operator()(AVFrame* f) const noexcept {
            if (f != nullptr) {
                av_frame_free(&f);
            }
        }
    };
    struct PktDel final {
        void operator()(AVPacket* p) const noexcept {
            if (p != nullptr) {
                av_packet_free(&p);
            }
        }
    };
    struct SwsDel final {
        void operator()(SwsContext* s) const noexcept {
            if (s != nullptr) {
                sws_freeContext(s);
            }
        }
    };

    const std::string pathStr{videoPath};
    AVFormatContext* rawFmt{nullptr};
    if (avformat_open_input(&rawFmt, pathStr.c_str(), nullptr, nullptr) != 0 || rawFmt == nullptr) {
        return StillGrabError::IoError;
    }
    const std::unique_ptr<AVFormatContext, FmtDel> fmt{rawFmt};
    if (avformat_find_stream_info(fmt.get(), nullptr) < 0) {
        return StillGrabError::IoError;
    }
    const int vIdx{av_find_best_stream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0)};
    if (vIdx < 0) {
        return StillGrabError::IoError;
    }
    AVStream* const st{fmt->streams[vIdx]};
    const AVCodec* const dec{avcodec_find_decoder(st->codecpar->codec_id)};
    if (dec == nullptr) {
        return StillGrabError::Unavailable;
    }
    const std::unique_ptr<AVCodecContext, CodecDel> dctx{avcodec_alloc_context3(dec)};
    if (!dctx || avcodec_parameters_to_context(dctx.get(), st->codecpar) < 0 ||
        avcodec_open2(dctx.get(), dec, nullptr) < 0) {
        return StillGrabError::IoError;
    }

    const std::int64_t targetPts{av_rescale_q(
        static_cast<std::int64_t>(timestampMs), AVRational{1, 1000}, st->time_base)};
    (void)av_seek_frame(fmt.get(), vIdx, targetPts, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(dctx.get());

    const std::unique_ptr<AVFrame, FrameDel> decFrame{av_frame_alloc()};
    const std::unique_ptr<AVPacket, PktDel> pkt{av_packet_alloc()};
    if (!decFrame || !pkt) {
        return StillGrabError::IoError;
    }

    bool gotFrame{false};
    int reads{0};
    while (!gotFrame && reads < 200 && av_read_frame(fmt.get(), pkt.get()) >= 0) {
        ++reads;
        if (cancel.isCanceled()) {
            av_packet_unref(pkt.get());
            return StillGrabError::Canceled;
        }
        if (pkt->stream_index == vIdx && avcodec_send_packet(dctx.get(), pkt.get()) >= 0) {
            if (avcodec_receive_frame(dctx.get(), decFrame.get()) == 0) {
                gotFrame = true;
            }
        }
        av_packet_unref(pkt.get());
    }
    if (!gotFrame || decFrame->width <= 0 || decFrame->height <= 0) {
        return StillGrabError::IoError;
    }

    std::uint32_t dstW{0U};
    std::uint32_t dstH{0U};
    if (!StillFrameGrabber::computeScaledDims(
            static_cast<std::uint32_t>(decFrame->width),
            static_cast<std::uint32_t>(decFrame->height),
            opts.maxWidth, opts.maxHeight, dstW, dstH)) {
        return StillGrabError::IoError;
    }

    const AVCodecID encId{(opts.format == StillImageFormat::Png) ? AV_CODEC_ID_PNG : AV_CODEC_ID_MJPEG};
    const AVPixelFormat encPix{(opts.format == StillImageFormat::Png) ? AV_PIX_FMT_RGB24 : AV_PIX_FMT_YUVJ420P};
    const AVCodec* const enc{avcodec_find_encoder(encId)};
    if (enc == nullptr) {
        return StillGrabError::Unavailable;
    }
    const std::unique_ptr<AVCodecContext, CodecDel> ectx{avcodec_alloc_context3(enc)};
    if (!ectx) {
        return StillGrabError::IoError;
    }
    ectx->width = static_cast<int>(dstW);
    ectx->height = static_cast<int>(dstH);
    ectx->pix_fmt = encPix;
    ectx->time_base = AVRational{1, 25};
    if (opts.format == StillImageFormat::Jpeg) {
        const std::uint8_t clampedQ{std::clamp<std::uint8_t>(opts.jpegQuality, 1U, 100U)};
        ectx->flags |= AV_CODEC_FLAG_QSCALE;
        ectx->global_quality = FF_QP2LAMBDA * static_cast<int>(1 + ((100 - clampedQ) * 30) / 100);
    }
    if (avcodec_open2(ectx.get(), enc, nullptr) < 0) {
        return StillGrabError::IoError;
    }

    const std::unique_ptr<AVFrame, FrameDel> encFrame{av_frame_alloc()};
    const std::unique_ptr<SwsContext, SwsDel> sws{sws_getContext(
        decFrame->width, decFrame->height, static_cast<AVPixelFormat>(decFrame->format),
        ectx->width, ectx->height, encPix, SWS_BILINEAR, nullptr, nullptr, nullptr)};
    if (!encFrame || !sws) {
        return StillGrabError::IoError;
    }
    encFrame->format = encPix;
    encFrame->width = ectx->width;
    encFrame->height = ectx->height;
    if (av_frame_get_buffer(encFrame.get(), 32) < 0) {
        return StillGrabError::IoError;
    }
    (void)sws_scale(sws.get(), decFrame->data, decFrame->linesize, 0,
                    decFrame->height, encFrame->data, encFrame->linesize);
    encFrame->pts = 0;

    const std::unique_ptr<AVPacket, PktDel> outPkt{av_packet_alloc()};
    if (!outPkt || avcodec_send_frame(ectx.get(), encFrame.get()) < 0 ||
        avcodec_receive_packet(ectx.get(), outPkt.get()) < 0) {
        return StillGrabError::MalformedImage;
    }
    if (outPkt->size <= 0 || static_cast<std::size_t>(outPkt->size) > StillFrameGrabber::kMaxImageBytes) {
        return StillGrabError::MalformedImage;
    }
    outBytes.assign(outPkt->data, outPkt->data + outPkt->size);
    outW = dstW;
    outH = dstH;
    return StillGrabError::Ok;
#else
    (void)videoPath;
    (void)timestampMs;
    (void)opts;
    (void)cancel;
    (void)outBytes;
    (void)outW;
    (void)outH;
    return StillGrabError::Unavailable;
#endif
}

StillGrabError grabNativeGStreamer(std::string_view videoPath,
                                   std::uint64_t timestampMs,
                                   const StillGrabOpts& opts,
                                   const tfm::file::CancelToken& cancel,
                                   std::vector<std::uint8_t>& outBytes,
                                   std::uint32_t& outW,
                                   std::uint32_t& outH) {
#if defined(TFM_HAS_GSTREAMER)
    if (cancel.isCanceled()) {
        return StillGrabError::Canceled;
    }
    static std::once_flag gstFlag{};
    std::call_once(gstFlag, []() {
        int argc{0};
        char** argv{nullptr};
        gst_init(&argc, &argv);
    });
    struct GstElemDel final {
        void operator()(GstElement* e) const noexcept {
            if (e != nullptr) {
                gst_element_set_state(e, GST_STATE_NULL);
                gst_object_unref(e);
            }
        }
    };
    const std::string encElem{(opts.format == StillImageFormat::Png)
                                  ? std::string{"pngenc snapshot=true"}
                                  : ("jpegenc snapshot=true quality=" +
                                     std::to_string(static_cast<unsigned>(
                                         std::clamp<std::uint8_t>(opts.jpegQuality, 1U, 100U))))};
    const std::string desc{
        "filesrc name=src ! decodebin ! videoconvert ! videoscale ! " + encElem +
        " ! appsink name=sink sync=false max-buffers=1 drop=true"};
    GError* rawErr{nullptr};
    const std::unique_ptr<GstElement, GstElemDel> pipe{gst_parse_launch(desc.c_str(), &rawErr)};
    if (rawErr != nullptr) {
        g_error_free(rawErr);
    }
    if (!pipe) {
        return StillGrabError::IoError;
    }
    GstElement* const src{gst_bin_get_by_name(GST_BIN(pipe.get()), "src")};
    GstElement* const sink{gst_bin_get_by_name(GST_BIN(pipe.get()), "sink")};
    if (src == nullptr || sink == nullptr) {
        if (src != nullptr) {
            gst_object_unref(src);
        }
        if (sink != nullptr) {
            gst_object_unref(sink);
        }
        return StillGrabError::IoError;
    }
    const std::string pathStr{videoPath};
    g_object_set(G_OBJECT(src), "location", pathStr.c_str(), nullptr);
    gst_object_unref(src);

    gst_element_set_state(pipe.get(), GST_STATE_PAUSED);
    (void)gst_element_get_state(pipe.get(), nullptr, nullptr, 5U * GST_SECOND);
    if (timestampMs > 0U) {
        const gint64 ns{static_cast<gint64>(timestampMs) * GST_MSECOND};
        (void)gst_element_seek_simple(
            pipe.get(), GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT), ns);
    }

    GstSample* const sample{gst_app_sink_try_pull_preroll(GST_APP_SINK(sink), 5U * GST_SECOND)};
    gst_object_unref(sink);
    if (sample == nullptr) {
        return StillGrabError::IoError;
    }
    GstBuffer* const buf{gst_sample_get_buffer(sample)};
    GstCaps* const caps{gst_sample_get_caps(sample)};
    if (caps != nullptr && gst_caps_get_size(caps) > 0U) {
        const GstStructure* const st{gst_caps_get_structure(caps, 0U)};
        gint w{0};
        gint h{0};
        if (gst_structure_get_int(st, "width", &w) && w > 0) {
            outW = static_cast<std::uint32_t>(w);
        }
        if (gst_structure_get_int(st, "height", &h) && h > 0) {
            outH = static_cast<std::uint32_t>(h);
        }
    }
    StillGrabError err{StillGrabError::MalformedImage};
    GstMapInfo map{};
    if (buf != nullptr && gst_buffer_map(buf, &map, GST_MAP_READ)) {
        if (map.size > 0U && map.size <= StillFrameGrabber::kMaxImageBytes) {
            outBytes.assign(map.data, map.data + map.size);
            err = StillGrabError::Ok;
        }
        gst_buffer_unmap(buf, &map);
    }
    gst_sample_unref(sample);
    return err;
#else
    (void)videoPath;
    (void)timestampMs;
    (void)opts;
    (void)cancel;
    (void)outBytes;
    (void)outW;
    (void)outH;
    return StillGrabError::Unavailable;
#endif
}

StillGrabError grabExternalFfmpeg(std::string_view videoPath,
                                  std::uint64_t timestampMs,
                                  const StillGrabOpts& opts,
                                  const tfm::file::CancelToken& cancel,
                                  std::vector<std::uint8_t>& outBytes) {
    if (cancel.isCanceled()) {
        return StillGrabError::Canceled;
    }
    std::string exePath{};
    const std::string_view query{
        opts.ffmpegBinary.empty() ? std::string_view{"ffmpeg"} : std::string_view{opts.ffmpegBinary}};
    if (!findExecutableInPath(query, exePath)) {
        return StillGrabError::Unavailable;
    }

    std::vector<std::string> argv{
        exePath,
        "-hide_banner",
        "-loglevel", "error",
        "-ss", formatSec(timestampMs),
        "-i", std::string{videoPath},
        "-frames:v", "1"
    };
    if (opts.maxWidth > 0U && opts.maxHeight > 0U) {
        argv.emplace_back("-vf");
        argv.push_back("scale='min(" + std::to_string(opts.maxWidth) +
                       ",iw)':'min(" + std::to_string(opts.maxHeight) +
                       ",ih)':force_original_aspect_ratio=decrease");
    }
    argv.emplace_back("-f");
    argv.emplace_back("image2pipe");
    argv.emplace_back("-vcodec");
    argv.emplace_back((opts.format == StillImageFormat::Png) ? "png" : "mjpeg");
    if (opts.format == StillImageFormat::Jpeg) {
        const std::uint8_t clampedQ{std::clamp<std::uint8_t>(opts.jpegQuality, 1U, 100U)};
        const int qv{1 + ((100 - static_cast<int>(clampedQ)) * 30) / 100};
        argv.emplace_back("-q:v");
        argv.push_back(std::to_string(qv));
    }
    argv.emplace_back("-");

    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = opts.timeoutMs;
    pipeOpts.maxStdoutBytes = StillFrameGrabber::kMaxImageBytes;
    const DecodeError decErr{runProcessPipe(argv, pipeOpts, cancel, outBytes)};
    if (decErr == DecodeError::Canceled) {
        return StillGrabError::Canceled;
    }
    if (decErr == DecodeError::Timeout) {
        return StillGrabError::Timeout;
    }
    if (decErr != DecodeError::Ok || outBytes.empty()) {
        return StillGrabError::IoError;
    }
    return StillGrabError::Ok;
}

StillGrabError grabExternalGStreamer(std::string_view videoPath,
                                     const StillGrabOpts& opts,
                                     const tfm::file::CancelToken& cancel,
                                     std::vector<std::uint8_t>& outBytes) {
    if (cancel.isCanceled()) {
        return StillGrabError::Canceled;
    }
    std::string exePath{};
    const std::string_view query{
        opts.gstLaunchBinary.empty() ? std::string_view{"gst-launch-1.0"}
                                     : std::string_view{opts.gstLaunchBinary}};
    if (!findExecutableInPath(query, exePath)) {
        return StillGrabError::Unavailable;
    }

    const std::string encName{(opts.format == StillImageFormat::Png) ? "pngenc" : "jpegenc"};
    const std::vector<std::string> argv{
        exePath, "-q",
        "filesrc", "location=" + std::string{videoPath}, "!",
        "decodebin", "!",
        "videoconvert", "!",
        "videoscale", "!",
        encName, "!",
        "fdsink", "fd=1"
    };
    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = opts.timeoutMs;
    pipeOpts.maxStdoutBytes = std::min<std::size_t>(StillFrameGrabber::kMaxImageBytes, 4U * 1024U * 1024U);
    pipeOpts.stopOnCap = true;

    std::vector<std::uint8_t> rawStream{};
    const DecodeError decErr{runProcessPipe(argv, pipeOpts, cancel, rawStream)};
    if (decErr == DecodeError::Canceled) {
        return StillGrabError::Canceled;
    }
    if (decErr == DecodeError::Timeout) {
        return StillGrabError::Timeout;
    }
    if (decErr != DecodeError::Ok || rawStream.empty()) {
        return StillGrabError::IoError;
    }
    return StillFrameGrabber::extractFirstImage(rawStream.data(), rawStream.size(), opts.format, outBytes)
               ? StillGrabError::Ok
               : StillGrabError::MalformedImage;
}

} // namespace

std::string_view StillFrameGrabber::stillBackendName(StillGrabBackend backend) noexcept {
    switch (backend) {
        case StillGrabBackend::Auto:
            return "auto";
        case StillGrabBackend::NativeFfmpeg:
            return "native-ffmpeg";
        case StillGrabBackend::NativeGStreamer:
            return "native-gstreamer";
        case StillGrabBackend::ExternalFfmpeg:
            return "ffmpeg-cli";
        case StillGrabBackend::ExternalGStreamer:
            return "gstreamer-cli";
    }
    return "auto";
}

bool StillFrameGrabber::parseStillBackend(std::string_view text,
                                          StillGrabBackend& outBackend) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "auto")) {
        outBackend = StillGrabBackend::Auto;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "native-ffmpeg") ||
        tfm::file::equalsIgnoreCase(text, "libav")) {
        outBackend = StillGrabBackend::NativeFfmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "native-gstreamer") ||
        tfm::file::equalsIgnoreCase(text, "gst")) {
        outBackend = StillGrabBackend::NativeGStreamer;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "ffmpeg-cli") ||
        tfm::file::equalsIgnoreCase(text, "ffmpeg")) {
        outBackend = StillGrabBackend::ExternalFfmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "gstreamer-cli") ||
        tfm::file::equalsIgnoreCase(text, "gst-launch")) {
        outBackend = StillGrabBackend::ExternalGStreamer;
        return true;
    }
    return false;
}

bool StillFrameGrabber::isSafeOutputPath(std::string_view path) noexcept {
    if (path.empty() || path.find('\0') != std::string_view::npos) {
        return false;
    }
    std::size_t pos{0U};
    while (pos < path.size()) {
        std::size_t sep{path.find_first_of("/\\", pos)};
        if (sep == std::string_view::npos) {
            sep = path.size();
        }
        const std::string_view seg{path.substr(pos, sep - pos)};
        if (seg == "..") {
            return false;
        }
        pos = (sep < path.size()) ? (sep + 1U) : path.size();
    }
    return true;
}

std::vector<std::uint64_t> StillFrameGrabber::planStillTimestamps(std::uint64_t durationMs,
                                                                  std::size_t count) {
    const std::size_t clamped{std::clamp<std::size_t>(count, 1U, kMaxBatchCount)};
    std::vector<std::uint64_t> out{};
    out.reserve(clamped);
    if (durationMs < 2000ULL) {
        for (std::size_t i{0U}; i < clamped; ++i) {
            out.push_back(0ULL);
        }
        return out;
    }
    if (clamped == 1U) {
        out.push_back(durationMs / 2ULL);
        return out;
    }
    const std::uint64_t startMs{(durationMs * 15ULL) / 100ULL};
    const std::uint64_t endMs{(durationMs * 85ULL) / 100ULL};
    const std::uint64_t span{(endMs > startMs) ? (endMs - startMs) : 0ULL};
    for (std::size_t i{0U}; i < clamped; ++i) {
        out.push_back(startMs + ((span * static_cast<std::uint64_t>(i)) /
                                 static_cast<std::uint64_t>(clamped - 1U)));
    }
    return out;
}

bool StillFrameGrabber::computeScaledDims(std::uint32_t srcW,
                                          std::uint32_t srcH,
                                          std::uint32_t maxW,
                                          std::uint32_t maxH,
                                          std::uint32_t& outW,
                                          std::uint32_t& outH) noexcept {
    outW = 0U;
    outH = 0U;
    if (srcW == 0U || srcH == 0U) {
        return false;
    }
    double scale{1.0};
    if (maxW > 0U && srcW > maxW) {
        scale = std::min(scale, static_cast<double>(maxW) / static_cast<double>(srcW));
    }
    if (maxH > 0U && srcH > maxH) {
        scale = std::min(scale, static_cast<double>(maxH) / static_cast<double>(srcH));
    }
    std::uint32_t w{static_cast<std::uint32_t>(std::llround(static_cast<double>(srcW) * scale))};
    std::uint32_t h{static_cast<std::uint32_t>(std::llround(static_cast<double>(srcH) * scale))};
    w = std::max<std::uint32_t>(2U, (w / 2U) * 2U);
    h = std::max<std::uint32_t>(2U, (h / 2U) * 2U);
    outW = w;
    outH = h;
    return true;
}

bool StillFrameGrabber::sniffImageFormat(const std::uint8_t* data,
                                         std::size_t len,
                                         StillImageFormat& outFormat) noexcept {
    if (data == nullptr || len < 3U) {
        return false;
    }
    if (data[0] == 0xFFU && data[1] == 0xD8U && data[2] == 0xFFU) {
        outFormat = StillImageFormat::Jpeg;
        return true;
    }
    if (len >= 8U && data[0] == 0x89U && data[1] == 0x50U && data[2] == 0x4EU &&
        data[3] == 0x47U && data[4] == 0x0DU && data[5] == 0x0AU &&
        data[6] == 0x1AU && data[7] == 0x0AU) {
        outFormat = StillImageFormat::Png;
        return true;
    }
    return false;
}

bool StillFrameGrabber::extractFirstImage(const std::uint8_t* rawBytes,
                                          std::size_t len,
                                          StillImageFormat fmt,
                                          std::vector<std::uint8_t>& outImage) {
    outImage.clear();
    if (rawBytes == nullptr || len < 8U) {
        return false;
    }
    StillImageFormat detected{StillImageFormat::Jpeg};
    if (!sniffImageFormat(rawBytes, len, detected) || detected != fmt) {
        return false;
    }

    if (fmt == StillImageFormat::Jpeg) {
        for (std::size_t i{2U}; (i + 1U) < len; ++i) {
            if (rawBytes[i] == 0xFFU && rawBytes[i + 1U] == 0xD9U) {
                const std::size_t imgLen{i + 2U};
                if (imgLen > kMaxImageBytes) {
                    return false;
                }
                outImage.assign(rawBytes, rawBytes + imgLen);
                return true;
            }
        }
        return false;
    }

    // PNG chunk walk: 8-byte signature followed by [length:4][type:4][data:length][crc:4].
    std::size_t pos{8U};
    while ((pos + 12U) <= len) {
        const std::uint32_t chunkLen{readBe32(rawBytes + pos)};
        const std::uint8_t* const typePtr{rawBytes + pos + 4U};
        if (chunkLen > (len - pos - 12U)) {
            return false;
        }
        const std::size_t nextPos{pos + 12U + static_cast<std::size_t>(chunkLen)};
        if (typePtr[0] == 'I' && typePtr[1] == 'E' && typePtr[2] == 'N' && typePtr[3] == 'D') {
            if (nextPos > kMaxImageBytes) {
                return false;
            }
            outImage.assign(rawBytes, rawBytes + nextPos);
            return true;
        }
        pos = nextPos;
    }
    return false;
}

bool StillFrameGrabber::scoreFrameLuma(const std::uint8_t* gray,
                                       std::uint32_t w,
                                       std::uint32_t h,
                                       double& outMean,
                                       double& outStdDev) noexcept {
    outMean = 0.0;
    outStdDev = 0.0;
    if (gray == nullptr || w == 0U || h == 0U) {
        return false;
    }
    const std::size_t total{static_cast<std::size_t>(w) * static_cast<std::size_t>(h)};
    double sum{0.0};
    double sumSq{0.0};
    for (std::size_t i{0U}; i < total; ++i) {
        const double v{static_cast<double>(gray[i])};
        sum += v;
        sumSq += (v * v);
    }
    const double n{static_cast<double>(total)};
    const double mean{sum / n};
    const double var{std::max(0.0, (sumSq / n) - (mean * mean))};
    outMean = mean;
    outStdDev = std::sqrt(var);
    return true;
}

StillGrabError StillFrameGrabber::grabStill(tfm::file::IFileSystem& fs,
                                            std::string_view videoPath,
                                            std::uint64_t timestampMs,
                                            std::string_view outputPath,
                                            const StillGrabOpts& opts,
                                            const tfm::file::CancelToken& cancel,
                                            StillGrabResult& outResult) {
    outResult = StillGrabResult{};
    if (cancel.isCanceled()) {
        return StillGrabError::Canceled;
    }
    if (!isSafeOutputPath(outputPath) || videoPath.empty()) {
        return StillGrabError::InvalidPath;
    }
    if (opts.collision == StillCollisionPolicy::SkipExisting && fs.exists(outputPath)) {
        return StillGrabError::SkippedExisting;
    }
    if (!fs.exists(videoPath)) {
        return StillGrabError::IoError;
    }

    std::vector<std::uint8_t> imageBytes{};
    std::uint32_t outW{0U};
    std::uint32_t outH{0U};
    StillGrabError err{StillGrabError::Unavailable};
    StillGrabBackend used{opts.backend};

    auto runOne = [&](StillGrabBackend bk) -> StillGrabError {
        imageBytes.clear();
        outW = 0U;
        outH = 0U;
        switch (bk) {
            case StillGrabBackend::NativeFfmpeg:
                return grabNativeFfmpeg(videoPath, timestampMs, opts, cancel, imageBytes, outW, outH);
            case StillGrabBackend::NativeGStreamer:
                return grabNativeGStreamer(videoPath, timestampMs, opts, cancel, imageBytes, outW, outH);
            case StillGrabBackend::ExternalFfmpeg:
                return grabExternalFfmpeg(videoPath, timestampMs, opts, cancel, imageBytes);
            case StillGrabBackend::ExternalGStreamer:
                return grabExternalGStreamer(videoPath, opts, cancel, imageBytes);
            case StillGrabBackend::Auto:
            default:
                return StillGrabError::Unavailable;
        }
    };

    if (opts.backend != StillGrabBackend::Auto) {
        err = runOne(opts.backend);
    } else {
        static constexpr std::array<StillGrabBackend, 4U> kOrder{
            StillGrabBackend::NativeFfmpeg,
            StillGrabBackend::NativeGStreamer,
            StillGrabBackend::ExternalFfmpeg,
            StillGrabBackend::ExternalGStreamer};
        for (const StillGrabBackend cand : kOrder) {
            if (cancel.isCanceled()) {
                return StillGrabError::Canceled;
            }
            const StillGrabError candErr{runOne(cand)};
            if (candErr == StillGrabError::Ok) {
                err = StillGrabError::Ok;
                used = cand;
                break;
            }
            if (candErr == StillGrabError::Canceled) {
                return StillGrabError::Canceled;
            }
            if (err == StillGrabError::Unavailable) {
                err = candErr;
            }
        }
    }

    if (err != StillGrabError::Ok) {
        return err;
    }

    StillImageFormat sniffed{StillImageFormat::Jpeg};
    if (imageBytes.empty() || imageBytes.size() > kMaxImageBytes ||
        !sniffImageFormat(imageBytes.data(), imageBytes.size(), sniffed)) {
        return StillGrabError::MalformedImage;
    }

    const std::size_t slash{outputPath.find_last_of("/\\")};
    if (slash != std::string_view::npos && slash > 0U) {
        const tfm::file::FileError dirErr{fs.createDirs(outputPath.substr(0U, slash))};
        if (dirErr != tfm::file::FileError::Ok) {
            return StillGrabError::IoError;
        }
    }
    if (fs.writeAtomic(outputPath, imageBytes) != tfm::file::FileError::Ok) {
        return StillGrabError::IoError;
    }

    outResult.savedPath = std::string{outputPath};
    outResult.format = sniffed;
    outResult.width = outW;
    outResult.height = outH;
    outResult.bytesWritten = imageBytes.size();
    outResult.backendUsed = std::string{stillBackendName(used)};
    return StillGrabError::Ok;
}

StillGrabError StillFrameGrabber::grabBatch(tfm::file::IFileSystem& fs,
                                            std::string_view videoPath,
                                            std::uint64_t durationMs,
                                            std::size_t count,
                                            std::string_view outputDir,
                                            std::string_view stem,
                                            const StillGrabOpts& opts,
                                            const tfm::file::CancelToken& cancel,
                                            std::vector<StillGrabResult>& outResults) {
    outResults.clear();
    if (!isSafeOutputPath(outputDir) || stem.empty() ||
        stem.find_first_of("/\\") != std::string_view::npos || stem == "..") {
        return StillGrabError::InvalidPath;
    }

    const std::vector<std::uint64_t> timestamps{planStillTimestamps(durationMs, count)};
    const std::string_view ext{(opts.format == StillImageFormat::Png) ? ".png" : ".jpg"};
    std::string dirPrefix{outputDir};
    while (!dirPrefix.empty() && (dirPrefix.back() == '/' || dirPrefix.back() == '\\')) {
        dirPrefix.pop_back();
    }

    for (std::size_t i{0U}; i < timestamps.size(); ++i) {
        if (cancel.isCanceled()) {
            return StillGrabError::Canceled;
        }
        std::string outPath{dirPrefix};
        outPath.push_back('/');
        outPath.append(stem);
        if (timestamps.size() == 1U) {
            outPath.append("-thumb");
        } else {
            outPath.append("-fanart");
            outPath.append(std::to_string(i + 1U));
        }
        outPath.append(ext);

        StillGrabResult one{};
        const StillGrabError err{grabStill(fs, videoPath, timestamps[i], outPath, opts, cancel, one)};
        if (err == StillGrabError::Ok) {
            outResults.push_back(std::move(one));
        } else if (err != StillGrabError::SkippedExisting) {
            return err;
        }
    }
    return StillGrabError::Ok;
}

} // namespace tfm::media
