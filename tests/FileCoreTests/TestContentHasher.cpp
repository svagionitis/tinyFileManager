/// @file TestContentHasher.cpp
/// @brief NIST FIPS 180-4 SHA-256 vector, zero-heap, and cancellation tests for ContentHasher.

#include <cstddef>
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

TEST(ContentHasherTests, HashFileStreamsMultiChunkAndHandlesEmptyFile) {
    tfm::test::MockFileSystem fs{};
    const tfm::file::CancelSource cancel{};

    // Empty file (0 bytes)
    ASSERT_EQ(fs.writeAtomic("/empty.bin", {}), tfm::file::FileError::Ok);
    tfm::file::ContentHash emptyHash{};
    ASSERT_EQ(tfm::file::ContentHasher::hashFile(fs, "/empty.bin", cancel.token(), emptyHash),
              tfm::file::FileError::Ok);
    EXPECT_EQ(emptyHash.toHexString(),
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    // Exact 64 KiB boundary (65536 bytes)
    std::vector<std::uint8_t> exactChunk(65536U, 0x5AU);
    ASSERT_EQ(fs.writeAtomic("/exact64k.bin", exactChunk), tfm::file::FileError::Ok);
    tfm::file::ContentHasher refExact{};
    refExact.update(exactChunk.data(), exactChunk.size());
    tfm::file::ContentHash exactHash{};
    ASSERT_EQ(tfm::file::ContentHasher::hashFile(fs, "/exact64k.bin", cancel.token(), exactHash),
              tfm::file::FileError::Ok);
    EXPECT_EQ(exactHash, refExact.finalize());

    // Multi-chunk (150000 bytes = 3 streaming readRange calls)
    std::vector<std::uint8_t> multiChunk(150000U, 0U);
    for (std::size_t i{0U}; i < multiChunk.size(); ++i) {
        multiChunk[i] = static_cast<std::uint8_t>((i * 31U) & 0xFFU);
    }
    ASSERT_EQ(fs.writeAtomic("/multi.bin", multiChunk), tfm::file::FileError::Ok);
    tfm::file::ContentHasher refMulti{};
    refMulti.update(multiChunk.data(), multiChunk.size());
    tfm::file::ContentHash multiHash{};
    ASSERT_EQ(tfm::file::ContentHasher::hashFile(fs, "/multi.bin", cancel.token(), multiHash),
              tfm::file::FileError::Ok);
    EXPECT_EQ(multiHash, refMulti.finalize());
}

TEST(ContentHasherTests, HashFilePropagatesMidStreamIoFaultAndHardlinkStat) {
    tfm::test::MockFileSystem fs{};
    const tfm::file::CancelSource cancel{};

    std::vector<std::uint8_t> large(140000U, 0xABU);
    ASSERT_EQ(fs.writeAtomic("/large.bin", large), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createHardlink("/large.bin", "/large_link.bin"), tfm::file::FileError::Ok);

    tfm::file::FileStat stA{};
    tfm::file::FileStat stB{};
    ASSERT_EQ(fs.stat("/large.bin", stA), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.stat("/large_link.bin", stB), tfm::file::FileError::Ok);
    EXPECT_TRUE(stA.sameFileIdentity(stB));

    // Inject mid-stream I/O fault on the second 64 KiB chunk (offset >= 65536)
    fs.setReadRangeFault("/large.bin", 65536U, tfm::file::FileError::IoError);
    tfm::file::ContentHash outHash{};
    EXPECT_EQ(tfm::file::ContentHasher::hashFile(fs, "/large.bin", cancel.token(), outHash),
              tfm::file::FileError::IoError);

    // Clear fault and verify hashing recovers
    fs.setReadRangeFault("/large.bin", 0U, tfm::file::FileError::Ok);
    EXPECT_EQ(tfm::file::ContentHasher::hashFile(fs, "/large.bin", cancel.token(), outHash),
              tfm::file::FileError::Ok);
}

} // namespace
