/// @file AspectRatioDetector.cpp
/// @brief Implementation of 4-backend (FFmpeg & GStreamer, programmatic & CLI) visual aspect ratio detector.
#include "AspectRatioDetector.h"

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
#include "IFileSystem.h"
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

struct CinemaRatioEntry final {
    double ratio;
    std::string_view label;
};

constexpr std::array<CinemaRatioEntry, 11U> kCinemaRatios{{
    {1.33, "1.33:1"},
    {1.37, "1.37:1"},
    {1.66, "1.66:1"},
    {1.78, "1.78:1"},
    {1.85, "1.85:1"},
    {2.00, "2.00:1"},
    {2.20, "2.20:1"},
    {2.35, "2.35:1"},
    {2.39, "2.39:1"},
    {2.40, "2.40:1"},
    {2.76, "2.76:1"}
}};

bool parseU32Token(std::string_view s, std::size_t& pos, std::uint32_t& out) noexcept {
    if (pos >= s.size() || !tfm::file::isAsciiDigit(s[pos])) {
        return false;
    }
    std::uint64_t acc{0U};
    while (pos < s.size() && tfm::file::isAsciiDigit(s[pos])) {
        const std::uint64_t d{static_cast<std::uint64_t>(s[pos++] - '0')};
        acc = (acc * 10ULL) + d;
        if (acc > 0xFFFFFFFFULL) {
            return false;
        }
    }
    out = static_cast<std::uint32_t>(acc);
    return true;
}

double computeSar(const TechInfo& info) noexcept {
    if (info.aspectRatio > 0.0 && info.width > 0U && info.height > 0U) {
        const double pixelRatio{
            static_cast<double>(info.width) / static_cast<double>(info.height)};
        const double sar{info.aspectRatio / pixelRatio};
        if (std::isfinite(sar) && sar > 0.25 && sar < 4.0) {
            return sar;
        }
    }
    return 1.0;
}

std::string formatSeconds(std::uint64_t ms) {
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

AspectDetectError detectNativeFfmpeg(std::string_view path,
                                     const std::vector<std::uint64_t>& timestamps,
                                     const AspectDetectOpts& opts,
                                     const tfm::file::CancelToken& cancel,
                                     std::uint32_t& ioSrcW,
                                     std::uint32_t& ioSrcH,
                                     std::vector<CropRect>& outSamples) {
#if defined(TFM_HAS_FFMPEG)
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

    const std::string pathStr{path};
    AVFormatContext* rawFmt{nullptr};
    if (avformat_open_input(&rawFmt, pathStr.c_str(), nullptr, nullptr) != 0 || rawFmt == nullptr) {
        return AspectDetectError::IoError;
    }
    const std::unique_ptr<AVFormatContext, FmtDel> fmt{rawFmt};
    if (avformat_find_stream_info(fmt.get(), nullptr) < 0) {
        return AspectDetectError::IoError;
    }
    const int vIdx{av_find_best_stream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0)};
    if (vIdx < 0) {
        return AspectDetectError::NoValidSamples;
    }
    AVStream* const st{fmt->streams[vIdx]};
    const AVCodec* const dec{avcodec_find_decoder(st->codecpar->codec_id)};
    if (dec == nullptr) {
        return AspectDetectError::Unavailable;
    }
    const std::unique_ptr<AVCodecContext, CodecDel> cctx{avcodec_alloc_context3(dec)};
    if (!cctx || avcodec_parameters_to_context(cctx.get(), st->codecpar) < 0 ||
        avcodec_open2(cctx.get(), dec, nullptr) < 0) {
        return AspectDetectError::IoError;
    }
    if (cctx->width <= 0 || cctx->height <= 0) {
        return AspectDetectError::NoValidSamples;
    }
    const std::uint32_t w{static_cast<std::uint32_t>(cctx->width)};
    const std::uint32_t h{static_cast<std::uint32_t>(cctx->height)};
    ioSrcW = w;
    ioSrcH = h;

    const std::unique_ptr<AVFrame, FrameDel> frame{av_frame_alloc()};
    const std::unique_ptr<AVPacket, PktDel> pkt{av_packet_alloc()};
    const std::unique_ptr<SwsContext, SwsDel> sws{sws_getContext(
        cctx->width, cctx->height, cctx->pix_fmt,
        cctx->width, cctx->height, AV_PIX_FMT_GRAY8,
        SWS_FAST_BILINEAR, nullptr, nullptr, nullptr)};
    if (!frame || !pkt || !sws) {
        return AspectDetectError::IoError;
    }

    std::vector<std::uint8_t> gray(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0U);
    std::uint8_t* dstData[4]{gray.data(), nullptr, nullptr, nullptr};
    int dstLinesize[4]{static_cast<int>(w), 0, 0, 0};

    for (const std::uint64_t tsMs : timestamps) {
        if (cancel.isCanceled()) {
            return AspectDetectError::Canceled;
        }
        const std::int64_t targetPts{av_rescale_q(
            static_cast<std::int64_t>(tsMs), AVRational{1, 1000}, st->time_base)};
        (void)av_seek_frame(fmt.get(), vIdx, targetPts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(cctx.get());

        int packetsRead{0};
        bool gotFrame{false};
        while (!gotFrame && packetsRead < 120 && av_read_frame(fmt.get(), pkt.get()) >= 0) {
            ++packetsRead;
            if (pkt->stream_index == vIdx && avcodec_send_packet(cctx.get(), pkt.get()) >= 0) {
                if (avcodec_receive_frame(cctx.get(), frame.get()) == 0) {
                    (void)sws_scale(sws.get(), frame->data, frame->linesize, 0,
                                    cctx->height, dstData, dstLinesize);
                    CropRect crop{};
                    if (AspectRatioDetector::scanLumaFrame(
                            gray.data(), w, h, opts.lumaLimit, opts.roundMultiple, crop)) {
                        outSamples.push_back(crop);
                    }
                    gotFrame = true;
                }
            }
            av_packet_unref(pkt.get());
        }
    }
    return outSamples.empty() ? AspectDetectError::NoValidSamples : AspectDetectError::Ok;
#else
    (void)path;
    (void)timestamps;
    (void)opts;
    (void)cancel;
    (void)ioSrcW;
    (void)ioSrcH;
    (void)outSamples;
    return AspectDetectError::Unavailable;
#endif
}

AspectDetectError detectNativeGStreamer(std::string_view path,
                                        const std::vector<std::uint64_t>& timestamps,
                                        const AspectDetectOpts& opts,
                                        const tfm::file::CancelToken& cancel,
                                        std::uint32_t& ioSrcW,
                                        std::uint32_t& ioSrcH,
                                        std::vector<CropRect>& outSamples) {
#if defined(TFM_HAS_GSTREAMER)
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
    const std::string desc{
        "filesrc name=src ! decodebin ! videoconvert ! video/x-raw,format=GRAY8 ! "
        "appsink name=sink sync=false max-buffers=1 drop=true"};
    GError* rawErr{nullptr};
    const std::unique_ptr<GstElement, GstElemDel> pipe{gst_parse_launch(desc.c_str(), &rawErr)};
    if (rawErr != nullptr) {
        g_error_free(rawErr);
    }
    if (!pipe) {
        return AspectDetectError::IoError;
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
        return AspectDetectError::IoError;
    }
    const std::string pathStr{path};
    g_object_set(G_OBJECT(src), "location", pathStr.c_str(), nullptr);
    gst_object_unref(src);

    gst_element_set_state(pipe.get(), GST_STATE_PAUSED);
    (void)gst_element_get_state(pipe.get(), nullptr, nullptr, 5U * GST_SECOND);

    for (const std::uint64_t tsMs : timestamps) {
        if (cancel.isCanceled()) {
            gst_object_unref(sink);
            return AspectDetectError::Canceled;
        }
        const gint64 ns{static_cast<gint64>(tsMs) * GST_MSECOND};
        (void)gst_element_seek_simple(
            pipe.get(), GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT), ns);
        GstSample* const sample{
            gst_app_sink_try_pull_preroll(GST_APP_SINK(sink), 3U * GST_SECOND)};
        if (sample == nullptr) {
            continue;
        }
        GstCaps* const caps{gst_sample_get_caps(sample)};
        GstBuffer* const buf{gst_sample_get_buffer(sample)};
        if (caps != nullptr && buf != nullptr && gst_caps_get_size(caps) > 0U) {
            const GstStructure* const st{gst_caps_get_structure(caps, 0U)};
            gint w{0};
            gint h{0};
            GstMapInfo map{};
            if (gst_structure_get_int(st, "width", &w) && gst_structure_get_int(st, "height", &h) &&
                w > 0 && h > 0 && gst_buffer_map(buf, &map, GST_MAP_READ)) {
                ioSrcW = static_cast<std::uint32_t>(w);
                ioSrcH = static_cast<std::uint32_t>(h);
                if (map.size >= static_cast<gsize>(ioSrcW) * static_cast<gsize>(ioSrcH)) {
                    CropRect crop{};
                    if (AspectRatioDetector::scanLumaFrame(
                            map.data, ioSrcW, ioSrcH, opts.lumaLimit, opts.roundMultiple, crop)) {
                        outSamples.push_back(crop);
                    }
                }
                gst_buffer_unmap(buf, &map);
            }
        }
        gst_sample_unref(sample);
    }
    gst_object_unref(sink);
    return outSamples.empty() ? AspectDetectError::NoValidSamples : AspectDetectError::Ok;
#else
    (void)path;
    (void)timestamps;
    (void)opts;
    (void)cancel;
    (void)ioSrcW;
    (void)ioSrcH;
    (void)outSamples;
    return AspectDetectError::Unavailable;
#endif
}

AspectDetectError detectExternalFfmpeg(std::string_view path,
                                       const std::vector<std::uint64_t>& timestamps,
                                       const AspectDetectOpts& opts,
                                       const tfm::file::CancelToken& cancel,
                                       std::vector<CropRect>& outSamples) {
    std::string exePath{};
    const std::string_view query{
        opts.ffmpegBinary.empty() ? std::string_view{"ffmpeg"} : std::string_view{opts.ffmpegBinary}};
    if (!findExecutableInPath(query, exePath)) {
        return AspectDetectError::Unavailable;
    }

    const std::string filterArg{
        "cropdetect=limit=" + std::to_string(static_cast<unsigned>(opts.lumaLimit)) +
        ":round=" + std::to_string(static_cast<unsigned>(opts.roundMultiple)) + ":reset=0"};
    const std::string framesArg{(opts.mode == AspectDetectMode::Fast) ? "15" : "25"};

    for (const std::uint64_t tsMs : timestamps) {
        if (cancel.isCanceled()) {
            return AspectDetectError::Canceled;
        }
        const std::vector<std::string> argv{
            exePath,
            "-hide_banner",
            "-ss", formatSeconds(tsMs),
            "-i", std::string{path},
            "-frames:v", framesArg,
            "-vf", filterArg,
            "-an", "-sn", "-dn",
            "-f", "null", "-"
        };
        ProcessPipeOpts pipeOpts{};
        pipeOpts.timeoutMs = opts.timeoutPerSampleMs;
        pipeOpts.maxStdoutBytes = AspectRatioDetector::kMaxLogBytes;
        pipeOpts.mergeStderr = true;
        std::vector<std::uint8_t> outBytes{};
        const DecodeError decErr{runProcessPipe(argv, pipeOpts, cancel, outBytes)};
        if (decErr == DecodeError::Canceled) {
            return AspectDetectError::Canceled;
        }
        if (decErr == DecodeError::Timeout) {
            return AspectDetectError::Timeout;
        }
        if (decErr == DecodeError::Ok && !outBytes.empty()) {
            const std::string_view logText{
                reinterpret_cast<const char*>(outBytes.data()), outBytes.size()};
            (void)AspectRatioDetector::parseCropDetectLog(logText, outSamples);
        }
    }
    return outSamples.empty() ? AspectDetectError::NoValidSamples : AspectDetectError::Ok;
}

AspectDetectError detectExternalGStreamer(std::string_view path,
                                          const AspectDetectOpts& opts,
                                          const tfm::file::CancelToken& cancel,
                                          std::uint32_t srcW,
                                          std::uint32_t srcH,
                                          std::vector<CropRect>& outSamples) {
    if (cancel.isCanceled()) {
        return AspectDetectError::Canceled;
    }
    std::string exePath{};
    const std::string_view query{
        opts.gstLaunchBinary.empty() ? std::string_view{"gst-launch-1.0"}
                                     : std::string_view{opts.gstLaunchBinary}};
    if (!findExecutableInPath(query, exePath)) {
        return AspectDetectError::Unavailable;
    }

    const std::string capsStr{
        "video/x-raw,format=GRAY8,width=" + std::to_string(AspectRatioDetector::kCliGrayW) +
        ",height=" + std::to_string(AspectRatioDetector::kCliGrayH)};
    const std::vector<std::string> argv{
        exePath, "-q",
        "filesrc", "location=" + std::string{path}, "!",
        "decodebin", "!",
        "videoconvert", "!",
        "videoscale", "!",
        capsStr, "!",
        "fdsink", "fd=1"
    };
    const std::size_t frameBytes{
        static_cast<std::size_t>(AspectRatioDetector::kCliGrayW) *
        static_cast<std::size_t>(AspectRatioDetector::kCliGrayH)};
    ProcessPipeOpts pipeOpts{};
    pipeOpts.timeoutMs = opts.timeoutPerSampleMs;
    pipeOpts.maxStdoutBytes = frameBytes * 5U;
    pipeOpts.stopOnCap = true;

    std::vector<std::uint8_t> rawGray{};
    const DecodeError decErr{runProcessPipe(argv, pipeOpts, cancel, rawGray)};
    if (decErr == DecodeError::Canceled) {
        return AspectDetectError::Canceled;
    }
    if (decErr == DecodeError::Timeout) {
        return AspectDetectError::Timeout;
    }
    if (decErr != DecodeError::Ok || rawGray.empty()) {
        return AspectDetectError::IoError;
    }

    const std::uint32_t targetW{(srcW > 0U) ? srcW : AspectRatioDetector::kCliGrayW};
    const std::uint32_t targetH{(srcH > 0U) ? srcH : AspectRatioDetector::kCliGrayH};
    (void)AspectRatioDetector::scanRawGrayFrames(
        rawGray.data(), rawGray.size(),
        AspectRatioDetector::kCliGrayW, AspectRatioDetector::kCliGrayH,
        targetW, targetH, opts.lumaLimit, opts.roundMultiple, outSamples);
    return outSamples.empty() ? AspectDetectError::NoValidSamples : AspectDetectError::Ok;
}

} // namespace

std::string_view AspectRatioDetector::aspectBackendName(AspectDetectBackend backend) noexcept {
    switch (backend) {
        case AspectDetectBackend::Auto:
            return "auto";
        case AspectDetectBackend::NativeFfmpeg:
            return "native-ffmpeg";
        case AspectDetectBackend::NativeGStreamer:
            return "native-gstreamer";
        case AspectDetectBackend::ExternalFfmpeg:
            return "ffmpeg-cli";
        case AspectDetectBackend::ExternalGStreamer:
            return "gstreamer-cli";
    }
    return "auto";
}

bool AspectRatioDetector::parseAspectBackend(std::string_view text,
                                             AspectDetectBackend& outBackend) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "auto")) {
        outBackend = AspectDetectBackend::Auto;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "native-ffmpeg") ||
        tfm::file::equalsIgnoreCase(text, "libav")) {
        outBackend = AspectDetectBackend::NativeFfmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "native-gstreamer") ||
        tfm::file::equalsIgnoreCase(text, "gst")) {
        outBackend = AspectDetectBackend::NativeGStreamer;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "ffmpeg-cli") ||
        tfm::file::equalsIgnoreCase(text, "ffmpeg")) {
        outBackend = AspectDetectBackend::ExternalFfmpeg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "gstreamer-cli") ||
        tfm::file::equalsIgnoreCase(text, "gst-launch")) {
        outBackend = AspectDetectBackend::ExternalGStreamer;
        return true;
    }
    return false;
}

std::vector<std::uint64_t> AspectRatioDetector::planTimestamps(std::uint64_t durationMs,
                                                               AspectDetectMode mode) {
    std::vector<std::uint64_t> out{};
    if (durationMs < 2000ULL) {
        out.push_back(0ULL);
        return out;
    }
    if (mode == AspectDetectMode::Fast) {
        static constexpr std::array<std::uint64_t, 3U> kPcts{20U, 50U, 80U};
        for (const std::uint64_t p : kPcts) {
            out.push_back((durationMs * p) / 100ULL);
        }
    } else if (mode == AspectDetectMode::Thorough) {
        static constexpr std::array<std::uint64_t, 9U> kPcts{10U, 20U, 30U, 40U, 50U, 60U, 70U, 80U, 90U};
        for (const std::uint64_t p : kPcts) {
            out.push_back((durationMs * p) / 100ULL);
        }
    } else {
        static constexpr std::array<std::uint64_t, 5U> kPcts{15U, 35U, 55U, 75U, 85U};
        for (const std::uint64_t p : kPcts) {
            out.push_back((durationMs * p) / 100ULL);
        }
    }
    return out;
}

std::size_t AspectRatioDetector::parseCropDetectLog(std::string_view logText,
                                                    std::vector<CropRect>& outSamples) {
    if (logText.empty() || logText.size() > kMaxLogBytes) {
        return 0U;
    }
    std::size_t added{0U};
    std::size_t searchPos{0U};
    while (searchPos < logText.size()) {
        const std::size_t found{logText.find("crop=", searchPos)};
        if (found == std::string_view::npos) {
            break;
        }
        std::size_t p{found + 5U};
        std::uint32_t w{0U};
        std::uint32_t h{0U};
        std::uint32_t x{0U};
        std::uint32_t y{0U};
        if (parseU32Token(logText, p, w) && p < logText.size() && logText[p++] == ':' &&
            parseU32Token(logText, p, h) && p < logText.size() && logText[p++] == ':' &&
            parseU32Token(logText, p, x) && p < logText.size() && logText[p++] == ':' &&
            parseU32Token(logText, p, y) && w > 0U && h > 0U) {
            outSamples.push_back(CropRect{x, y, w, h});
            ++added;
        }
        searchPos = p;
    }
    return added;
}

bool AspectRatioDetector::scanLumaFrame(const std::uint8_t* gray,
                                        std::uint32_t w,
                                        std::uint32_t h,
                                        std::uint8_t limit,
                                        std::uint8_t round,
                                        CropRect& outCrop) noexcept {
    outCrop = CropRect{};
    if (gray == nullptr || w == 0U || h == 0U) {
        return false;
    }

    std::uint32_t minX{w};
    std::uint32_t maxX{0U};
    std::uint32_t minY{h};
    std::uint32_t maxY{0U};
    bool foundAny{false};

    for (std::uint32_t y{0U}; y < h; ++y) {
        const std::size_t rowOff{static_cast<std::size_t>(y) * static_cast<std::size_t>(w)};
        for (std::uint32_t x{0U}; x < w; ++x) {
            if (gray[rowOff + static_cast<std::size_t>(x)] > limit) {
                if (!foundAny) {
                    minX = x;
                    maxX = x;
                    minY = y;
                    maxY = y;
                    foundAny = true;
                } else {
                    if (x < minX) {
                        minX = x;
                    }
                    if (x > maxX) {
                        maxX = x;
                    }
                    if (y < minY) {
                        minY = y;
                    }
                    if (y > maxY) {
                        maxY = y;
                    }
                }
            }
        }
    }
    if (!foundAny) {
        return false;
    }

    std::uint32_t cropW{(maxX - minX) + 1U};
    std::uint32_t cropH{(maxY - minY) + 1U};
    if (round > 1U) {
        const std::uint32_t r{static_cast<std::uint32_t>(round)};
        cropW = (cropW / r) * r;
        cropH = (cropH / r) * r;
    }
    if (cropW == 0U || cropH == 0U) {
        return false;
    }
    outCrop = CropRect{minX, minY, cropW, cropH};
    return true;
}

std::size_t AspectRatioDetector::scanRawGrayFrames(const std::uint8_t* rawBytes,
                                                   std::size_t len,
                                                   std::uint32_t frameW,
                                                   std::uint32_t frameH,
                                                   std::uint32_t srcW,
                                                   std::uint32_t srcH,
                                                   std::uint8_t limit,
                                                   std::uint8_t round,
                                                   std::vector<CropRect>& outSamples) {
    if (rawBytes == nullptr || frameW == 0U || frameH == 0U || srcW == 0U || srcH == 0U) {
        return 0U;
    }
    const std::size_t frameSize{static_cast<std::size_t>(frameW) * static_cast<std::size_t>(frameH)};
    if (frameSize == 0U || len < frameSize) {
        return 0U;
    }
    const std::size_t frameCount{len / frameSize};
    std::size_t added{0U};
    for (std::size_t i{0U}; i < frameCount; ++i) {
        CropRect small{};
        if (!scanLumaFrame(rawBytes + (i * frameSize), frameW, frameH, limit, 1U, small)) {
            continue;
        }
        CropRect scaled{};
        scaled.x = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(small.x) * srcW) / frameW);
        scaled.y = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(small.y) * srcH) / frameH);
        scaled.width = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(small.width) * srcW) / frameW);
        scaled.height = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(small.height) * srcH) / frameH);
        if (round > 1U) {
            const std::uint32_t r{static_cast<std::uint32_t>(round)};
            scaled.width = (scaled.width / r) * r;
            scaled.height = (scaled.height / r) * r;
        }
        if (scaled.width > 0U && scaled.height > 0U) {
            outSamples.push_back(scaled);
            ++added;
        }
    }
    return added;
}

double AspectRatioDetector::snapAspectRatio(double rawDar,
                                            double tolerance,
                                            std::string_view& outLabel) noexcept {
    outLabel = {};
    if (!std::isfinite(rawDar) || rawDar <= 0.0) {
        return 0.0;
    }
    const double tol{(std::isfinite(tolerance) && tolerance > 0.0) ? tolerance : 0.03};
    double bestDist{1e30};
    const CinemaRatioEntry* best{nullptr};
    for (const CinemaRatioEntry& entry : kCinemaRatios) {
        const double relErr{std::fabs(rawDar - entry.ratio) / entry.ratio};
        if (relErr <= tol && relErr < bestDist) {
            bestDist = relErr;
            best = &entry;
        }
    }
    if (best != nullptr) {
        outLabel = best->label;
        return best->ratio;
    }
    return rawDar;
}

AspectDetectError AspectRatioDetector::aggregateSamples(const std::vector<CropRect>& samples,
                                                        std::uint32_t srcW,
                                                        std::uint32_t srcH,
                                                        double sar,
                                                        double snapTol,
                                                        AspectRatioResult& outResult) {
    outResult = AspectRatioResult{};
    outResult.sourceWidth = srcW;
    outResult.sourceHeight = srcH;
    outResult.samplesCollected = samples.size();
    if (samples.empty()) {
        return AspectDetectError::NoValidSamples;
    }

    const double effSar{(std::isfinite(sar) && sar > 0.0) ? sar : 1.0};
    const std::uint64_t srcArea{static_cast<std::uint64_t>(srcW) * static_cast<std::uint64_t>(srcH)};
    std::vector<CropRect> valid{};
    valid.reserve(samples.size());
    for (const CropRect& c : samples) {
        if (c.width == 0U || c.height == 0U) {
            continue;
        }
        if (srcW > 0U && srcH > 0U) {
            if (c.width > srcW || c.height > srcH) {
                continue;
            }
            const std::uint64_t cArea{
                static_cast<std::uint64_t>(c.width) * static_cast<std::uint64_t>(c.height)};
            if ((cArea * 10ULL) < srcArea) {
                continue; // Reject near-black / logo frames (< 10% of frame area).
            }
        }
        valid.push_back(c);
    }
    if (valid.empty()) {
        return AspectDetectError::NoValidSamples;
    }
    outResult.validSamples = valid.size();

    // Sort widths & heights to pick the 75th-percentile consensus envelope (resists dark scenes
    // that over-crop while still ignoring single-frame outlier spikes).
    std::vector<std::uint32_t> ws{};
    std::vector<std::uint32_t> hs{};
    std::vector<std::uint32_t> xs{};
    std::vector<std::uint32_t> ys{};
    ws.reserve(valid.size());
    hs.reserve(valid.size());
    xs.reserve(valid.size());
    ys.reserve(valid.size());
    for (const CropRect& c : valid) {
        ws.push_back(c.width);
        hs.push_back(c.height);
        xs.push_back(c.x);
        ys.push_back(c.y);
    }
    std::sort(ws.begin(), ws.end());
    std::sort(hs.begin(), hs.end());
    std::sort(xs.begin(), xs.end());
    std::sort(ys.begin(), ys.end());

    const std::size_t idx75{(valid.size() * 3U) / 4U};
    const std::size_t pick{(idx75 < valid.size()) ? idx75 : (valid.size() - 1U)};
    const std::size_t lowPick{valid.size() / 4U};
    outResult.activeCrop = CropRect{xs[lowPick], ys[lowPick], ws[pick], hs[pick]};

    outResult.rawAspectRatio =
        (static_cast<double>(outResult.activeCrop.width) * effSar) /
        static_cast<double>(outResult.activeCrop.height);
    std::string_view label{};
    outResult.snappedAspectRatio = snapAspectRatio(outResult.rawAspectRatio, snapTol, label);
    outResult.aspectLabel = std::string{label};

    if (srcW > 0U && srcH > 0U) {
        outResult.hasLetterbox = (outResult.activeCrop.height + 4U) < srcH;
        outResult.hasPillarbox = (outResult.activeCrop.width + 4U) < srcW;
    }

    // Detect IMAX / variable aspect ratio when >= 2 samples diverge by > 8% in DAR from >= 2 others.
    std::vector<double> dars{};
    dars.reserve(valid.size());
    for (const CropRect& c : valid) {
        dars.push_back((static_cast<double>(c.width) * effSar) / static_cast<double>(c.height));
    }
    std::sort(dars.begin(), dars.end());
    if (dars.size() >= 4U) {
        const double lowDar{dars[1U]};
        const double highDar{dars[dars.size() - 2U]};
        if (lowDar > 0.0 && ((highDar - lowDar) / lowDar) > 0.08) {
            outResult.isVariableAspect = true;
        }
    }
    return AspectDetectError::Ok;
}

AspectDetectError AspectRatioDetector::detect(const tfm::file::IFileSystem& fs,
                                              std::string_view path,
                                              const TechInfo& probeInfo,
                                              const AspectDetectOpts& opts,
                                              const tfm::file::CancelToken& cancel,
                                              AspectRatioResult& outResult) {
    outResult = AspectRatioResult{};
    if (cancel.isCanceled()) {
        return AspectDetectError::Canceled;
    }
    if (path.empty() || !fs.exists(path)) {
        return AspectDetectError::IoError;
    }

    const std::vector<std::uint64_t> timestamps{planTimestamps(probeInfo.durationMs, opts.mode)};
    std::uint32_t srcW{probeInfo.width};
    std::uint32_t srcH{probeInfo.height};
    const double sar{computeSar(probeInfo)};

    auto runOne = [&](AspectDetectBackend bk, std::vector<CropRect>& samples) -> AspectDetectError {
        samples.clear();
        switch (bk) {
            case AspectDetectBackend::NativeFfmpeg:
                return detectNativeFfmpeg(path, timestamps, opts, cancel, srcW, srcH, samples);
            case AspectDetectBackend::NativeGStreamer:
                return detectNativeGStreamer(path, timestamps, opts, cancel, srcW, srcH, samples);
            case AspectDetectBackend::ExternalFfmpeg:
                return detectExternalFfmpeg(path, timestamps, opts, cancel, samples);
            case AspectDetectBackend::ExternalGStreamer:
                return detectExternalGStreamer(path, opts, cancel, srcW, srcH, samples);
            case AspectDetectBackend::Auto:
            default:
                return AspectDetectError::Unavailable;
        }
    };

    std::vector<CropRect> samples{};
    AspectDetectError err{AspectDetectError::Unavailable};
    AspectDetectBackend used{opts.backend};

    if (opts.backend != AspectDetectBackend::Auto) {
        err = runOne(opts.backend, samples);
    } else {
        static constexpr std::array<AspectDetectBackend, 4U> kOrder{
            AspectDetectBackend::NativeFfmpeg,
            AspectDetectBackend::NativeGStreamer,
            AspectDetectBackend::ExternalFfmpeg,
            AspectDetectBackend::ExternalGStreamer};
        for (const AspectDetectBackend cand : kOrder) {
            if (cancel.isCanceled()) {
                return AspectDetectError::Canceled;
            }
            const AspectDetectError candErr{runOne(cand, samples)};
            if (candErr == AspectDetectError::Ok) {
                err = AspectDetectError::Ok;
                used = cand;
                break;
            }
            if (candErr == AspectDetectError::Canceled) {
                return AspectDetectError::Canceled;
            }
            if (err == AspectDetectError::Unavailable) {
                err = candErr;
            }
        }
    }

    if (err != AspectDetectError::Ok) {
        return err;
    }

    const AspectDetectError aggErr{
        aggregateSamples(samples, srcW, srcH, sar, opts.snapTolerance, outResult)};
    if (aggErr == AspectDetectError::Ok) {
        outResult.backendUsed = std::string{aspectBackendName(used)};
    }
    return aggErr;
}

} // namespace tfm::media
