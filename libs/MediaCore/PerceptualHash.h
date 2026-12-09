/// @file PerceptualHash.h
/// @brief Zero-dependency, zero-heap C++17 video pHash/dHash and audio sub-band fingerprinting.
#pragma once

#include <cstddef>
#include <cstdint>

#include <array>
#include <vector>

namespace tfm::media {

/// @brief Canonical video perceptual hash input frame dimensions (32x32 grayscale).
inline constexpr std::uint32_t kVideoHashWidth{32U};
inline constexpr std::uint32_t kVideoHashHeight{32U};
inline constexpr std::size_t kVideoHashPixels{1024U};
inline constexpr std::size_t kMaxVideoFpFrames{256U};

/// @brief Canonical audio acoustic fingerprinting parameters (11,025 Hz mono PCM).
inline constexpr std::uint32_t kAudioSampleRateHz{11025U};
inline constexpr std::size_t kAudioFftSize{2048U};
inline constexpr std::size_t kAudioHopSize{1024U};
inline constexpr std::size_t kAudioBandCount{33U};
inline constexpr std::size_t kMaxAudioFpFrames{1400U};

/// @brief Version tag stored alongside serialized fingerprints for cache invalidation.
inline constexpr std::uint32_t kPerceptualAlgoVersion{1U};

/// @struct VideoFpCompareOpts
/// @brief Thresholds controlling temporal video fingerprint comparison.
struct VideoFpCompareOpts final {
    std::uint32_t maxFrameHamming{10U};     ///< Max differing bits (of 64) per matching frame.
    std::uint32_t maxTemporalShift{1U};     ///< Allowed frame-index shift window [-S, +S].
    float minDurationRatio{0.90f};          ///< Min shorter/longer duration ratio when > 0.
    std::uint64_t maxDurationDiffMs{120000U}; ///< Max absolute duration delta in milliseconds.
};

/// @struct VideoFpMatchResult
/// @brief Result of comparing two temporal video perceptual fingerprints.
struct VideoFpMatchResult final {
    float similarity{0.0f};                 ///< Fraction of matched aligned frames in [0.0, 1.0].
    std::uint32_t matchedFrames{0U};        ///< Number of frame pairs within maxFrameHamming.
    std::uint32_t comparedFrames{0U};       ///< Total aligned frame pairs evaluated at bestShift.
    std::int32_t bestShift{0};              ///< Optimal temporal frame offset.
    bool durationCompatible{false};         ///< True when duration pre-filter passed.
};

/// @struct AudioFpCompareOpts
/// @brief Thresholds controlling sliding-window audio acoustic fingerprint comparison.
struct AudioFpCompareOpts final {
    std::uint32_t maxShiftFrames{54U};      ///< Max sliding alignment shift (~5s at 10.8 fps).
    float maxBer{0.30f};                    ///< Reference Bit Error Rate threshold for duplicates.
    float minDurationRatio{0.90f};          ///< Min shorter/longer duration ratio when > 0.
    std::uint64_t maxDurationDiffMs{15000U}; ///< Max absolute duration delta in milliseconds.
    std::size_t minOverlapFrames{16U};      ///< Minimum overlapping frames required to score.
};

/// @struct AudioFpMatchResult
/// @brief Result of comparing two audio acoustic sub-fingerprints.
struct AudioFpMatchResult final {
    float similarity{0.0f};                 ///< Normalized similarity in [0.0, 1.0].
    float bestBer{1.0f};                    ///< Minimum Bit Error Rate in [0.0, 1.0].
    std::int32_t bestShiftFrames{0};        ///< Optimal frame alignment shift.
    std::size_t overlapFrames{0U};          ///< Overlapping frames compared at bestShiftFrames.
    bool durationCompatible{false};         ///< True when duration pre-filter passed.
};

/// @brief Count set bits in a 32-bit unsigned integer (portable SWAR).
/// @param[in] bits Input bitmask.
/// @return Number of 1-bits in [0, 32].
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::uint32_t popcount32(std::uint32_t bits) noexcept;

/// @brief Count set bits in a 64-bit unsigned integer (portable SWAR).
/// @param[in] bits Input bitmask.
/// @return Number of 1-bits in [0, 64].
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::uint32_t popcount64(std::uint64_t bits) noexcept;

/// @brief Compute Hamming distance between two 32-bit fingerprints.
/// @param[in] a First 32-bit fingerprint.
/// @param[in] b Second 32-bit fingerprint.
/// @return Number of differing bits in [0, 32].
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::uint32_t hamming32(std::uint32_t a, std::uint32_t b) noexcept;

/// @brief Compute Hamming distance between two 64-bit fingerprints.
/// @param[in] a First 64-bit fingerprint.
/// @param[in] b Second 64-bit fingerprint.
/// @return Number of differing bits in [0, 64].
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::uint32_t hamming64(std::uint64_t a, std::uint64_t b) noexcept;

/// @brief Bilinearly resize an arbitrary 8-bit grayscale image to 32x32.
/// @param[in] src Pointer to row-major grayscale pixels (srcW * srcH bytes).
/// @param[in] srcW Source width in pixels (must be > 0).
/// @param[in] srcH Source height in pixels (must be > 0).
/// @param[out] outGray Destination 32x32 grayscale buffer.
/// @return True on success; false if src is null or dimensions are zero.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] bool resizeGray32x32(const std::uint8_t* src,
                                   std::uint32_t srcW,
                                   std::uint32_t srcH,
                                   std::array<std::uint8_t, kVideoHashPixels>& outGray) noexcept;

/// @brief Compute a 64-bit 2D DCT perceptual hash (pHash) from a 32x32 grayscale frame.
/// @param[in] gray32x32 Row-major 32x32 8-bit luma frame.
/// @return 64-bit pHash (bit 0 reserved for DC stability; bits 1..63 encode 63 AC modes).
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::uint64_t computeVideoPhash(
    const std::array<std::uint8_t, kVideoHashPixels>& gray32x32) noexcept;

/// @brief Compute a 64-bit horizontal gradient difference hash (dHash) from a 32x32 frame.
/// @param[in] gray32x32 Row-major 32x32 8-bit luma frame.
/// @return 64-bit dHash encoding 8x8 adjacent horizontal gradient comparisons.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::uint64_t computeVideoDhash(
    const std::array<std::uint8_t, kVideoHashPixels>& gray32x32) noexcept;

/// @brief Compare two temporal sequences of 64-bit video frame hashes with shift tolerance.
/// @param[in] hashesA Pointer to first video's frame hashes.
/// @param[in] countA Number of frame hashes in hashesA.
/// @param[in] durationMsA First video duration in milliseconds (0 = unknown/skip duration filter).
/// @param[in] hashesB Pointer to second video's frame hashes.
/// @param[in] countB Number of frame hashes in hashesB.
/// @param[in] durationMsB Second video duration in milliseconds (0 = unknown/skip duration filter).
/// @param[in] opts Comparison tolerances.
/// @return Match result containing similarity in [0.0, 1.0], matched frame count, and best shift.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] VideoFpMatchResult compareVideoFp(const std::uint64_t* hashesA,
                                                std::size_t countA,
                                                std::uint64_t durationMsA,
                                                const std::uint64_t* hashesB,
                                                std::size_t countB,
                                                std::uint64_t durationMsB,
                                                const VideoFpCompareOpts& opts = {}) noexcept;

/// @brief Extract 32-bit Haitsma-Kalker sub-band spectral fingerprints from 11,025 Hz mono PCM.
/// @param[in] pcmMono11k Pointer to signed 16-bit mono PCM samples at 11,025 Hz.
/// @param[in] sampleCount Number of samples in pcmMono11k.
/// @param[out] outSubHashes Caller-provided output buffer for 32-bit sub-fingerprints.
/// @param[in] maxOutFrames Capacity of outSubHashes (capped internally at kMaxAudioFpFrames).
/// @return Number of 32-bit sub-fingerprint frames written to outSubHashes.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] std::size_t computeAudioFp(const std::int16_t* pcmMono11k,
                                         std::size_t sampleCount,
                                         std::uint32_t* outSubHashes,
                                         std::size_t maxOutFrames) noexcept;

/// @brief Compare two audio sub-fingerprints via sliding-window Bit Error Rate (BER).
/// @param[in] fpA Pointer to first track's 32-bit sub-fingerprints.
/// @param[in] countA Number of frames in fpA.
/// @param[in] durationMsA First track duration in milliseconds (0 = unknown/skip duration filter).
/// @param[in] fpB Pointer to second track's 32-bit sub-fingerprints.
/// @param[in] countB Number of frames in fpB.
/// @param[in] durationMsB Second track duration in milliseconds (0 = unknown/skip duration filter).
/// @param[in] opts Sliding-window alignment and duration tolerances.
/// @return Match result with minimum BER, best shift, overlap count, and normalized similarity.
/// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
[[nodiscard]] AudioFpMatchResult compareAudioFp(const std::uint32_t* fpA,
                                                std::size_t countA,
                                                std::uint64_t durationMsA,
                                                const std::uint32_t* fpB,
                                                std::size_t countB,
                                                std::uint64_t durationMsB,
                                                const AudioFpCompareOpts& opts = {}) noexcept;

/// @brief Serialize a video fingerprint vector into a deterministic big-endian BLOB.
/// @param[in] hashes Video frame hashes.
/// @param[out] outBlob Cleared and populated with big-endian bytes.
void serializeVideoFp(const std::vector<std::uint64_t>& hashes,
                      std::vector<std::uint8_t>& outBlob);

/// @brief Deserialize a big-endian BLOB into a video fingerprint vector with bounds validation.
/// @param[in] data Pointer to BLOB bytes.
/// @param[in] len Number of bytes in data.
/// @param[out] outHashes Cleared and populated on success.
/// @return True if len is valid (multiple of 8, <= kMaxVideoFpFrames * 8); false otherwise.
[[nodiscard]] bool deserializeVideoFp(const std::uint8_t* data,
                                      std::size_t len,
                                      std::vector<std::uint64_t>& outHashes);

/// @brief Serialize an audio sub-fingerprint vector into a deterministic big-endian BLOB.
/// @param[in] subHashes Audio 32-bit sub-fingerprint frames.
/// @param[out] outBlob Cleared and populated with big-endian bytes.
void serializeAudioFp(const std::vector<std::uint32_t>& subHashes,
                      std::vector<std::uint8_t>& outBlob);

/// @brief Deserialize a big-endian BLOB into an audio sub-fingerprint vector with bounds validation.
/// @param[in] data Pointer to BLOB bytes.
/// @param[in] len Number of bytes in data.
/// @param[out] outSubHashes Cleared and populated on success.
/// @return True if len is valid (multiple of 4, <= kMaxAudioFpFrames * 4); false otherwise.
[[nodiscard]] bool deserializeAudioFp(const std::uint8_t* data,
                                      std::size_t len,
                                      std::vector<std::uint32_t>& outSubHashes);

} // namespace tfm::media
