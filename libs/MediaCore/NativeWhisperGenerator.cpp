/// @file NativeWhisperGenerator.cpp
/// @brief Implementation of optional in-process whisper.cpp C-API subtitle generator.
#include "NativeWhisperGenerator.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "CancelToken.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "SrtCodec.h"

#if defined(TFM_HAS_WHISPER)
#include <whisper.h>
#endif

namespace tfm::media {

#if defined(TFM_HAS_WHISPER)

namespace {

struct WhisperCtxDeleter final {
    void operator()(whisper_context* ctx) const noexcept {
        if (ctx != nullptr) {
            whisper_free(ctx);
        }
    }
};

struct StreamBridge final {
    const tfm::file::CancelToken* cancel{nullptr};
    CueStreamFn* onCue{nullptr};
    std::vector<SubtitleCue>* outCues{nullptr};
};

void onWhisperSegment(whisper_context* ctx, whisper_state*, int nNew, void* userData) {
    auto* const bridge{static_cast<StreamBridge*>(userData)};
    if (bridge == nullptr || ctx == nullptr) {
        return;
    }
    const int total{whisper_full_n_segments(ctx)};
    const int startIdx{std::max(0, total - nNew)};
    for (int i{startIdx}; i < total; ++i) {
        const std::int64_t t0{whisper_full_get_segment_t0(ctx, i)};
        const std::int64_t t1{whisper_full_get_segment_t1(ctx, i)};
        const char* const txt{whisper_full_get_segment_text(ctx, i)};
        if (txt == nullptr) {
            continue;
        }
        SubtitleCue cue{};
        cue.startMs = (t0 > 0) ? static_cast<std::uint64_t>(t0) * 10ULL : 0U;
        cue.endMs = (t1 > 0) ? static_cast<std::uint64_t>(t1) * 10ULL : cue.startMs;
        cue.text = txt;
        if (bridge->outCues != nullptr && bridge->outCues->size() < SrtCodec::kMaxCues) {
            bridge->outCues->push_back(cue);
        }
        if (bridge->onCue != nullptr && *bridge->onCue) {
            (*bridge->onCue)(cue);
        }
    }
}

bool onWhisperAbort(void* userData) {
    const auto* const bridge{static_cast<const StreamBridge*>(userData)};
    return (bridge != nullptr && bridge->cancel != nullptr) && bridge->cancel->isCanceled();
}

} // namespace

bool NativeWhisperGenerator::isAvailable() const noexcept {
    return true;
}

AsrError NativeWhisperGenerator::generate(const tfm::file::IFileSystem& fs,
                                          const IMediaDecoder* decoder,
                                          std::string_view mediaPath,
                                          const AsrOptions& opts,
                                          const tfm::file::CancelToken& cancel,
                                          std::vector<SubtitleCue>& outCues,
                                          CueStreamFn onCue) const {
    outCues.clear();
    if (cancel.isCanceled()) {
        return AsrError::Canceled;
    }
    if (opts.modelPath.empty() || opts.modelPath.find('\0') != std::string::npos ||
        !fs.exists(opts.modelPath)) {
        return AsrError::ModelNotFound;
    }
    if (decoder == nullptr) {
        return AsrError::DecodeFailed;
    }

    AudioPcmBuffer pcm{};
    const DecodeError decErr{decoder->decodeAudioAtRate(
        mediaPath, SrtCodec::kWhisperSampleRateHz, opts.maxDurationSec, cancel, pcm)};
    if (decErr == DecodeError::Canceled) {
        return AsrError::Canceled;
    }
    if (decErr != DecodeError::Ok || pcm.samples.empty()) {
        return AsrError::DecodeFailed;
    }

    std::vector<float> samplesF32(pcm.samples.size(), 0.0F);
    for (std::size_t i{0U}; i < pcm.samples.size(); ++i) {
        samplesF32[i] = static_cast<float>(pcm.samples[i]) / 32768.0F;
    }

    whisper_context_params cparams{whisper_context_default_params()};
    std::unique_ptr<whisper_context, WhisperCtxDeleter> ctx{
        whisper_init_from_file_with_params(opts.modelPath.c_str(), cparams)};
    if (!ctx) {
        return AsrError::ModelNotFound;
    }

    whisper_full_params wparams{whisper_full_default_params(WHISPER_SAMPLING_GREEDY)};
    const std::uint32_t hwThreads{
        std::max<std::uint32_t>(1U, std::min<std::uint32_t>(16U, std::thread::hardware_concurrency()))};
    wparams.n_threads = static_cast<int>(
        (opts.threads > 0U) ? std::min<std::uint32_t>(opts.threads, 16U) : hwThreads);
    wparams.translate = (opts.taskMode == AsrTaskMode::TranslateToEnglish);
    wparams.language = opts.language.empty() ? "auto" : opts.language.c_str();
    wparams.print_progress = false;
    wparams.print_realtime = false;
    wparams.print_timestamps = false;

    StreamBridge bridge{&cancel, &onCue, &outCues};
    wparams.new_segment_callback = &onWhisperSegment;
    wparams.new_segment_callback_user_data = &bridge;
    wparams.abort_callback = &onWhisperAbort;
    wparams.abort_callback_user_data = &bridge;

    const int rc{whisper_full(ctx.get(), wparams, samplesF32.data(),
                              static_cast<int>(samplesF32.size()))};
    if (cancel.isCanceled()) {
        return AsrError::Canceled;
    }
    if (rc != 0) {
        return AsrError::ProcessFailed;
    }
    return outCues.empty() ? AsrError::ParseError : AsrError::Ok;
}

#else

bool NativeWhisperGenerator::isAvailable() const noexcept {
    return false;
}

AsrError NativeWhisperGenerator::generate(const tfm::file::IFileSystem&,
                                          const IMediaDecoder*,
                                          std::string_view,
                                          const AsrOptions&,
                                          const tfm::file::CancelToken&,
                                          std::vector<SubtitleCue>& outCues,
                                          CueStreamFn) const {
    outCues.clear();
    return AsrError::Unavailable;
}

#endif

} // namespace tfm::media
