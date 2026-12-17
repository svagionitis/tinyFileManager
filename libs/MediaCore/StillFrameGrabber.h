/// @file StillFrameGrabber.h
/// @brief Still / thumbnail frame-grabber via FFmpeg & GStreamer (programmatic & CLI).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

namespace tfm::file {
class CancelToken;
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @enum StillGrabBackend
/// @brief Selectable still-frame extraction backend (programmatic or CLI).
enum class StillGrabBackend : std::uint8_t {
    Auto = 0U,         ///< NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg -> ExternalGStreamer.
    NativeFfmpeg,      ///< Programmatic in-process libavformat/libavcodec/libswscale.
    NativeGStreamer,   ///< Programmatic in-process GStreamer appsink + jpegenc/pngenc.
    ExternalFfmpeg,    ///< Non-programmatic CLI `ffmpeg -f image2pipe`.
    ExternalGStreamer  ///< Non-programmatic CLI `gst-launch-1.0` jpegenc/pngenc fdsink.
};

/// @enum StillImageFormat
/// @brief Encoded output image format for extracted stills.
enum class StillImageFormat : std::uint8_t {
    Jpeg = 0U, ///< JPEG image (`.jpg`).
    Png        ///< Lossless PNG image (`.png`).
};

/// @enum StillCollisionPolicy
/// @brief Behavior when the destination still file already exists.
enum class StillCollisionPolicy : std::uint8_t {
    SkipExisting = 0U, ///< Leave existing file untouched and return SkippedExisting.
    Overwrite          ///< Atomically replace existing file.
};

/// @enum StillGrabError
/// @brief Deterministic status codes returned by StillFrameGrabber.
enum class StillGrabError : std::uint8_t {
    Ok = 0U,         ///< Still extracted, validated, and persisted atomically.
    SkippedExisting, ///< Destination file already existed under SkipExisting policy.
    Unavailable,     ///< Requested backend is not compiled in or CLI binary not found.
    InvalidPath,     ///< Empty path, NUL byte, or `..` path traversal rejected.
    IoError,         ///< Missing source video, subprocess I/O failure, or write failure.
    MalformedImage,  ///< Captured bytes failed JPEG/PNG magic or size-cap validation.
    Timeout,         ///< Subprocess exceeded wall-clock timeout.
    Canceled         ///< Cooperative cancellation requested via CancelToken.
};

/// @struct StillGrabOpts
/// @brief Bounded configuration for still/thumbnail extraction.
struct StillGrabOpts final {
    StillGrabBackend backend{StillGrabBackend::Auto};
    StillImageFormat format{StillImageFormat::Jpeg};
    StillCollisionPolicy collision{StillCollisionPolicy::Overwrite};
    std::uint32_t maxWidth{1280U};        ///< Maximum output width (0 = keep source width).
    std::uint32_t maxHeight{720U};        ///< Maximum output height (0 = keep source height).
    std::uint8_t jpegQuality{90U};        ///< JPEG quality [1..100].
    std::uint32_t timeoutMs{15000U};
    std::string ffmpegBinary{};           ///< Optional explicit ffmpeg(.exe) path.
    std::string gstLaunchBinary{};        ///< Optional explicit gst-launch-1.0(.exe) path.
};

/// @struct StillGrabResult
/// @brief Summary of a successfully persisted still image.
struct StillGrabResult final {
    std::string savedPath{};
    StillImageFormat format{StillImageFormat::Jpeg};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
    std::size_t bytesWritten{0U};
    std::string backendUsed{};
};

/// @class StillFrameGrabber
/// @brief Pure C++17 still/thumb frame-grabber across FFmpeg and GStreamer backends.
class StillFrameGrabber final {
public:
    static constexpr std::size_t kMaxImageBytes{16U * 1024U * 1024U};
    static constexpr std::size_t kMaxBatchCount{20U};

    /// @brief Extract a single still frame at timestampMs and save atomically to outputPath.
    /// @param[in,out] fs Filesystem seam for source existence check and atomic write.
    /// @param[in] videoPath Source video file path.
    /// @param[in] timestampMs Target timestamp in milliseconds.
    /// @param[in] outputPath Destination image file path.
    /// @param[in] opts Backend, format, scaling, collision, and timeout options.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outResult Populated on StillGrabError::Ok.
    /// @return StillGrabError::Ok on success, or deterministic error code.
    [[nodiscard]] static StillGrabError grabStill(tfm::file::IFileSystem& fs,
                                                  std::string_view videoPath,
                                                  std::uint64_t timestampMs,
                                                  std::string_view outputPath,
                                                  const StillGrabOpts& opts,
                                                  const tfm::file::CancelToken& cancel,
                                                  StillGrabResult& outResult);

    /// @brief Extract `count` evenly spaced interior stills into outputDir.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] videoPath Source video file path.
    /// @param[in] durationMs Total video duration in milliseconds.
    /// @param[in] count Number of stills to grab (clamped to [1, kMaxBatchCount]).
    /// @param[in] outputDir Destination directory path.
    /// @param[in] stem Output filename stem (no path separators or traversal).
    /// @param[in] opts Extraction options.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outResults Populated with each successfully saved still.
    /// @return StillGrabError::Ok if all stills succeeded (or SkippedExisting), or first fatal error.
    [[nodiscard]] static StillGrabError grabBatch(tfm::file::IFileSystem& fs,
                                                  std::string_view videoPath,
                                                  std::uint64_t durationMs,
                                                  std::size_t count,
                                                  std::string_view outputDir,
                                                  std::string_view stem,
                                                  const StillGrabOpts& opts,
                                                  const tfm::file::CancelToken& cancel,
                                                  std::vector<StillGrabResult>& outResults);

    /// @brief Plan `count` interior timestamps evenly spaced across [15%, 85%] of durationMs.
    /// @param[in] durationMs Total video duration in milliseconds.
    /// @param[in] count Requested still count (clamped to [1, kMaxBatchCount]).
    /// @return Ascending list of timestamps in milliseconds.
    [[nodiscard]] static std::vector<std::uint64_t> planStillTimestamps(std::uint64_t durationMs,
                                                                        std::size_t count);

    /// @brief Compute aspect-preserving, even-rounded target dimensions without upscaling (zero-heap).
    /// @param[in] srcW Source frame width.
    /// @param[in] srcH Source frame height.
    /// @param[in] maxW Maximum allowed width (0 = unlimited).
    /// @param[in] maxH Maximum allowed height (0 = unlimited).
    /// @param[out] outW Computed output width (even, >= 2).
    /// @param[out] outH Computed output height (even, >= 2).
    /// @return True if srcW > 0 and srcH > 0; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool computeScaledDims(std::uint32_t srcW,
                                                std::uint32_t srcH,
                                                std::uint32_t maxW,
                                                std::uint32_t maxH,
                                                std::uint32_t& outW,
                                                std::uint32_t& outH) noexcept;

    /// @brief Validate JPEG or PNG magic signature bytes (zero-heap).
    /// @param[in] data Pointer to image bytes.
    /// @param[in] len Number of bytes in data.
    /// @param[out] outFormat Detected image format on success.
    /// @return True if bytes begin with valid JPEG or PNG magic; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool sniffImageFormat(const std::uint8_t* data,
                                               std::size_t len,
                                               StillImageFormat& outFormat) noexcept;

    /// @brief Extract the first complete JPEG (FF D8..FF D9) or PNG (89 50..IEND) from a stream.
    /// @param[in] rawBytes Raw stream buffer (e.g. from gst-launch-1.0 fdsink).
    /// @param[in] len Buffer length in bytes.
    /// @param[in] fmt Expected image format.
    /// @param[out] outImage Cleared and populated with the single complete image bytes.
    /// @return True if a complete, bounded image was extracted; false otherwise.
    [[nodiscard]] static bool extractFirstImage(const std::uint8_t* rawBytes,
                                                std::size_t len,
                                                StillImageFormat fmt,
                                                std::vector<std::uint8_t>& outImage);

    /// @brief Compute mean luminance and standard deviation of an 8-bit luma frame (zero-heap).
    /// @param[in] gray Row-major 8-bit grayscale buffer (w * h bytes).
    /// @param[in] w Frame width.
    /// @param[in] h Frame height.
    /// @param[out] outMean Mean luma in [0.0, 255.0].
    /// @param[out] outStdDev Luma standard deviation in [0.0, 128.0].
    /// @return True on valid non-empty buffer; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool scoreFrameLuma(const std::uint8_t* gray,
                                             std::uint32_t w,
                                             std::uint32_t h,
                                             double& outMean,
                                             double& outStdDev) noexcept;

    /// @brief Check that an output path is non-empty, NUL-free, and free of `..` traversal (zero-heap).
    /// @param[in] path Candidate file or directory path.
    /// @return True if safe; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool isSafeOutputPath(std::string_view path) noexcept;

    /// @brief Convert StillGrabBackend to its canonical ASCII slug (zero-heap).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view stillBackendName(StillGrabBackend backend) noexcept;

    /// @brief Parse StillGrabBackend from an ASCII slug case-insensitively (zero-heap).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseStillBackend(std::string_view text,
                                                StillGrabBackend& outBackend) noexcept;
};

} // namespace tfm::media
