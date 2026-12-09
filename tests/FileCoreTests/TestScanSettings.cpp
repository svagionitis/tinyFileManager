/// @file TestScanSettings.cpp
/// @brief Unit and MC/DC tests for ScanSettings concurrency resolution and persistence.

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "MockFileSystem.h"
#include "ScanSettings.h"

namespace {

TEST(ScanSettingsTests, ClampsBoundsForParallelOpsToleranceAndDepth) {
    EXPECT_EQ(tfm::file::ScanSettings::clampParallelOps(0U), 1U);
    EXPECT_EQ(tfm::file::ScanSettings::clampParallelOps(1U), 1U);
    EXPECT_EQ(tfm::file::ScanSettings::clampParallelOps(16U), 16U);
    EXPECT_EQ(tfm::file::ScanSettings::clampParallelOps(64U), 64U);
    EXPECT_EQ(tfm::file::ScanSettings::clampParallelOps(999U), 64U);

    EXPECT_EQ(tfm::file::ScanSettings::clampMtimeTolerance(-5), 0);
    EXPECT_EQ(tfm::file::ScanSettings::clampMtimeTolerance(2000), 2000);
    EXPECT_EQ(tfm::file::ScanSettings::clampMtimeTolerance(999999), 60000);

    EXPECT_EQ(tfm::file::ScanSettings::clampMaxDepth(0U), 0U);
    EXPECT_EQ(tfm::file::ScanSettings::clampMaxDepth(32U), 32U);
    EXPECT_EQ(tfm::file::ScanSettings::clampMaxDepth(1000U), 256U);
}

TEST(ScanSettingsTests, ResolvesConcurrencyByOverrideThenModeThenStorageKind) {
    tfm::file::ScanSettings s{};
    const tfm::file::DeviceRootInfo ssd{"vol:C", tfm::file::StorageKind::LocalSsd};
    const tfm::file::DeviceRootInfo hdd{"vol:D", tfm::file::StorageKind::LocalHdd};
    const tfm::file::DeviceRootInfo net{"smb:nas/media", tfm::file::StorageKind::NetworkShare};
    const tfm::file::DeviceRootInfo unk{"default", tfm::file::StorageKind::Unknown};

    // AutoByDevice defaults: SSD=4, HDD=1, Network=8, Unknown=2.
    EXPECT_EQ(s.resolveOpsForDevice(ssd), 4U);
    EXPECT_EQ(s.resolveOpsForDevice(hdd), 1U);
    EXPECT_EQ(s.resolveOpsForDevice(net), 8U);
    EXPECT_EQ(s.resolveOpsForDevice(unk), 2U);

    // Fixed mode overrides all storage kinds uniformly.
    s.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
    s.fixedParallelOps = 6U;
    EXPECT_EQ(s.resolveOpsForDevice(ssd), 6U);
    EXPECT_EQ(s.resolveOpsForDevice(hdd), 6U);
    EXPECT_EQ(s.resolveOpsForDevice(net), 6U);

    // Per-device override takes highest precedence over both Fixed and AutoByDevice.
    ASSERT_TRUE(s.setDeviceOverride("vol:D", 2U));
    EXPECT_EQ(s.resolveOpsForDevice(hdd), 2U);
    EXPECT_EQ(s.resolveOpsForDevice(ssd), 6U);

    // Invalid device IDs rejected.
    EXPECT_FALSE(s.setDeviceOverride("", 4U));
    EXPECT_FALSE(s.setDeviceOverride("bad=id", 4U));
    EXPECT_FALSE(s.setDeviceOverride("bad\nid", 4U));

    // Clearing override restores Fixed mode value.
    EXPECT_TRUE(s.clearDeviceOverride("vol:D"));
    EXPECT_FALSE(s.clearDeviceOverride("vol:D"));
    EXPECT_EQ(s.resolveOpsForDevice(hdd), 6U);
}

TEST(ScanSettingsTests, SavesAndLoadsAtomicallyAndClampsMalformedConfig) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cfg"), tfm::file::FileError::Ok);

    tfm::file::ScanSettings original{};
    original.concurrencyMode = tfm::file::ConcurrencyMode::Fixed;
    original.fixedParallelOps = 12U;
    original.ssdParallelOps = 6U;
    original.hddParallelOps = 2U;
    original.networkParallelOps = 16U;
    original.unknownParallelOps = 3U;
    original.compareVariant = tfm::file::CompareVariant::FileContent;
    original.exactCompareStrategy = tfm::file::ExactCompareStrategy::HashThenByteVerify;
    original.mtimeToleranceMs = 500;
    original.symlinkPolicy = tfm::file::SymlinkPolicy::FollowDirect;
    original.maxDepth = 16U;
    original.includeHidden = true;
    original.ignoreGlobs = {"*.tmp", "*.part"};
    ASSERT_TRUE(original.setDeviceOverride("smb:nas/movies", 10U));

    ASSERT_EQ(tfm::file::ScanSettings::save(fs, "/cfg/scan_settings.cfg", original),
              tfm::file::FileError::Ok);

    tfm::file::ScanSettings loaded{};
    ASSERT_EQ(tfm::file::ScanSettings::load(fs, "/cfg/scan_settings.cfg", loaded),
              tfm::file::FileError::Ok);

    EXPECT_EQ(loaded.concurrencyMode, tfm::file::ConcurrencyMode::Fixed);
    EXPECT_EQ(loaded.fixedParallelOps, 12U);
    EXPECT_EQ(loaded.ssdParallelOps, 6U);
    EXPECT_EQ(loaded.hddParallelOps, 2U);
    EXPECT_EQ(loaded.networkParallelOps, 16U);
    EXPECT_EQ(loaded.unknownParallelOps, 3U);
    EXPECT_EQ(loaded.compareVariant, tfm::file::CompareVariant::FileContent);
    EXPECT_EQ(loaded.exactCompareStrategy, tfm::file::ExactCompareStrategy::HashThenByteVerify);
    EXPECT_EQ(loaded.mtimeToleranceMs, 500);
    EXPECT_EQ(loaded.symlinkPolicy, tfm::file::SymlinkPolicy::FollowDirect);
    EXPECT_EQ(loaded.maxDepth, 16U);
    EXPECT_TRUE(loaded.includeHidden);
    EXPECT_EQ(loaded.ignoreGlobs, original.ignoreGlobs);
    EXPECT_EQ(loaded.resolveOpsForDevice({"smb:nas/movies", tfm::file::StorageKind::NetworkShare}), 10U);

    // Malformed / out-of-range values must clamp safely and never crash.
    const std::string raw{"ssd_ops=9999\nhdd_ops=0\nmtime_tolerance_ms=-100\n"
                          "max_depth=9999\ncompare_variant=bogus\n"
                          "exact_compare_strategy=bogus\njunk_line_no_eq\n"};
    std::vector<std::uint8_t> rawBytes{};
    for (char ch : raw) {
        rawBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/cfg/bad.cfg", rawBytes), tfm::file::FileError::Ok);

    tfm::file::ScanSettings clamped{};
    ASSERT_EQ(tfm::file::ScanSettings::load(fs, "/cfg/bad.cfg", clamped),
              tfm::file::FileError::Ok);
    EXPECT_EQ(clamped.ssdParallelOps, 64U);
    EXPECT_EQ(clamped.hddParallelOps, 1U);
    EXPECT_EQ(clamped.mtimeToleranceMs, 0);
    EXPECT_EQ(clamped.maxDepth, 256U);
    EXPECT_EQ(clamped.compareVariant, tfm::file::CompareVariant::FileTimeAndSize);
    EXPECT_EQ(clamped.exactCompareStrategy, tfm::file::ExactCompareStrategy::DirectByteByByte);
}

} // namespace
