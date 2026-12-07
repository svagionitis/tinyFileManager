/// @file TestContentHasher.cpp
/// @brief NIST FIPS 180-4 SHA-256 vector, zero-heap, and cancellation tests for ContentHasher.

#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MockFileSystem.h"
#include "ZeroHeapGuard.h"

namespace {

std::string sha256Of(std::string_view text) {
    tfm::file::ContentHasher hasher{};
    hasher.update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return hasher.finalize().toHexString();
}

TEST(ContentHasherTests, MatchesNistFips180Vectors) {
    EXPECT_EQ(sha256Of(""),
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(sha256Of("abc"),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_EQ(sha256Of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST(ContentHasherTests, UpdateAndFinalizePerformZeroHeapAllocations) {
    if (!tfm::test::ZeroHeapGuard::isSupported()) {
        GTEST_SKIP() << "ZeroHeapGuard disabled under sanitizer build.";
    }

    const std::array<std::uint8_t, 3U> abc{0x61U, 0x62U, 0x63U};
    std::array<char, tfm::file::ContentHash::kHexLength> hexBuf{};

    const tfm::test::ZeroHeapGuard guard{};
    tfm::file::ContentHasher hasher{};
    hasher.update(abc.data(), abc.size());
    const tfm::file::ContentHash digest{hasher.finalize()};
    digest.toHex(hexBuf);

    EXPECT_EQ(guard.allocCount(), 0U);
    EXPECT_EQ(std::string_view(hexBuf.data(), hexBuf.size()),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(ContentHasherTests, HashFileRespectsCancellation) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.writeAtomic("/sample.bin", {0x61U, 0x62U, 0x63U}), tfm::file::FileError::Ok);

    tfm::file::CancelSource source{};
    tfm::file::ContentHash hash{};
    ASSERT_EQ(tfm::file::ContentHasher::hashFile(fs, "/sample.bin", source.token(), hash),
              tfm::file::FileError::Ok);
    EXPECT_EQ(hash.toHexString(),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    source.cancel();
    EXPECT_EQ(tfm::file::ContentHasher::hashFile(fs, "/sample.bin", source.token(), hash),
              tfm::file::FileError::IoError);
}

} // namespace
