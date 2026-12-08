/// @file TestDisplayFormat.cpp
/// @brief Unit and boundary tests for FileCore::DisplayFormat size and date-time formatters.

#include <cstdint>

#include <limits>
#include <string>

#include <gtest/gtest.h>

#include "DisplayFormat.h"

namespace {

TEST(DisplayFormatTests, FormatsFileSizesAcrossBinaryAndDecimalUnits) {
    EXPECT_EQ(tfm::file::formatFileSize(0U), "0 B");
    EXPECT_EQ(tfm::file::formatFileSize(1U), "1 B");
    EXPECT_EQ(tfm::file::formatFileSize(1023U), "1023 B");
    EXPECT_EQ(tfm::file::formatFileSize(1024U), "1.00 KB");
    EXPECT_EQ(tfm::file::formatFileSize(1536U), "1.50 KB");
    EXPECT_EQ(tfm::file::formatFileSize(1024ULL * 1024ULL), "1.00 MB");
    EXPECT_EQ(tfm::file::formatFileSize(1024ULL * 1024ULL * 1024ULL), "1.00 GB");
    EXPECT_EQ(tfm::file::formatFileSize(1024ULL * 1024ULL * 1024ULL * 1024ULL), "1.00 TB");
    EXPECT_EQ(tfm::file::formatFileSize(1024ULL * 1024ULL * 1024ULL * 1024ULL * 1024ULL), "1.00 PB");
    EXPECT_EQ(tfm::file::formatFileSize(std::numeric_limits<std::uint64_t>::max()), "16384.00 PB");

    // Decimal (SI 1000-based) boundary check.
    EXPECT_EQ(tfm::file::formatFileSize(999U, tfm::file::SizeUnitBase::Decimal), "999 B");
    EXPECT_EQ(tfm::file::formatFileSize(1000U, tfm::file::SizeUnitBase::Decimal), "1.00 KB");
    EXPECT_EQ(tfm::file::formatFileSize(2500000U, tfm::file::SizeUnitBase::Decimal), "2.50 MB");
}

TEST(DisplayFormatTests, FormatsEpochMsToDateTimeAndHandlesInvalidTimestamps) {
    EXPECT_EQ(tfm::file::formatEpochMs(0, tfm::file::TimeZoneMode::Utc), "-");
    EXPECT_EQ(tfm::file::formatEpochMs(-5000, tfm::file::TimeZoneMode::Utc), "-");

    // 2023-11-14 22:13:20 UTC == 1700000000000 ms.
    EXPECT_EQ(tfm::file::formatEpochMs(1700000000000, tfm::file::TimeZoneMode::Utc),
              "2023-11-14 22:13:20");

    // Leap day: 2024-02-29 23:59:59 UTC == 1709251199000 ms.
    EXPECT_EQ(tfm::file::formatEpochMs(1709251199000, tfm::file::TimeZoneMode::Utc),
              "2024-02-29 23:59:59");

    // Local timezone must produce a valid 19-char YYYY-MM-DD HH:MM:SS string.
    const std::string localStr{tfm::file::formatEpochMs(1700000000000, tfm::file::TimeZoneMode::Local)};
    EXPECT_EQ(localStr.size(), 19U);
    EXPECT_EQ(localStr[4U], '-');
    EXPECT_EQ(localStr[7U], '-');
    EXPECT_EQ(localStr[10U], ' ');
    EXPECT_EQ(localStr[13U], ':');
    EXPECT_EQ(localStr[16U], ':');
}

} // namespace
