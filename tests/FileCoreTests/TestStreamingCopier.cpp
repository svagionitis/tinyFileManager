/// @file TestStreamingCopier.cpp
/// @brief Zero-heap, virtual-clock throttling, cancel-and-resume, and fault-injection tests.
#include <cstddef>
#include <cstdint>

#include <vector>

#include <gtest/gtest.h>

#include "BandwidthLimiter.h"
#include "CancelToken.h"
#include "ContentHasher.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MockFileSystem.h"
#include "StreamingCopier.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::BandwidthLimiter;
using tfm::file::CancelSource;
using tfm::file::CancelToken;
using tfm::file::ContentHash;
using tfm::file::ContentHasher;
using tfm::file::CopyError;
using tfm::file::FileError;
using tfm::file::StreamCopyOptions;
using tfm::file::StreamCopyResult;
using tfm::file::StreamingCopier;
using tfm::test::MockFileSystem;

std::int64_t gVirtualClockMs{1000};
std::uint64_t gTotalSleptMs{0U};

std::int64_t virtualClock() noexcept {
    return gVirtualClockMs;
}

void virtualSleep(std::uint64_t ms) noexcept {
    gTotalSleptMs += ms;
    gVirtualClockMs += static_cast<std::int64_t>(ms);
}

TEST(TestStreamingCopier, BandwidthLimiterIsZeroHeapAndPacesDeterministically) {
    BandwidthLimiter unlimited{0U};
    BandwidthLimiter limited{10000U}; // 10 KB/s

    tfm::test::ZeroHeapGuard guard{};

    EXPECT_EQ(unlimited.computeDelayMs(65536U, 1000), 0U);
    // Initial 1-second burst (10000 bytes) costs 0 ms.
    EXPECT_EQ(limited.computeDelayMs(10000U, 1000), 0U);
    // Next 5000 bytes at same timestamp requires 500 ms delay.
    EXPECT_EQ(limited.computeDelayMs(5000U, 1000), 500U);
    // Backward clock jump must not underflow.
    EXPECT_GE(limited.computeDelayMs(2000U, 900), 200U);

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(TestStreamingCopier, CopiesInChunksCancelsResumesAndCleansUpOnHashMismatch) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/src"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/dst"), FileError::Ok);

    // 16 KiB deterministic payload copied in 4 KiB chunks.
    std::vector<std::uint8_t> payload(16U * 1024U, 0U);
    for (std::size_t i{0U}; i < payload.size(); ++i) {
        payload[i] = static_cast<std::uint8_t>((i * 31U) & 0xFFU);
    }
    ASSERT_EQ(fs.writeAtomic("/src/big.bin", payload), FileError::Ok);

    ContentHash expected{};
    ASSERT_EQ(ContentHasher::hashFile(fs, "/src/big.bin", CancelToken{}, expected), FileError::Ok);

    // 1. Cancel after 2 chunks (8 KiB): .tfm-part + .meta must be preserved.
    gVirtualClockMs = 1000;
    gTotalSleptMs = 0U;
    CancelSource cs1{};
    StreamCopyOptions opts{};
    opts.chunkBytes = 4U * 1024U;
    opts.maxBytesPerSec = 4U * 1024U; // 4 KiB/s -> 2nd chunk triggers virtual sleep
    opts.enableResume = true;
    opts.verifyHash = true;
    opts.clockFn = &virtualClock;
    opts.sleepFn = &virtualSleep;

    std::size_t progressCalls{0U};
    const StreamCopyResult r1{StreamingCopier::copyFile(
        fs, "/src/big.bin", fs, "/dst/big.bin", expected, opts, cs1.token(),
        [&](std::uint64_t done, std::uint64_t) {
            ++progressCalls;
            if (done >= 8U * 1024U) {
                cs1.cancel();
            }
        })};
    EXPECT_EQ(r1.error, CopyError::Canceled);
    EXPECT_EQ(r1.transferredBytes, 8U * 1024U);
    EXPECT_EQ(progressCalls, 2U);
    EXPECT_TRUE(fs.exists(StreamingCopier::partPathFor("/dst/big.bin")));
    EXPECT_FALSE(fs.exists("/dst/big.bin"));

    // 2. Resume from 8 KiB: only remaining 8 KiB transferred, then committed atomically.
    const StreamCopyResult r2{StreamingCopier::copyFile(
        fs, "/src/big.bin", fs, "/dst/big.bin", expected, opts, CancelToken{})};
    EXPECT_EQ(r2.error, CopyError::Ok);
    EXPECT_EQ(r2.resumedFromOffset, 8U * 1024U);
    EXPECT_EQ(r2.transferredBytes, 8U * 1024U);
    EXPECT_GT(gTotalSleptMs, 0U);
    EXPECT_TRUE(fs.exists("/dst/big.bin"));
    EXPECT_FALSE(fs.exists(StreamingCopier::partPathFor("/dst/big.bin")));
    EXPECT_FALSE(fs.exists(StreamingCopier::metaPathFor("/dst/big.bin")));

    std::vector<std::uint8_t> copied{};
    ASSERT_EQ(fs.readBytes("/dst/big.bin", copied), FileError::Ok);
    EXPECT_EQ(copied, payload);

    // 3. Wrong expected hash must reject, remove .tfm-part, and leave destination untouched.
    ContentHash wrongHash{};
    ASSERT_EQ(ContentHasher::hashFile(fs, "/src/big.bin", CancelToken{}, wrongHash), FileError::Ok);
    std::vector<std::uint8_t> other(16U * 1024U, 0xAAU);
    ASSERT_EQ(fs.writeAtomic("/src/other.bin", other), FileError::Ok);
    const StreamCopyResult rBad{StreamingCopier::copyFile(
        fs, "/src/other.bin", fs, "/dst/bad.bin", wrongHash, opts, CancelToken{})};
    EXPECT_EQ(rBad.error, CopyError::HashMismatch);
    EXPECT_FALSE(fs.exists("/dst/bad.bin"));
    EXPECT_FALSE(fs.exists(StreamingCopier::partPathFor("/dst/bad.bin")));
}

} // namespace
