/// @file ThemeImagePolicy.h
/// @brief Zero-heap DPI scaling and image safety validators for ScraperUiCore (zero Qt/ImGui/GL).
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>

namespace tfm::scraperui {

/// @brief Maximum live preview textures retained in the OpenGL LRU cache.
inline constexpr std::size_t kMaxPreviewTextures{32U};

/// @brief Maximum raw image payload size accepted for preview decoding (4 MiB).
inline constexpr std::size_t kMaxImageBytes{4U * 1024U * 1024U};

/// @brief Maximum width or height accepted for OpenGL preview texture upload.
inline constexpr std::uint32_t kMaxImageDim{4096U};

/// @brief Maximum width or height retained after artwork preview downscaling.
inline constexpr std::uint32_t kMaxPreviewDim{512U};

/// @enum ImageMagic
/// @brief Supported image container format detected strictly from leading magic bytes.
enum class ImageMagic : std::uint8_t {
    Unknown = 0U,
    Png,
    Jpeg,
    WebP
};

/// @brief Convert display diagonal DPI into a safe UI scale factor clamped to [1.0, 3.0].
/// @note Exception Safety: noexcept; zero heap allocations.
[[nodiscard]] float computeDpiScale(float ddpi) noexcept;

/// @brief Detect image container format from leading magic bytes (zero-heap, noexcept).
[[nodiscard]] ImageMagic sniffImageMagic(std::string_view bytes) noexcept;

/// @brief Validate raw image payload size, magic bytes, and pixel dimensions (zero-heap, noexcept).
[[nodiscard]] bool validateImagePayload(std::string_view bytes,
                                        std::uint32_t width,
                                        std::uint32_t height) noexcept;

/// @brief Overflow-safe check that rgbaByteCount equals width * height * 4 within kMaxImageDim.
[[nodiscard]] bool validateRgbaBuffer(std::uint32_t width,
                                      std::uint32_t height,
                                      std::size_t rgbaByteCount) noexcept;

/// @brief Compute aspect-preserving downscaled bounds within maxDim (zero-heap, noexcept).
/// @details Never upscales inputs already within maxDim. Clamps the minor axis to at least 1.
/// @param srcW Source width in pixels (must be in [1, kMaxImageDim]).
/// @param srcH Source height in pixels (must be in [1, kMaxImageDim]).
/// @param maxDim Target maximum edge length in pixels (must be >= 1).
/// @param dstW Receives computed width, or 0 on invalid input.
/// @param dstH Receives computed height, or 0 on invalid input.
/// @return True when inputs are valid and output bounds were computed.
[[nodiscard]] bool fitPreviewBounds(std::uint32_t srcW,
                                    std::uint32_t srcH,
                                    std::uint32_t maxDim,
                                    std::uint32_t& dstW,
                                    std::uint32_t& dstH) noexcept;

} // namespace tfm::scraperui
