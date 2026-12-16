/// @file NativeFfmpegProbe.cpp
/// @brief Implementation of programmatic in-process FFmpeg (libavformat/libavcodec) IMediaProbe.
#include "NativeFfmpegProbe.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "AsciiUtils.h"
#include "BuiltinMediaProbe.h"
#include "IFileSystem.h"

#if defined(TFM_HAS_FFMPEG)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/pixdesc.h>
#include <libavutil/pixfmt.h>
#include <libavutil/stereo3d.h>
}
#endif

namespace tfm::media {

bool NativeFfmpegProbe::isAvailable() const noexcept {
#if defined(TFM_HAS_FFMPEG)
    return true;
#else
    return false;
#endif
}

std::string_view NativeFfmpegProbe::backendName() const noexcept {
    return "native-ffmpeg";
}

#if defined(TFM_HAS_FFMPEG)
namespace {

struct FormatCtxDeleter final {
    void operator()(AVFormatContext* ctx) const noexcept {
        if (ctx != nullptr) {
            avformat_close_input(&ctx);
        }
    }
};

std::string dictTag(const AVDictionary* dict, const char* key) {
    if (dict == nullptr) {
        return {};
    }
    const AVDictionaryEntry* const entry{av_dict_get(dict, key, nullptr, 0)};
    if (entry == nullptr || entry->value == nullptr) {
        return {};
    }
    std::string val{entry->value};
    if (val.size() > BuiltinMediaProbe::kMaxTrackNameLen) {
        val.resize(BuiltinMediaProbe::kMaxTrackNameLen);
    }
    return val;
}

Stereo3DFormat mapAvStereo3D(AVStereo3DType type) noexcept {
    switch (type) {
        case AV_STEREO3D_SIDEBYSIDE:
        case AV_STEREO3D_SIDEBYSIDE_QUINCUNX:
            return Stereo3DFormat::Sbs;
        case AV_STEREO3D_TOPBOTTOM:
            return Stereo3DFormat::Tab;
        case AV_STEREO3D_FRAMESEQUENCE:
            return Stereo3DFormat::FrameSequential;
        case AV_STEREO3D_2D:
        default:
            return Stereo3DFormat::None;
    }
}

} // namespace
#endif

ProbeError NativeFfmpegProbe::probe(const tfm::file::IFileSystem& fs,
                                    std::string_view path,
                                    TechInfo& outInfo) const {
    outInfo = TechInfo{};
#if defined(TFM_HAS_FFMPEG)
    if (path.empty() || !fs.exists(path)) {
        return ProbeError::IoError;
    }
    const std::string pathStr{path};
    AVFormatContext* rawCtx{nullptr};
    if (avformat_open_input(&rawCtx, pathStr.c_str(), nullptr, nullptr) != 0 || rawCtx == nullptr) {
        return ProbeError::UnsupportedFormat;
    }
    const std::unique_ptr<AVFormatContext, FormatCtxDeleter> ctx{rawCtx};
    if (avformat_find_stream_info(ctx.get(), nullptr) < 0) {
        return ProbeError::MalformedContainer;
    }

    if (ctx->iformat != nullptr && ctx->iformat->name != nullptr) {
        const std::string_view names{ctx->iformat->name};
        const std::size_t comma{names.find(',')};
        outInfo.container = std::string{(comma == std::string_view::npos) ? names : names.substr(0U, comma)};
    }
    if (ctx->duration > 0) {
        outInfo.durationMs = static_cast<std::uint64_t>(ctx->duration) / 1000ULL;
    }
    if (ctx->bit_rate > 0) {
        outInfo.overallBitrateKbps = static_cast<std::uint32_t>(ctx->bit_rate / 1000LL);
    }

    for (unsigned int i{0U}; i < ctx->nb_streams; ++i) {
        AVStream* const st{ctx->streams[i]};
        if (st == nullptr || st->codecpar == nullptr) {
            continue;
        }
        const AVCodecParameters* const par{st->codecpar};
        const char* const codecName{avcodec_get_name(par->codec_id)};

        if (par->codec_type == AVMEDIA_TYPE_VIDEO && outInfo.width == 0U) {
            outInfo.videoCodec = (codecName != nullptr) ? std::string{codecName} : std::string{};
            outInfo.width = (par->width > 0) ? static_cast<std::uint32_t>(par->width) : 0U;
            outInfo.height = (par->height > 0) ? static_cast<std::uint32_t>(par->height) : 0U;

            const AVRational fps{(st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0)
                                     ? st->avg_frame_rate
                                     : st->r_frame_rate};
            if (fps.num > 0 && fps.den > 0) {
                const double val{static_cast<double>(fps.num) / static_cast<double>(fps.den)};
                if (std::isfinite(val) && val > 0.0 && val <= 1000.0) {
                    outInfo.frameRateFps = val;
                }
            }
            const AVRational sar{av_guess_sample_aspect_ratio(ctx.get(), st, nullptr)};
            if (outInfo.width > 0U && outInfo.height > 0U) {
                const double sarF{(sar.num > 0 && sar.den > 0)
                                      ? (static_cast<double>(sar.num) / static_cast<double>(sar.den))
                                      : 1.0};
                outInfo.aspectRatio =
                    (static_cast<double>(outInfo.width) * sarF) / static_cast<double>(outInfo.height);
            }
            const AVPixFmtDescriptor* const desc{av_pix_fmt_desc_get(static_cast<AVPixelFormat>(par->format))};
            if (desc != nullptr && desc->comp[0].depth > 0) {
                outInfo.videoBitDepth = static_cast<std::uint8_t>(desc->comp[0].depth);
            }
            if (par->color_trc == AVCOL_TRC_SMPTE2084) {
                outInfo.hdrFormat = HdrFormat::Hdr10;
            } else if (par->color_trc == AVCOL_TRC_ARIB_STD_B67) {
                outInfo.hdrFormat = HdrFormat::Hlg;
            }
            for (int sdIdx{0}; sdIdx < par->nb_coded_side_data; ++sdIdx) {
                const AVPacketSideData& sd{par->coded_side_data[sdIdx]};
                if (sd.type == AV_PKT_DATA_DOVI_CONF) {
                    outInfo.hdrFormat = HdrFormat::DolbyVision;
                } else if (sd.type == AV_PKT_DATA_DYNAMIC_HDR10_PLUS &&
                           outInfo.hdrFormat != HdrFormat::DolbyVision) {
                    outInfo.hdrFormat = HdrFormat::Hdr10Plus;
                } else if (sd.type == AV_PKT_DATA_STEREO3D && sd.data != nullptr &&
                           sd.size >= sizeof(AVStereo3D)) {
                    const auto* const s3d{reinterpret_cast<const AVStereo3D*>(sd.data)};
                    outInfo.stereo3D = mapAvStereo3D(s3d->type);
                }
            }
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO &&
                   outInfo.audioStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
            AudioStreamInfo a{};
            a.codec = (codecName != nullptr) ? std::string{codecName} : std::string{};
            a.language = dictTag(st->metadata, "language");
            a.title = dictTag(st->metadata, "title");
            a.sampleRateHz = (par->sample_rate > 0) ? static_cast<std::uint32_t>(par->sample_rate) : 0U;
            a.bitrateKbps = (par->bit_rate > 0) ? static_cast<std::uint32_t>(par->bit_rate / 1000LL) : 0U;
            a.channels = (par->ch_layout.nb_channels > 0 && par->ch_layout.nb_channels <= 16)
                             ? static_cast<std::uint8_t>(par->ch_layout.nb_channels)
                             : 0U;
            a.isDefault = ((st->disposition & AV_DISPOSITION_DEFAULT) != 0);
            a.isForced = ((st->disposition & AV_DISPOSITION_FORCED) != 0);
            if (outInfo.audioCodec.empty() || a.isDefault) {
                outInfo.audioCodec = a.codec;
                outInfo.audioChannels = a.channels;
                outInfo.sampleRateHz = a.sampleRateHz;
                outInfo.bitrateKbps = a.bitrateKbps;
            }
            outInfo.audioStreams.push_back(std::move(a));
        } else if (par->codec_type == AVMEDIA_TYPE_SUBTITLE &&
                   outInfo.subtitleStreams.size() < BuiltinMediaProbe::kMaxStreamsPerKind) {
            SubtitleStreamInfo s{};
            s.codec = (codecName != nullptr) ? std::string{codecName} : std::string{};
            s.language = dictTag(st->metadata, "language");
            s.title = dictTag(st->metadata, "title");
            s.isDefault = ((st->disposition & AV_DISPOSITION_DEFAULT) != 0);
            s.isForced = ((st->disposition & AV_DISPOSITION_FORCED) != 0);
            s.isHearingImpaired = ((st->disposition & AV_DISPOSITION_HEARING_IMPAIRED) != 0);
            outInfo.subtitleStreams.push_back(std::move(s));
        }
    }
    return ProbeError::Ok;
#else
    (void)fs;
    (void)path;
    return ProbeError::UnsupportedFormat;
#endif
}

} // namespace tfm::media
