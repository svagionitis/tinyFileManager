/// @file BuiltinWavDecoder.h
/// @brief Zero-dependency pure C++17 RIFF/WAVE PCM decoder with 11,025 Hz mono resampling.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

#include "IMediaDecoder.h"

namespace tfm::file {
class CancelToken;
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @class BuiltinWavDecoder
/// @brief Bounded RIFF/WAVE parser reading via IFileSystem::readRange() with zero external deps.
class BuiltinWavDecoder final {
public:
    static constexpr std::size_t kMaxWavChunks{64U};
    static constexpr std::uint32_t kMinSampleRateHz{4000U};
    static constexpr std::uint32_t kMaxSampleRateHz{192000U};
    static constexpr std::uint16_t kMaxChannels{8U};

    /// @brief Check whether a file begins with a valid RIFF/WAVE header signature.
    /// @param[in] fs Filesystem seam.
    /// @param[in] path File path to inspect.
    /// @return True if the file starts with "RIFF....WAVE"; false otherwise.
    [[nodiscard]] static bool probeWav(const tfm::file::IFileSystem& fs,
                                       std::string_view path);

    /// @brief Decode an uncompressed 8-bit or 16-bit PCM WAV file into 11,025 Hz mono PCM.
    /// @param[in] fs Filesystem seam.
    /// @param[in] path File path to decode.
    /// @param[in] maxDurationSec Maximum audio duration to decode in seconds.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outPcm Cleared and populated with 11,025 Hz mono signed 16-bit samples.
    /// @return DecodeError::Ok on success, or MalformedStream / UnsupportedFormat / IoError / Canceled.
    [[nodiscard]] static DecodeError decodeAudioPcm(const tfm::file::IFileSystem& fs,
                                                    std::string_view path,
                                                    std::uint32_t maxDurationSec,
                                                    const tfm::file::CancelToken& cancel,
                                                    AudioPcmBuffer& outPcm);
};

} // namespace tfm::media
