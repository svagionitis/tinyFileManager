/// @file BuiltinWavDecoder.cpp
/// @brief Implementation of zero-dependency RIFF/WAVE PCM decoder with linear 11,025 Hz resampling.
#include "BuiltinWavDecoder.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "PerceptualHash.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::uint16_t loadLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(p[0]) |
        (static_cast<std::uint16_t>(p[1]) << 8U));
}

[[nodiscard]] std::uint32_t loadLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) |
           (static_cast<std::uint32_t>(p[3]) << 24U);
}

[[nodiscard]] bool matchFourCc(const std::uint8_t* p, const char (&tag)[5]) noexcept {
    return (p[0] == static_cast<std::uint8_t>(tag[0])) &&
           (p[1] == static_cast<std::uint8_t>(tag[1])) &&
           (p[2] == static_cast<std::uint8_t>(tag[2])) &&
           (p[3] == static_cast<std::uint8_t>(tag[3]));
}

[[nodiscard]] std::int16_t clampS16(float sample) noexcept {
    const float rounded{std::round(sample)};
    if (rounded >= 32767.0f) {
        return 32767;
    }
    if (rounded <= -32768.0f) {
        return -32768;
    }
    return static_cast<std::int16_t>(rounded);
}

} // namespace

bool BuiltinWavDecoder::probeWav(const tfm::file::IFileSystem& fs,
                                 std::string_view path) {
    std::vector<std::uint8_t> hdr{};
    if (fs.readRange(path, 0U, 12U, hdr) != tfm::file::FileError::Ok) {
        return false;
    }
    if (hdr.size() < 12U) {
        return false;
    }
    return matchFourCc(hdr.data(), "RIFF") && matchFourCc(hdr.data() + 8U, "WAVE");
}

DecodeError BuiltinWavDecoder::decodeAudioPcm(const tfm::file::IFileSystem& fs,
                                              std::string_view path,
                                              std::uint32_t maxDurationSec,
                                              const tfm::file::CancelToken& cancel,
                                              AudioPcmBuffer& outPcm) {
    outPcm = AudioPcmBuffer{};
    if (cancel.isCanceled()) {
        return DecodeError::Canceled;
    }

    tfm::file::FileStat st{};
    const tfm::file::FileError stErr{fs.stat(path, st)};
    if (stErr != tfm::file::FileError::Ok) {
        return DecodeError::IoError;
    }
    if (st.isDirectory || (st.sizeBytes < 44U)) {
        return DecodeError::MalformedStream;
    }

    std::vector<std::uint8_t> riffHdr{};
    if (fs.readRange(path, 0U, 12U, riffHdr) != tfm::file::FileError::Ok) {
        return DecodeError::IoError;
    }
    if ((riffHdr.size() < 12U) || !matchFourCc(riffHdr.data(), "RIFF") ||
        !matchFourCc(riffHdr.data() + 8U, "WAVE")) {
        return DecodeError::UnsupportedFormat;
    }

    bool hasFmt{false};
    bool hasData{false};
    std::uint16_t audioFormat{0U};
    std::uint16_t channels{0U};
    std::uint32_t sampleRate{0U};
    std::uint16_t bitsPerSample{0U};
    std::uint64_t dataOffset{0U};
    std::uint64_t dataSize{0U};

    std::uint64_t offset{12U};
    std::vector<std::uint8_t> chunkHdr{};
    for (std::size_t chunkIdx{0U}; (chunkIdx < kMaxWavChunks) && (offset + 8U <= st.sizeBytes); ++chunkIdx) {
        if (cancel.isCanceled()) {
            return DecodeError::Canceled;
        }
        if (fs.readRange(path, offset, 8U, chunkHdr) != tfm::file::FileError::Ok) {
            return DecodeError::IoError;
        }
        if (chunkHdr.size() < 8U) {
            return DecodeError::MalformedStream;
        }

        const std::uint64_t chunkSize{static_cast<std::uint64_t>(loadLe32(chunkHdr.data() + 4U))};
        const std::uint64_t payloadOffset{offset + 8U};
        if (chunkSize > (st.sizeBytes - payloadOffset)) {
            return DecodeError::MalformedStream;
        }

        if (matchFourCc(chunkHdr.data(), "fmt ")) {
            if (chunkSize < 16U) {
                return DecodeError::MalformedStream;
            }
            std::vector<std::uint8_t> fmtBytes{};
            if (fs.readRange(path, payloadOffset, 16U, fmtBytes) != tfm::file::FileError::Ok) {
                return DecodeError::IoError;
            }
            if (fmtBytes.size() < 16U) {
                return DecodeError::MalformedStream;
            }
            audioFormat = loadLe16(fmtBytes.data());
            channels = loadLe16(fmtBytes.data() + 2U);
            sampleRate = loadLe32(fmtBytes.data() + 4U);
            bitsPerSample = loadLe16(fmtBytes.data() + 14U);
            hasFmt = true;
        } else if (matchFourCc(chunkHdr.data(), "data")) {
            dataOffset = payloadOffset;
            dataSize = chunkSize;
            hasData = true;
            if (hasFmt) {
                break;
            }
        }

        const std::uint64_t paddedSize{chunkSize + (chunkSize & 1U)};
        if (paddedSize > (st.sizeBytes - payloadOffset)) {
            break;
        }
        offset = payloadOffset + paddedSize;
    }

    if (!hasFmt || !hasData) {
        return DecodeError::MalformedStream;
    }
    if ((audioFormat != 1U) || ((bitsPerSample != 8U) && (bitsPerSample != 16U))) {
        return DecodeError::UnsupportedFormat;
    }
    if ((channels == 0U) || (channels > kMaxChannels) ||
        (sampleRate < kMinSampleRateHz) || (sampleRate > kMaxSampleRateHz)) {
        return DecodeError::MalformedStream;
    }

    const std::size_t bytesPerSample{static_cast<std::size_t>(bitsPerSample / 8U)};
    const std::size_t frameAlign{static_cast<std::size_t>(channels) * bytesPerSample};
    if ((frameAlign == 0U) || (dataSize < static_cast<std::uint64_t>(frameAlign))) {
        return DecodeError::MalformedStream;
    }

    const std::uint64_t totalSrcFrames{dataSize / static_cast<std::uint64_t>(frameAlign)};
    outPcm.durationMs = (totalSrcFrames * 1000U) / static_cast<std::uint64_t>(sampleRate);
    outPcm.sampleRateHz = kAudioSampleRateHz;

    const std::uint64_t maxSec{(maxDurationSec > 0U) ? static_cast<std::uint64_t>(maxDurationSec) : 120U};
    const std::uint64_t maxSrcFrames{maxSec * static_cast<std::uint64_t>(sampleRate)};
    const std::uint64_t framesToDecode{
        (totalSrcFrames < maxSrcFrames) ? totalSrcFrames : maxSrcFrames};

    // Stream PCM frames into mono float buffer in bounded 64 KiB chunks.
    std::vector<float> monoSrc{};
    monoSrc.reserve(static_cast<std::size_t>(framesToDecode));

    constexpr std::size_t kChunkTarget{65536U};
    const std::size_t chunkBytes{(kChunkTarget / frameAlign) * frameAlign};
    std::vector<std::uint8_t> rawBuf{};
    std::uint64_t framesRead{0U};
    std::uint64_t curOff{dataOffset};

    while (framesRead < framesToDecode) {
        if (cancel.isCanceled()) {
            outPcm.samples.clear();
            return DecodeError::Canceled;
        }
        const std::uint64_t remBytes{(framesToDecode - framesRead) * static_cast<std::uint64_t>(frameAlign)};
        const std::size_t toRead{(remBytes < static_cast<std::uint64_t>(chunkBytes))
                                     ? static_cast<std::size_t>(remBytes)
                                     : chunkBytes};
        if (fs.readRange(path, curOff, toRead, rawBuf) != tfm::file::FileError::Ok) {
            outPcm.samples.clear();
            return DecodeError::IoError;
        }
        const std::size_t gotFrames{rawBuf.size() / frameAlign};
        if (gotFrames == 0U) {
            break;
        }

        const float invCh{1.0f / static_cast<float>(channels)};
        for (std::size_t f{0U}; f < gotFrames; ++f) {
            const std::uint8_t* const fPtr{rawBuf.data() + (f * frameAlign)};
            float acc{0.0f};
            for (std::uint16_t ch{0U}; ch < channels; ++ch) {
                if (bitsPerSample == 16U) {
                    const std::uint16_t u16{loadLe16(fPtr + (static_cast<std::size_t>(ch) * 2U))};
                    std::int16_t s16{0};
                    std::memcpy(&s16, &u16, sizeof(s16));
                    acc += static_cast<float>(s16);
                } else {
                    const int centered{static_cast<int>(fPtr[ch]) - 128};
                    acc += static_cast<float>(centered * 256);
                }
            }
            monoSrc.push_back(acc * invCh);
        }

        framesRead += static_cast<std::uint64_t>(gotFrames);
        curOff += static_cast<std::uint64_t>(gotFrames * frameAlign);
    }

    if (monoSrc.empty()) {
        return DecodeError::MalformedStream;
    }

    // Linearly resample monoSrc from sampleRate -> kAudioSampleRateHz (11,025 Hz).
    if (sampleRate == kAudioSampleRateHz) {
        outPcm.samples.resize(monoSrc.size());
        for (std::size_t i{0U}; i < monoSrc.size(); ++i) {
            outPcm.samples[i] = clampS16(monoSrc[i]);
        }
        return DecodeError::Ok;
    }

    const double step{static_cast<double>(sampleRate) / static_cast<double>(kAudioSampleRateHz)};
    const std::size_t outCount{static_cast<std::size_t>(
        static_cast<double>(monoSrc.size()) / step)};
    outPcm.samples.resize(outCount);

    for (std::size_t i{0U}; i < outCount; ++i) {
        const double srcPos{static_cast<double>(i) * step};
        const std::size_t idx0{static_cast<std::size_t>(srcPos)};
        const std::size_t idx1{(idx0 + 1U < monoSrc.size()) ? (idx0 + 1U) : (monoSrc.size() - 1U)};
        const float frac{static_cast<float>(srcPos - static_cast<double>(idx0))};
        const float val{monoSrc[idx0] + (frac * (monoSrc[idx1] - monoSrc[idx0]))};
        outPcm.samples[i] = clampS16(val);
    }
    return DecodeError::Ok;
}

} // namespace tfm::media
