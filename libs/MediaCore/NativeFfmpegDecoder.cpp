/// @file NativeFfmpegDecoder.cpp
/// @brief Implementation of programmatic in-process FFmpeg (libav*) IMediaDecoder.
#include "NativeFfmpegDecoder.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IMediaDecoder.h"
#include "PerceptualHash.h"

#if defined(TFM_HAS_FFMPEG)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#endif

namespace tfm::media {

#if defined(TFM_HAS_FFMPEG)

namespace {

struct AvFormatDeleter final {
    void operator()(AVFormatContext* ctx) const noexcept {
        if (ctx != nullptr) {
            avformat_close_input(&ctx);
        }
    }
};

struct AvCodecCtxDeleter final {
    void operator()(AVCodecContext* ctx) const noexcept {
        if (ctx != nullptr) {
            avcodec_free_context(&ctx);
        }
    }
};

struct AvFrameDeleter final {
    void operator()(AVFrame* frame) const noexcept {
        if (frame != nullptr) {
            av_frame_free(&frame);
        }
    }
};

struct AvPacketDeleter final {
    void operator()(AVPacket* pkt) const noexcept {
        if (pkt != nullptr) {
            av_packet_free(&pkt);
        }
    }
};

struct SwsDeleter final {
    void operator()(SwsContext* ctx) const noexcept {
        if (ctx != nullptr) {
            sws_freeContext(ctx);
        }
    }
};

struct SwrDeleter final {
    void operator()(SwrContext* ctx) const noexcept {
        if (ctx != nullptr) {
            swr_free(&ctx);
        }
    }
};

using AvFormatPtr = std::unique_ptr<AVFormatContext, AvFormatDeleter>;
using AvCodecCtxPtr = std::unique_ptr<AVCodecContext, AvCodecCtxDeleter>;
using AvFramePtr = std::unique_ptr<AVFrame, AvFrameDeleter>;
using AvPacketPtr = std::unique_ptr<AVPacket, AvPacketDeleter>;
using SwsPtr = std::unique_ptr<SwsContext, SwsDeleter>;
using SwrPtr = std::unique_ptr<SwrContext, SwrDeleter>;

constexpr std::size_t kMaxPacketsPerSeek{512U};

[[nodiscard]] bool openInputFormat(std::string_view path, AvFormatPtr& outFmt) {
    if (path.empty() || (path.find('\0') != std::string_view::npos)) {
        return false;
    }
    const std::string pathStr{path};
    AVFormatContext* rawFmt{nullptr};
    if (avformat_open_input(&rawFmt, pathStr.c_str(), nullptr, nullptr) != 0) {
        return false;
    }
    outFmt.reset(rawFmt);
    return avformat_find_stream_info(outFmt.get(), nullptr) >= 0;
}

} // namespace

bool NativeFfmpegDecoder::isAvailable() const noexcept {
    return true;
}

std::string_view NativeFfmpegDecoder::backendName() const noexcept {
    return "ffmpeg-native";
}

DecodeError NativeFfmpegDecoder::decodeVideoFrames(
    std::string_view path,
    const std::vector<std::uint64_t>& timestampsMs,
    const tfm::file::CancelToken& cancel,
    std::vector<VideoFrame32>& outFrames) const {
    outFrames.clear();
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }
    if (timestampsMs.empty()) {
        return DecodeError::Ok;
    }

    AvFormatPtr fmt{};
    if (!openInputFormat(path, fmt)) {
        return DecodeError::IoError;
    }

    const int streamIdx{av_find_best_stream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0)};
    if (streamIdx < 0) {
        return DecodeError::UnsupportedFormat;
    }

    AVStream* const stream{fmt->streams[streamIdx]};
    const AVCodec* const codec{avcodec_find_decoder(stream->codecpar->codec_id)};
    if (codec == nullptr) {
        return DecodeError::UnsupportedFormat;
    }

    AvCodecCtxPtr codecCtx{avcodec_alloc_context3(codec)};
    if (!codecCtx) {
        return DecodeError::IoError;
    }
    if (avcodec_parameters_to_context(codecCtx.get(), stream->codecpar) < 0) {
        return DecodeError::MalformedStream;
    }
    if (avcodec_open2(codecCtx.get(), codec, nullptr) < 0) {
        return DecodeError::IoError;
    }

    AvFramePtr frame{av_frame_alloc()};
    AvPacketPtr pkt{av_packet_alloc()};
    if (!frame || !pkt) {
        return DecodeError::IoError;
    }

    SwsPtr sws{};
    int swsSrcW{0};
    int swsSrcH{0};
    int swsSrcFmt{-1};

    const std::size_t cap{std::min<std::size_t>(timestampsMs.size(), kMaxVideoFpFrames)};
    outFrames.reserve(cap);

    for (std::size_t i{0U}; i < cap; ++i) {
        if (cancel.isCanceled()) {
            outFrames.clear();
            return DecodeError::Canceled;
        }

        const std::int64_t targetUs{static_cast<std::int64_t>(timestampsMs[i]) * 1000};
        const std::int64_t targetPts{av_rescale_q(
            targetUs, AVRational{1, AV_TIME_BASE}, stream->time_base)};
        (void)av_seek_frame(fmt.get(), streamIdx, targetPts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codecCtx.get());

        bool decoded{false};
        for (std::size_t pktCount{0U}; (pktCount < kMaxPacketsPerSeek) && !decoded; ++pktCount) {
            if (cancel.isCanceled()) {
                outFrames.clear();
                return DecodeError::Canceled;
            }
            if (av_read_frame(fmt.get(), pkt.get()) < 0) {
                break;
            }
            if (pkt->stream_index != streamIdx) {
                av_packet_unref(pkt.get());
                continue;
            }
            const int sendRes{avcodec_send_packet(codecCtx.get(), pkt.get())};
            av_packet_unref(pkt.get());
            if (sendRes < 0) {
                continue;
            }

            if (avcodec_receive_frame(codecCtx.get(), frame.get()) == 0) {
                if ((frame->width > 0) && (frame->height > 0)) {
                    if (!sws || (swsSrcW != frame->width) || (swsSrcH != frame->height) ||
                        (swsSrcFmt != frame->format)) {
                        sws.reset(sws_getContext(
                            frame->width,
                            frame->height,
                            static_cast<AVPixelFormat>(frame->format),
                            static_cast<int>(kVideoHashWidth),
                            static_cast<int>(kVideoHashHeight),
                            AV_PIX_FMT_GRAY8,
                            SWS_BILINEAR,
                            nullptr,
                            nullptr,
                            nullptr));
                        swsSrcW = frame->width;
                        swsSrcH = frame->height;
                        swsSrcFmt = frame->format;
                    }
                    if (sws) {
                        VideoFrame32 out{};
                        out.timestampMs = timestampsMs[i];
                        std::uint8_t* dstData[4]{out.gray.data(), nullptr, nullptr, nullptr};
                        int dstLinesize[4]{static_cast<int>(kVideoHashWidth), 0, 0, 0};
                        (void)sws_scale(sws.get(), frame->data, frame->linesize,
                                        0, frame->height, dstData, dstLinesize);
                        outFrames.push_back(out);
                        decoded = true;
                    }
                }
                av_frame_unref(frame.get());
            }
        }
    }

    return outFrames.empty() ? DecodeError::MalformedStream : DecodeError::Ok;
}

DecodeError NativeFfmpegDecoder::decodeAudioPcm(
    std::string_view path,
    std::uint32_t maxDurationSec,
    const tfm::file::CancelToken& cancel,
    AudioPcmBuffer& outPcm) const {
    outPcm = AudioPcmBuffer{};
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    AvFormatPtr fmt{};
    if (!openInputFormat(path, fmt)) {
        return DecodeError::IoError;
    }

    const int streamIdx{av_find_best_stream(fmt.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0)};
    if (streamIdx < 0) {
        return DecodeError::UnsupportedFormat;
    }

    AVStream* const stream{fmt->streams[streamIdx]};
    const AVCodec* const codec{avcodec_find_decoder(stream->codecpar->codec_id)};
    if (codec == nullptr) {
        return DecodeError::UnsupportedFormat;
    }

    AvCodecCtxPtr codecCtx{avcodec_alloc_context3(codec)};
    if (!codecCtx) {
        return DecodeError::IoError;
    }
    if (avcodec_parameters_to_context(codecCtx.get(), stream->codecpar) < 0) {
        return DecodeError::MalformedStream;
    }
    if (avcodec_open2(codecCtx.get(), codec, nullptr) < 0) {
        return DecodeError::IoError;
    }

#if LIBSWRESAMPLE_VERSION_INT >= AV_VERSION_INT(4, 5, 100)
    AVChannelLayout outLayout{};
    av_channel_layout_default(&outLayout, 1);
    AVChannelLayout inLayout{};
    if ((codecCtx->ch_layout.nb_channels > 0) &&
        (codecCtx->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC)) {
        if (av_channel_layout_copy(&inLayout, &codecCtx->ch_layout) < 0) {
            av_channel_layout_uninit(&outLayout);
            return DecodeError::UnsupportedFormat;
        }
    } else if (codecCtx->ch_layout.nb_channels > 0) {
        av_channel_layout_default(&inLayout, codecCtx->ch_layout.nb_channels);
    } else {
        av_channel_layout_uninit(&outLayout);
        return DecodeError::UnsupportedFormat;
    }
    SwrContext* rawSwr{nullptr};
    const int swrRes{swr_alloc_set_opts2(
        &rawSwr,
        &outLayout,
        AV_SAMPLE_FMT_S16,
        static_cast<int>(kAudioSampleRateHz),
        &inLayout,
        codecCtx->sample_fmt,
        codecCtx->sample_rate,
        0,
        nullptr)};
    av_channel_layout_uninit(&inLayout);
    av_channel_layout_uninit(&outLayout);
    SwrPtr swr{rawSwr};
    if ((swrRes < 0) || !swr || (swr_init(swr.get()) < 0)) {
        return DecodeError::UnsupportedFormat;
    }
#else
    const std::int64_t inLayout{
        (codecCtx->channel_layout != 0U)
            ? static_cast<std::int64_t>(codecCtx->channel_layout)
            : av_get_default_channel_layout(codecCtx->channels)};
    SwrPtr swr{swr_alloc_set_opts(
        nullptr,
        static_cast<std::int64_t>(AV_CH_LAYOUT_MONO),
        AV_SAMPLE_FMT_S16,
        static_cast<int>(kAudioSampleRateHz),
        inLayout,
        codecCtx->sample_fmt,
        codecCtx->sample_rate,
        0,
        nullptr)};
    if (!swr || (swr_init(swr.get()) < 0)) {
        return DecodeError::UnsupportedFormat;
    }
#endif

    AvFramePtr frame{av_frame_alloc()};
    AvPacketPtr pkt{av_packet_alloc()};
    if (!frame || !pkt) {
        return DecodeError::IoError;
    }

    const std::uint32_t maxSec{(maxDurationSec > 0U) ? maxDurationSec : 120U};
    const std::size_t maxSamples{
        static_cast<std::size_t>(maxSec) * static_cast<std::size_t>(kAudioSampleRateHz)};
    outPcm.sampleRateHz = kAudioSampleRateHz;
    std::vector<std::int16_t> resampleBuf{};

    while ((outPcm.samples.size() < maxSamples) && (av_read_frame(fmt.get(), pkt.get()) >= 0)) {
        if (cancel.isCanceled()) {
            outPcm.samples.clear();
            return DecodeError::Canceled;
        }
        if (pkt->stream_index != streamIdx) {
            av_packet_unref(pkt.get());
            continue;
        }
        const int sendRes{avcodec_send_packet(codecCtx.get(), pkt.get())};
        av_packet_unref(pkt.get());
        if (sendRes < 0) {
            continue;
        }

        while (avcodec_receive_frame(codecCtx.get(), frame.get()) == 0) {
            const std::int64_t estOut{av_rescale_rnd(
                swr_get_delay(swr.get(), static_cast<std::int64_t>(codecCtx->sample_rate)) +
                    static_cast<std::int64_t>(frame->nb_samples),
                static_cast<std::int64_t>(kAudioSampleRateHz),
                static_cast<std::int64_t>(codecCtx->sample_rate),
                AV_ROUND_UP)};
            if (estOut > 0) {
                resampleBuf.resize(static_cast<std::size_t>(estOut));
                std::uint8_t* outPlanes[1]{reinterpret_cast<std::uint8_t*>(resampleBuf.data())};
                const int converted{swr_convert(
                    swr.get(),
                    outPlanes,
                    static_cast<int>(estOut),
                    const_cast<const std::uint8_t**>(frame->extended_data),
                    frame->nb_samples)};
                if (converted > 0) {
                    const std::size_t rem{maxSamples - outPcm.samples.size()};
                    const std::size_t take{
                        std::min<std::size_t>(static_cast<std::size_t>(converted), rem)};
                    outPcm.samples.insert(
                        outPcm.samples.end(),
                        resampleBuf.begin(),
                        resampleBuf.begin() + static_cast<std::ptrdiff_t>(take));
                }
            }
            av_frame_unref(frame.get());
            if (outPcm.samples.size() >= maxSamples) {
                break;
            }
        }
    }

    if (outPcm.samples.empty()) {
        return DecodeError::MalformedStream;
    }
    if (fmt->duration > 0) {
        outPcm.durationMs = static_cast<std::uint64_t>(fmt->duration / 1000);
    } else {
        outPcm.durationMs = (static_cast<std::uint64_t>(outPcm.samples.size()) * 1000U) /
                            static_cast<std::uint64_t>(kAudioSampleRateHz);
    }
    return DecodeError::Ok;
}

#else

bool NativeFfmpegDecoder::isAvailable() const noexcept {
    return false;
}

std::string_view NativeFfmpegDecoder::backendName() const noexcept {
    return "ffmpeg-native";
}

DecodeError NativeFfmpegDecoder::decodeVideoFrames(
    std::string_view /*path*/,
    const std::vector<std::uint64_t>& /*timestampsMs*/,
    const tfm::file::CancelToken& /*cancel*/,
    std::vector<VideoFrame32>& outFrames) const {
    outFrames.clear();
    return DecodeError::Unavailable;
}

DecodeError NativeFfmpegDecoder::decodeAudioPcm(
    std::string_view /*path*/,
    std::uint32_t /*maxDurationSec*/,
    const tfm::file::CancelToken& /*cancel*/,
    AudioPcmBuffer& outPcm) const {
    outPcm = AudioPcmBuffer{};
    return DecodeError::Unavailable;
}

#endif

} // namespace tfm::media
