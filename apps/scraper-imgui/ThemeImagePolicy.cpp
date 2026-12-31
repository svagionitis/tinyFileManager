/// @file ThemeImagePolicy.cpp
/// @brief Implementation of zero-heap DPI scaling and image validation helpers.
#include "ThemeImagePolicy.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string_view>

namespace tfm::scraperui {

float computeDpiScale(float ddpi) noexcept {
    if (!std::isfinite(ddpi) || (ddpi <= 0.0F)) {
        return 1.0F;
    }
    const float scale{ddpi / 96.0F};
    if (scale < 1.0F) {
        return 1.0F;
    }
    if (scale > 3.0F) {
        return 3.0F;
    }
    return scale;
}

ImageMagic sniffImageMagic(std::string_view bytes) noexcept {
    if (bytes.size() >= 8U) {
        const unsigned char b0{static_cast<unsigned char>(bytes[0U])};
        const unsigned char b1{static_cast<unsigned char>(bytes[1U])};
        const unsigned char b2{static_cast<unsigned char>(bytes[2U])};
        const unsigned char b3{static_cast<unsigned char>(bytes[3U])};
        const unsigned char b4{static_cast<unsigned char>(bytes[4U])};
        const unsigned char b5{static_cast<unsigned char>(bytes[5U])};
        const unsigned char b6{static_cast<unsigned char>(bytes[6U])};
        const unsigned char b7{static_cast<unsigned char>(bytes[7U])};
        if ((b0 == 0x89U) && (b1 == 0x50U) && (b2 == 0x4EU) && (b3 == 0x47U) &&
            (b4 == 0x0DU) && (b5 == 0x0AU) && (b6 == 0x1AU) && (b7 == 0x0AU)) {
            return ImageMagic::Png;
        }
    }
    if (bytes.size() >= 3U) {
        const unsigned char b0{static_cast<unsigned char>(bytes[0U])};
        const unsigned char b1{static_cast<unsigned char>(bytes[1U])};
        const unsigned char b2{static_cast<unsigned char>(bytes[2U])};
        if ((b0 == 0xFFU) && (b1 == 0xD8U) && (b2 == 0xFFU)) {
            return ImageMagic::Jpeg;
        }
    }
    if (bytes.size() >= 12U) {
        if ((bytes.substr(0U, 4U) == "RIFF") && (bytes.substr(8U, 4U) == "WEBP")) {
            return ImageMagic::WebP;
        }
    }
    return ImageMagic::Unknown;
}

bool validateImagePayload(std::string_view bytes,
                          std::uint32_t width,
                          std::uint32_t height) noexcept {
    if (bytes.empty() || (bytes.size() > kMaxImageBytes)) {
        return false;
    }
    if (sniffImageMagic(bytes) == ImageMagic::Unknown) {
        return false;
    }
    if ((width == 0U) || (height == 0U) || (width > kMaxImageDim) || (height > kMaxImageDim)) {
        return false;
    }
    return true;
}

bool validateRgbaBuffer(std::uint32_t width,
                        std::uint32_t height,
                        std::size_t rgbaByteCount) noexcept {
    if ((width == 0U) || (height == 0U) || (width > kMaxImageDim) || (height > kMaxImageDim)) {
        return false;
    }
    const std::size_t w{static_cast<std::size_t>(width)};
    const std::size_t h{static_cast<std::size_t>(height)};
    const std::size_t maxSize{std::numeric_limits<std::size_t>::max()};
    if (w > ((maxSize / 4U) / h)) {
        return false;
    }
    return rgbaByteCount == (w * h * 4U);
}

bool fitPreviewBounds(std::uint32_t srcW,
                      std::uint32_t srcH,
                      std::uint32_t maxDim,
                      std::uint32_t& dstW,
                      std::uint32_t& dstH) noexcept {
    dstW = 0U;
    dstH = 0U;
    if ((srcW == 0U) || (srcH == 0U) || (maxDim == 0U) ||
        (srcW > kMaxImageDim) || (srcH > kMaxImageDim)) {
        return false;
    }
    if ((srcW <= maxDim) && (srcH <= maxDim)) {
        dstW = srcW;
        dstH = srcH;
        return true;
    }
    if (srcW >= srcH) {
        const std::uint64_t num{
            static_cast<std::uint64_t>(srcH) * static_cast<std::uint64_t>(maxDim)};
        const std::uint64_t rounded{
            (num + (static_cast<std::uint64_t>(srcW) / 2U)) / static_cast<std::uint64_t>(srcW)};
        dstW = maxDim;
        dstH = (rounded > 0U) ? static_cast<std::uint32_t>(rounded) : 1U;
    } else {
        const std::uint64_t num{
            static_cast<std::uint64_t>(srcW) * static_cast<std::uint64_t>(maxDim)};
        const std::uint64_t rounded{
            (num + (static_cast<std::uint64_t>(srcH) / 2U)) / static_cast<std::uint64_t>(srcH)};
        dstH = maxDim;
        dstW = (rounded > 0U) ? static_cast<std::uint32_t>(rounded) : 1U;
    }
    return true;
}

} // namespace tfm::scraperui
