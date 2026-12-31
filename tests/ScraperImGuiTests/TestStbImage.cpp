/// @file TestStbImage.cpp
/// @brief Smoke and edge-case tests for vendored stb_image.h (PNG/JPEG, no stdio).
#include <cstddef>
#include <cstdint>

#include <array>

#include <gtest/gtest.h>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include <stb_image.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace {

// Valid 1x1 opaque red RGB PNG (69 bytes).
constexpr std::array<std::uint8_t, 69U> kRedPng{{
    0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU, 0x00U, 0x00U, 0x00U, 0x0DU,
    0x49U, 0x48U, 0x44U, 0x52U, 0x00U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 0x01U,
    0x08U, 0x02U, 0x00U, 0x00U, 0x00U, 0x90U, 0x77U, 0x53U, 0xDEU, 0x00U, 0x00U, 0x00U,
    0x0CU, 0x49U, 0x44U, 0x41U, 0x54U, 0x08U, 0xD7U, 0x63U, 0xF8U, 0xCFU, 0xC0U, 0x00U,
    0x00U, 0x03U, 0x01U, 0x01U, 0x00U, 0x18U, 0xDDU, 0x8DU, 0xB0U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x49U, 0x45U, 0x4EU, 0x44U, 0xAEU, 0x42U, 0x60U, 0x82U}};

TEST(StbImageTests, DecodesValidPngAndRejectsNullOrGarbage) {
    int w{0};
    int h{0};
    int ch{0};
    stbi_uc* const px{stbi_load_from_memory(
        kRedPng.data(), static_cast<int>(kRedPng.size()), &w, &h, &ch, 4)};
    ASSERT_NE(px, nullptr);
    EXPECT_EQ(w, 1);
    EXPECT_EQ(h, 1);
    EXPECT_EQ(px[0], 0xFFU);
    EXPECT_EQ(px[1], 0x00U);
    EXPECT_EQ(px[2], 0x00U);
    EXPECT_EQ(px[3], 0xFFU);
    stbi_image_free(px);

    EXPECT_EQ(stbi_load_from_memory(nullptr, 0, &w, &h, &ch, 4), nullptr);
    const std::array<std::uint8_t, 12U> bogus{
        {0x47U, 0x49U, 0x46U, 0x38U, 0x39U, 0x61U, 0x01U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U}};
    EXPECT_EQ(stbi_load_from_memory(
                  bogus.data(), static_cast<int>(bogus.size()), &w, &h, &ch, 4),
              nullptr);
}

TEST(StbImageTests, HandlesAllTruncationsAndSingleByteFlipsSafely) {
    int w{0};
    int h{0};
    int ch{0};
    for (std::size_t cut{0U}; cut < kRedPng.size(); ++cut) {
        stbi_uc* const px{stbi_load_from_memory(
            kRedPng.data(), static_cast<int>(cut), &w, &h, &ch, 4)};
        if (px != nullptr) {
            stbi_image_free(px);
        }
    }
    for (std::size_t i{0U}; i < kRedPng.size(); ++i) {
        std::array<std::uint8_t, kRedPng.size()> mut{kRedPng};
        mut[i] ^= 0xFFU;
        stbi_uc* const px{stbi_load_from_memory(
            mut.data(), static_cast<int>(mut.size()), &w, &h, &ch, 4)};
        if (px != nullptr) {
            stbi_image_free(px);
        }
    }
}

} // namespace
