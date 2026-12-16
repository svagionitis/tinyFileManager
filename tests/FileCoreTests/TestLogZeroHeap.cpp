/// @file TestLogZeroHeap.cpp
/// @brief CERT ERR55-CPP zero-heap verification for noexcept logging hot paths.
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "LogEngine.h"
#include "LogRedactor.h"
#include "LogRingBuffer.h"
#include "LogTypes.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::DeviceRootInfo;
using tfm::file::StorageKind;
using tfm::log::FlushUrgency;
using tfm::log::LogCategory;
using tfm::log::LogEngine;
using tfm::log::LogEngineConfig;
using tfm::log::LogFilter;
using tfm::log::LogLevel;
using tfm::log::LogRecord;
using tfm::log::LogRedactor;
using tfm::log::LogRingBuffer;
using tfm::log::OverflowPolicy;
using tfm::log::StorageLogPolicy;
using tfm::test::ZeroHeapGuard;

TEST(LogZeroHeapTests, ProducerHotPathAndHelpersPerformZeroHeapAllocations) {
    LogRingBuffer ring{256U};
    LogEngineConfig cfg{};
    cfg.ringCapacity = 512U;
    cfg.minLevel = LogLevel::Trace;
    LogEngine engine{cfg};

    const DeviceRootInfo hdd{"dev:sda", StorageKind::LocalHdd};
    const StorageLogPolicy policy{StorageLogPolicy::forStorage(StorageKind::LocalHdd)};
    const LogFilter filter{};

    // Warm up thread-local thread ID cache before entering ZeroHeapGuard.
    (void)engine.logDevice(LogLevel::Info, LogCategory::Scanner, hdd, "warmup");

    {
        const ZeroHeapGuard guard{};

        LogRecord rec{};
        rec.timestampMs = 1700000000000;
        rec.level = LogLevel::Info;
        rec.category = LogCategory::Scanner;
        rec.storageKind = StorageKind::LocalHdd;
        rec.setDeviceTag("dev:sda");
        rec.setMessage("GET /api?api_key=secret123 scanning sector");

        (void)LogRedactor::redactInPlace(rec);
        (void)filter.matches(rec);
        (void)policy.shouldFlush(4096U, 100U, true, FlushUrgency::Normal);

        char tsBuf[32]{};
        (void)tfm::log::formatUtcIso8601(rec.timestampMs, tsBuf, sizeof(tsBuf));

        (void)ring.tryPush(rec, OverflowPolicy::PreserveCritical);
        LogRecord out{};
        (void)ring.tryPop(out);

        for (std::size_t i{0U}; i < 64U; ++i) {
            (void)engine.logDevice(LogLevel::Info, LogCategory::Scanner, hdd, "hot path message");
        }

        if (ZeroHeapGuard::isSupported()) {
            EXPECT_EQ(guard.allocCount(), 0U);
        }
    }

    engine.shutdown();
}

} // namespace
