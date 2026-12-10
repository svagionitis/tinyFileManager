/// @file ExternalWhisperGenerator.cpp
/// @brief Implementation of ExternalWhisperGenerator and ISubtitleGenerator factory/helpers.
#include "ExternalWhisperGenerator.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "BuiltinWavDecoder.h"
#include "CancelToken.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "NativeWhisperGenerator.h"
#include "ProcessPipe.h"
#include "SrtCodec.h"

namespace tfm::media {

namespace {

class TempFileGuard final {
public:
    explicit TempFileGuard(std::string path) noexcept : path_{std::move(path)} {}
    ~TempFileGuard() {
        if (!path_.empty()) {
            (void)std::remove(path_.c_str());
        }
    }
    TempFileGuard(const TempFileGuard&) = delete;
    TempFileGuard& operator=(const TempFileGuard&) = delete;

    [[nodiscard]] const std::string& path() const noexcept { return path_; }

private:
    std::string path_{};
};

[[nodiscard]] bool writeBytesToDisk(const std::string& path,
                                    const std::vector<std::uint8_t>& bytes) {
    std::ofstream ofs{path, std::ios::binary | std::ios::trunc};
    if (!ofs.is_open()) {
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
}

} // namespace

std::string_view asrBackendName(AsrBackend backend) noexcept {
    switch (backend) {
        case AsrBackend::Auto:
            return "auto";
        case AsrBackend::WhisperNative:
            return "whisper";
        case AsrBackend::WhisperCli:
            return "whisper-cli";
        case AsrBackend::None:
            return "none";
    }
    return "auto";
}

bool parseAsrBackend(std::string_view text, AsrBackend& outBackend) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "auto")) {
        outBackend = AsrBackend::Auto;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "whisper") ||
        tfm::file::equalsIgnoreCase(text, "whisper-native")) {
        outBackend = AsrBackend::WhisperNative;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "whisper-cli")) {
        outBackend = AsrBackend::WhisperCli;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "none")) {
        outBackend = AsrBackend::None;
        return true;
    }
    return false;
}

std::unique_ptr<ISubtitleGenerator> createSubGenerator(AsrBackend backend,
                                                       std::string_view whisperCliPath) {
    if (backend == AsrBackend::None) {
        return nullptr;
    }
    if (backend == AsrBackend::Auto || backend == AsrBackend::WhisperNative) {
        auto native{std::make_unique<NativeWhisperGenerator>()};
        if (native->isAvailable()) {
            return native;
        }
        if (backend == AsrBackend::WhisperNative) {
            return nullptr;
        }
    }
    auto cli{std::make_unique<ExternalWhisperGenerator>(whisperCliPath)};
    return cli->isAvailable() ? std::move(cli) : nullptr;
}

ExternalWhisperGenerator::ExternalWhisperGenerator(std::string_view explicitPath) {
    if (!explicitPath.empty()) {
        if (explicitPath.find('\0') == std::string_view::npos &&
            findExecutableInPath(explicitPath, exePath_)) {
            available_ = true;
        }
        return;
    }
    if (findExecutableInPath("whisper-cli", exePath_)) {
        available_ = true;
    }
}

AsrError ExternalWhisperGenerator::generate(const tfm::file::IFileSystem& fs,
                                            const IMediaDecoder* decoder,
                                            std::string_view mediaPath,
                                            const AsrOptions& opts,
                                            const tfm::file::CancelToken& cancel,
                                            std::vector<SubtitleCue>& outCues,
                                            CueStreamFn onCue) const {
    outCues.clear();
    if (!available_) {
        return AsrError::Unavailable;
    }
    if (cancel.isCanceled()) {
        return AsrError::Canceled;
    }
    if (mediaPath.empty() || mediaPath.find('\0') != std::string_view::npos) {
        return AsrError::DecodeFailed;
    }
    if (opts.modelPath.empty() || opts.modelPath.find('\0') != std::string::npos ||
        !fs.exists(opts.modelPath)) {
        return AsrError::ModelNotFound;
    }

    // Extract 16 kHz mono PCM via decoder or BuiltinWavDecoder.
    AudioPcmBuffer pcm{};
    if (decoder != nullptr) {
        const DecodeError decErr{decoder->decodeAudioAtRate(
            mediaPath, SrtCodec::kWhisperSampleRateHz, opts.maxDurationSec, cancel, pcm)};
        if (decErr == DecodeError::Canceled) {
            return AsrError::Canceled;
        }
        if (decErr != DecodeError::Ok || pcm.samples.empty()) {
            return AsrError::DecodeFailed;
        }
    } else {
        AudioPcmBuffer wav11k{};
        const DecodeError wavErr{
            BuiltinWavDecoder::decodeAudioPcm(fs, mediaPath, opts.maxDurationSec, cancel, wav11k)};
        if (wavErr == DecodeError::Canceled) {
            return AsrError::Canceled;
        }
        if (wavErr != DecodeError::Ok || wav11k.samples.empty()) {
            return AsrError::DecodeFailed;
        }
        const double ratio{static_cast<double>(wav11k.sampleRateHz) /
                           static_cast<double>(SrtCodec::kWhisperSampleRateHz)};
        const std::size_t outCount{
            static_cast<std::size_t>(static_cast<double>(wav11k.samples.size()) / ratio)};
        pcm.sampleRateHz = SrtCodec::kWhisperSampleRateHz;
        pcm.samples.resize(outCount);
        for (std::size_t i{0U}; i < outCount; ++i) {
            const std::size_t srcIdx{std::min(
                wav11k.samples.size() - 1U,
                static_cast<std::size_t>(static_cast<double>(i) * ratio))};
            pcm.samples[i] = wav11k.samples[srcIdx];
        }
    }

    const std::size_t chunkSamples{
        (opts.chunkSeconds > 0U)
            ? (static_cast<std::size_t>(opts.chunkSeconds) * SrtCodec::kWhisperSampleRateHz)
            : pcm.samples.size()};

    const std::filesystem::path tmpDir{std::filesystem::temp_directory_path()};
    std::size_t offsetSamples{0U};
    std::uint32_t chunkIdx{0U};

    while (offsetSamples < pcm.samples.size()) {
        if (cancel.isCanceled()) {
            return AsrError::Canceled;
        }
        const std::size_t count{
            std::min(chunkSamples, pcm.samples.size() - offsetSamples)};
        std::vector<std::int16_t> slice(
            pcm.samples.begin() + static_cast<std::ptrdiff_t>(offsetSamples),
            pcm.samples.begin() + static_cast<std::ptrdiff_t>(offsetSamples + count));

        std::vector<std::uint8_t> wavBytes{};
        if (!SrtCodec::encodeWavMono(slice, SrtCodec::kWhisperSampleRateHz, wavBytes)) {
            return AsrError::DecodeFailed;
        }

        const std::string tmpPath{
            (tmpDir / ("tfm_whisper_chunk_" + std::to_string(chunkIdx) + ".wav")).string()};
        const TempFileGuard cleanup{tmpPath};
        if (!writeBytesToDisk(tmpPath, wavBytes)) {
            return AsrError::ProcessFailed;
        }

        std::vector<std::string> argv{
            exePath_, "-m", opts.modelPath, "-f", tmpPath,
            "-l", opts.language.empty() ? std::string{"auto"} : opts.language};
        if (opts.taskMode == AsrTaskMode::TranslateToEnglish) {
            argv.push_back("-tr");
        }
        if (opts.threads > 0U) {
            argv.push_back("-t");
            argv.push_back(std::to_string(std::min<std::uint32_t>(opts.threads, 16U)));
        }

        ProcessPipeOpts pipeOpts{};
        pipeOpts.timeoutMs = opts.timeoutMs;
        pipeOpts.maxStdoutBytes = 4U * 1024U * 1024U;
        std::vector<std::uint8_t> rawOut{};
        const DecodeError pipeErr{runProcessPipe(argv, pipeOpts, cancel, rawOut)};
        if (pipeErr == DecodeError::Canceled) {
            return AsrError::Canceled;
        }
        if (pipeErr == DecodeError::Timeout) {
            return AsrError::Timeout;
        }
        if (pipeErr == DecodeError::OutputLimitExceeded) {
            return AsrError::OutputLimitExceeded;
        }
        if (pipeErr != DecodeError::Ok) {
            return AsrError::ProcessFailed;
        }

        const std::string_view textOut{
            reinterpret_cast<const char*>(rawOut.data()), rawOut.size()};
        const std::uint64_t offsetMs{
            (static_cast<std::uint64_t>(offsetSamples) * 1000ULL) / SrtCodec::kWhisperSampleRateHz};
        std::vector<SubtitleCue> chunkCues{};
        if (SrtCodec::parseWhisperLines(textOut, offsetMs, chunkCues)) {
            for (SubtitleCue& cue : chunkCues) {
                if (onCue) {
                    onCue(cue);
                }
                if (outCues.size() < SrtCodec::kMaxCues) {
                    outCues.push_back(std::move(cue));
                }
            }
        }

        offsetSamples += count;
        ++chunkIdx;
    }

    return outCues.empty() ? AsrError::ParseError : AsrError::Ok;
}

} // namespace tfm::media
