/// @file TestLogConcurrency.cpp
/// @brief Multithreaded stress and TSan verification for LogEngine, sinks, and exporter.
#include <cstddef>
#include <cstdint>

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "LogEngine.h"
#include "LogExporter.h"
#include "LogTypes.h"
#include "MemoryRingSink.h"
#include "MockFileSystem.h"
#include "RotatingFileSink.h"

namespace {

using tfm::file::DeviceRootInfo;
using tfm::file::FileError;
using tfm::file::StorageKind;
using tfm::log::LogCategory;
using tfm::log::LogEngine;
using tfm::log::LogEngineConfig;
using tfm::log::LogExporter;
using tfm::log::LogExportFormat;
using tfm::log::LogLevel;
using tfm::log::LogRecord;
using tfm::log::LogStats;
using tfm::log::MemoryRingSink;
using tfm::log::OverflowPolicy;
using tfm::log::RotatingFileConfig;
using tfm::log::RotatingFileSink;
using tfm::log::ScanActivityGuard;
using tfm::test::MockFileSystem;

TEST(LogConcurrencyTests, SixteenProducersMixedStorageConcurrentExportAndShutdown) {
    MockFileSystem fs{};
    fs.setDeviceRoot("/logs", DeviceRootInfo{"dev:hdd0", StorageKind::LocalHdd});
    fs.setFreeSpaceBytes("/logs", 512U * 1024U * 1024U);
    ASSERT_EQ(fs.createDirs("/exports"), FileError::Ok);

    LogEngineConfig cfg{};
    cfg.ringCapacity = 4096U;
    cfg.minLevel = LogLevel::Trace;
    cfg.overflowPolicy = OverflowPolicy::PreserveCritical;
    cfg.pollIntervalMs = 10U;
    LogEngine engine{cfg};

    auto memSink{std::make_shared<MemoryRingSink>(2048U, LogLevel::Trace)};
    RotatingFileConfig fileCfg{};
    fileCfg.directory = "/logs";
    fileCfg.baseName = "concurrent.log";
    fileCfg.maxFileBytes = 8U * 1024U;
    fileCfg.maxRotatedFiles = 4U;
    fileCfg.minFreeSpaceBytes = 1024U;
    fileCfg.minLevel = LogLevel::Warn;
    auto fileSink{std::make_shared<RotatingFileSink>(fs, fileCfg)};

    engine.addSink(memSink);
    engine.addSink(fileSink);

    constexpr std::size_t kThreads{16U};
    constexpr std::size_t kLogsPerThread{250U};
    std::atomic<bool> doneProducing{false};

    // Background reader/exporter thread verifying thread-safe snapshots & export.
    std::thread readerThread{[&]() {
        std::size_t iter{0U};
        while (!doneProducing.load(std::memory_order_acquire)) {
            const std::vector<LogRecord> snap{memSink->snapshot()};
            if ((iter % 4U) == 0U && !snap.empty()) {
                (void)LogExporter::exportToFile(
                    fs, "/exports/live.jsonl", snap, LogExportFormat::JsonLines);
            }
            ++iter;
            std::this_thread::yield();
        }
    }};

    std::vector<std::thread> producers{};
    producers.reserve(kThreads);
    for (std::size_t t{0U}; t < kThreads; ++t) {
        producers.emplace_back([&, t]() {
            const StorageKind kind{
                ((t % 3U) == 0U) ? StorageKind::LocalHdd
                                 : (((t % 3U) == 1U) ? StorageKind::LocalSsd
                                                     : StorageKind::NetworkShare)};
            const std::string devId{
                ((t % 3U) == 0U) ? "dev:hdd0"
                                 : (((t % 3U) == 1U) ? "dev:ssd0" : "unc://nas/share")};
            const DeviceRootInfo dev{devId, kind};
            const ScanActivityGuard guard{&engine, devId};

            for (std::size_t i{0U}; i < kLogsPerThread; ++i) {
                const LogLevel lvl{((i % 10U) == 0U) ? LogLevel::Error : LogLevel::Info};
                (void)engine.logDevice(
                    lvl,
                    LogCategory::Scanner,
                    dev,
                    "t=" + std::to_string(t) + " i=" + std::to_string(i) + " token=secret");
            }
        });
    }

    for (std::thread& t : producers) {
        t.join();
    }
    doneProducing.store(true, std::memory_order_release);
    readerThread.join();

    engine.flush();
    engine.shutdown();

    const LogStats st{engine.stats()};
    EXPECT_EQ(st.accepted + st.dropped, static_cast<std::uint64_t>(kThreads * kLogsPerThread));
    EXPECT_EQ(st.flushed, st.accepted);
    EXPECT_EQ(st.ioErrors, 0U);
    EXPECT_FALSE(engine.isDeviceScanning("dev:hdd0"));
    EXPECT_TRUE(fs.exists("/logs/concurrent.log"));

    // Verify redaction held under concurrency.
    const std::vector<LogRecord> finalSnap{memSink->snapshot()};
    EXPECT_GT(finalSnap.size(), 0U);
    for (const LogRecord& rec : finalSnap) {
        EXPECT_EQ(rec.messageView().find("token=secret"), std::string_view::npos);
        EXPECT_NE(rec.messageView().find("token=[REDACTED]"), std::string_view::npos);
    }
}

} // namespace
