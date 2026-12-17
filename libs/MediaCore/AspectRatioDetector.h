/// @file AspectRatioDetector.h
/// @brief Visual aspect ratio detection (black-bar scan) via FFmpeg & GStreamer (programmatic & CLI).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"

namespace tfm::file {
class CancelToken;
class IFileSystem;
} // namespace tfm::file

namespace tfm::media {

/// @enum AspectDetectBackend
/// @brief Selectable visual aspect-ratio detection backend (programmatic or CLI).
enum class AspectDetectBackend : std::uint8_t {
    Auto = 0U,         ///< NativeFfmpeg -> NativeGStreamer -> ExternalFfmpeg -> ExternalGStreamer.
    NativeFfmpeg,      ///< Programmatic in-process libavformat/libavcodec/libswscale + luma scan.
    NativeGStreamer,   ///< Programmatic in-process GStreamer appsink GRAY8 + luma scan.
    ExternalFfmpeg,    ///< Non-programmatic CLI `ffmpeg -vf cropdetect` (ProcessPipe mergeStderr).
    ExternalGStreamer  ///< Non-programmatic CLI `gst-launch-1.0` GRAY8 fdsink + luma scan.
};

/// @enum AspectDetectMode
/// @brief Sampling density policy across video duration.
enum class AspectDetectMode : std::uint8_t {
    Fast = 0U,   ///< 3 interior points (20%, 50%, 80%).
    Balanced,    ///< 5 interior points (15%, 35%, 55%, 75%, 85%).
    Thorough     ///< 9 interior points (10%..90%) for IMAX variable-aspect detection.
};

/// @enum AspectDetectError
/// @brief Deterministic status codes returned by AspectRatioDetector.
enum class AspectDetectError : std::uint8_t {
    Ok = 0U,        ///< Active crop and display aspect ratio computed.
    Unavailable,    ///< Requested backend is not compiled in or CLI binary not found.
    IoError,        ///< File missing, unreadable, or subprocess I/O failure.
    NoValidSamples, ///< All sampled frames were black, degenerate, or unparseable.
    Timeout,        ///< Subprocess exceeded wall-clock timeout.
    Canceled        ///< Cooperative cancellation requested via CancelToken.
};

/// @struct CropRect
/// @brief Active picture bounding box inside a decoded video frame.
struct CropRect final {
    std::uint32_t x{0U};
    std::uint32_t y{0U};
    std::uint32_t width{0U};
    std::uint32_t height{0U};
};

/// @struct AspectDetectOpts
/// @brief Bounded options for visual aspect-ratio detection.
struct AspectDetectOpts final {
    AspectDetectBackend backend{AspectDetectBackend::Auto};
    AspectDetectMode mode{AspectDetectMode::Balanced};
    std::uint8_t lumaLimit{24U};            ///< Black-bar threshold in [0..255].
    std::uint8_t roundMultiple{2U};         ///< Round crop dimensions to multiple (default 2).
    std::uint32_t timeoutPerSampleMs{8000U};
    double snapTolerance{0.03};             ///< +/-3% tolerance for canonical cinema snapping.
    std::string ffmpegBinary{};             ///< Optional explicit ffmpeg(.exe) path.
    std::string gstLaunchBinary{};          ///< Optional explicit gst-launch-1.0(.exe) path.
};

/// @struct AspectRatioResult
/// @brief Aggregated visual aspect-ratio detection result.
struct AspectRatioResult final {
    CropRect activeCrop{};
    std::uint32_t sourceWidth{0U};
    std::uint32_t sourceHeight{0U};
    double rawAspectRatio{0.0};
    double snappedAspectRatio{0.0};
    std::string aspectLabel{};              ///< Canonical label (e.g. "2.39:1", "1.85:1", "1.78:1").
    std::string backendUsed{};              ///< Backend slug that produced this result.
    std::size_t samplesCollected{0U};
    std::size_t validSamples{0U};
    bool hasLetterbox{false};
    bool hasPillarbox{false};
    bool isVariableAspect{false};           ///< True when multi-ratio (IMAX) scenes detected.
};

/// @class AspectRatioDetector
/// @brief Pure C++17 visual black-bar & aspect-ratio detector across FFmpeg and GStreamer.
class AspectRatioDetector final {
public:
    static constexpr std::size_t kMaxLogBytes{512U * 1024U};
    static constexpr std::uint32_t kCliGrayW{320U};
    static constexpr std::uint32_t kCliGrayH{180U};

    /// @brief Run visual aspect-ratio detection using the selected backend or Auto cascade.
    /// @param[in] fs Filesystem seam used for existence check.
    /// @param[in] path OS path to the video file.
    /// @param[in] probeInfo Prior container metadata (durationMs, width, height, aspectRatio).
    /// @param[in] opts Backend, sampling density, threshold, and snapping options.
    /// @param[in] cancel Cooperative cancellation token.
    /// @param[out] outResult Populated on AspectDetectError::Ok.
    /// @return AspectDetectError::Ok on success, or deterministic error status.
    [[nodiscard]] static AspectDetectError detect(const tfm::file::IFileSystem& fs,
                                                  std::string_view path,
                                                  const TechInfo& probeInfo,
                                                  const AspectDetectOpts& opts,
                                                  const tfm::file::CancelToken& cancel,
                                                  AspectRatioResult& outResult);

    /// @brief Plan interior sample timestamps (in ms) avoiding opening/closing credits.
    /// @param[in] durationMs Total video duration in milliseconds.
    /// @param[in] mode Fast (3), Balanced (5), or Thorough (9) sample density.
    /// @return Ascending list of sample timestamps in milliseconds.
    [[nodiscard]] static std::vector<std::uint64_t> planTimestamps(std::uint64_t durationMs,
                                                                   AspectDetectMode mode);

    /// @brief Parse FFmpeg `cropdetect` stderr output for `crop=W:H:X:Y` samples (zero std::regex).
    /// @param[in] logText Raw stderr output from `ffmpeg -vf cropdetect`.
    /// @param[in,out] outSamples Appends parsed CropRect entries.
    /// @return Number of valid crop samples appended.
    [[nodiscard]] static std::size_t parseCropDetectLog(std::string_view logText,
                                                        std::vector<CropRect>& outSamples);

    /// @brief Detect active non-black bounding box inside an 8-bit grayscale luma frame (zero-heap).
    /// @param[in] gray Pointer to row-major 8-bit luma pixels (w * h bytes).
    /// @param[in] w Frame width in pixels.
    /// @param[in] h Frame height in pixels.
    /// @param[in] limit Luma black threshold [0..255] (pixels > limit are active).
    /// @param[in] round Rounding multiple for output width/height (e.g. 2).
    /// @param[out] outCrop Detected active bounding box.
    /// @return True if active non-black content was found; false if all-black or invalid input.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool scanLumaFrame(const std::uint8_t* gray,
                                            std::uint32_t w,
                                            std::uint32_t h,
                                            std::uint8_t limit,
                                            std::uint8_t round,
                                            CropRect& outCrop) noexcept;

    /// @brief Scan a packed buffer of raw GRAY8 frames and scale crops to source dimensions.
    /// @param[in] rawBytes Packed GRAY8 frame buffer.
    /// @param[in] len Buffer length in bytes.
    /// @param[in] frameW Width of each frame in rawBytes.
    /// @param[in] frameH Height of each frame in rawBytes.
    /// @param[in] srcW Original video width for scaling.
    /// @param[in] srcH Original video height for scaling.
    /// @param[in] limit Black-level luma threshold.
    /// @param[in] round Crop dimension rounding multiple.
    /// @param[in,out] outSamples Appends scaled CropRect entries.
    /// @return Number of active frames appended.
    [[nodiscard]] static std::size_t scanRawGrayFrames(const std::uint8_t* rawBytes,
                                                       std::size_t len,
                                                       std::uint32_t frameW,
                                                       std::uint32_t frameH,
                                                       std::uint32_t srcW,
                                                       std::uint32_t srcH,
                                                       std::uint8_t limit,
                                                       std::uint8_t round,
                                                       std::vector<CropRect>& outSamples);

    /// @brief Snap a raw Display Aspect Ratio to the nearest canonical cinema/broadcast ratio.
    /// @param[in] rawDar Raw DAR (width * SAR / height).
    /// @param[in] tolerance Fractional tolerance (e.g. 0.03 for +/-3%).
    /// @param[out] outLabel Static canonical label (e.g. "2.39:1") or empty if unsnapped.
    /// @return Snapped ratio when within tolerance, rawDar if unsnapped, or 0.0 if invalid.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static double snapAspectRatio(double rawDar,
                                                double tolerance,
                                                std::string_view& outLabel) noexcept;

    /// @brief Aggregate crop samples into consensus DAR, letterbox/pillarbox, and IMAX flags.
    /// @param[in] samples Collected CropRect samples.
    /// @param[in] srcW Source coded frame width.
    /// @param[in] srcH Source coded frame height.
    /// @param[in] sar Sample Aspect Ratio (1.0 for square pixels).
    /// @param[in] snapTol Fractional snapping tolerance.
    /// @param[out] outResult Populated on AspectDetectError::Ok.
    /// @return AspectDetectError::Ok on success, or NoValidSamples.
    [[nodiscard]] static AspectDetectError aggregateSamples(const std::vector<CropRect>& samples,
                                                            std::uint32_t srcW,
                                                            std::uint32_t srcH,
                                                            double sar,
                                                            double snapTol,
                                                            AspectRatioResult& outResult);

    /// @brief Convert AspectDetectBackend to its canonical ASCII slug (zero-heap).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view aspectBackendName(AspectDetectBackend backend) noexcept;

    /// @brief Parse AspectDetectBackend from an ASCII slug case-insensitively (zero-heap).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseAspectBackend(std::string_view text,
                                                 AspectDetectBackend& outBackend) noexcept;
};

} // namespace tfm::media
