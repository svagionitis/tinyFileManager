/// @file TestLoggingFramework.cpp
/// @brief Unit, MC/DC, fault-injection, and multi-disk integration tests for tfm::log.
#include <cstddef>
#include <cstdint>

#include <chrono>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "ConsoleSink.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "LocalFileSystem.h"
#include "LogEngine.h"
#include "LogExporter.h"
#include "LogRedactor.h"
#include "LogRingBuffer.h"
#include "LogTypes.h"
#include "MemoryRingSink.h"
#include "MockFileSystem.h"
#include "PlatformPaths.h"
#include "RotatingFileSink.h"
#include "ScanSettings.h"

namespace {

using tfm::file::CancelToken;
using tfm::file::DeviceRootInfo;
using tfm::file::FileError;
using tfm::file::FileScanner;
using tfm::file::LocalFileSystem;
using tfm::file::PlatformPaths;
using tfm::file::ScanRootResult;
using tfm::file::ScanSettings;
using tfm::file::StorageKind;
using tfm::log::ConsoleSink;
using tfm::log::FlushUrgency;
using tfm::log::IDeviceActivityQuery;
using tfm::log::LogCategory;
using tfm::log::LogEngine;
using tfm::log::LogEngineConfig;
using tfm::log::LogExporter;
using tfm::log::LogExportFormat;
using tfm::log::LogFilter;
using tfm::log::LogLevel;
using tfm::log::LogRecord;
using tfm::log::LogRedactor;
using tfm::log::LogRingBuffer;
using tfm::log::MemoryRingSink;
using tfm::log::OverflowPolicy;
using tfm::log::RotatingFileConfig;
using tfm::log::RotatingFileSink;
using tfm::log::ScanActivityGuard;
using tfm::log::StorageLogPolicy;
using tfm::test::MockFileSystem;

class FakeActivityQuery final : public IDeviceActivityQuery {
public:
    std::string activeDevice{};

    [[nodiscard]] bool isDeviceScanning(std::string_view deviceId) const noexcept override {
        return !activeDevice.empty() && (deviceId == activeDevice);
    }
};

LogRecord makeRecord(LogLevel level,
                     LogCategory category,
                     StorageKind storage,
                     std::string_view device,
                     std::string_view message,
                     std::int64_t tsMs = 1700000000000,
                     std::uint64_t seq = 1U) {
    LogRecord rec{};
    rec.timestampMs = tsMs;
    rec.sequenceId = seq;
    rec.threadId = 42U;
    rec.level = level;
    rec.category = category;
    rec.storageKind = storage;
    rec.setDeviceTag(device);
    rec.setMessage(message);
    return rec;
}

std::string bytesToString(const std::vector<std::uint8_t>& bytes) {
    std::string out{};
    out.reserve(bytes.size());
    for (const std::uint8_t b : bytes) {
        out.push_back(static_cast<char>(b));
    }
    return out;
}

TEST(LoggingTypesTests, ParsesEnumsAndFormatsIso8601EdgeCases) {
    LogLevel lvl{LogLevel::Off};
    EXPECT_TRUE(tfm::log::parseLogLevel("TRACE", lvl));
    EXPECT_EQ(lvl, LogLevel::Trace);
    EXPECT_TRUE(tfm::log::parseLogLevel("warning", lvl));
    EXPECT_EQ(lvl, LogLevel::Warn);
    EXPECT_TRUE(tfm::log::parseLogLevel("Fatal", lvl));
    EXPECT_EQ(lvl, LogLevel::Fatal);
    EXPECT_FALSE(tfm::log::parseLogLevel("", lvl));
    EXPECT_FALSE(tfm::log::parseLogLevel("invalid", lvl));
    EXPECT_EQ(tfm::log::logLevelName(LogLevel::Error), "ERROR");

    LogCategory cat{LogCategory::General};
    EXPECT_TRUE(tfm::log::parseLogCategory("Scanner", cat));
    EXPECT_EQ(cat, LogCategory::Scanner);
    EXPECT_TRUE(tfm::log::parseLogCategory("STORAGE", cat));
    EXPECT_EQ(cat, LogCategory::Storage);
    EXPECT_FALSE(tfm::log::parseLogCategory("unknown_cat", cat));

    OverflowPolicy pol{OverflowPolicy::DropNewest};
    EXPECT_TRUE(tfm::log::parseOverflowPolicy("preserve_critical", pol));
    EXPECT_EQ(pol, OverflowPolicy::PreserveCritical);
    EXPECT_EQ(tfm::log::overflowPolicyName(pol), "preserve_critical");
    EXPECT_FALSE(tfm::log::parseOverflowPolicy("bogus", pol));

    // Negative and epoch timestamps clamp safely; leap day formats accurately.
    char buf[32]{};
    EXPECT_EQ(tfm::log::formatUtcIso8601(-5000, buf, sizeof(buf)), 24U);
    EXPECT_EQ(std::string_view{buf}, "1970-01-01T00:00:00.000Z");

    // 2024-02-29T23:59:59.999Z = 1709251199999 ms
    EXPECT_EQ(tfm::log::formatUtcIso8601(1709251199999, buf, sizeof(buf)), 24U);
    EXPECT_EQ(std::string_view{buf}, "2024-02-29T23:59:59.999Z");

    // Undersized buffer fails safely without overflow.
    char tiny[8]{};
    EXPECT_EQ(tfm::log::formatUtcIso8601(1709251199999, tiny, sizeof(tiny)), 0U);
    EXPECT_EQ(tiny[0], '\0');
}

TEST(LoggingTypesTests, RecordTruncatesOversizedFieldsAndEmbeddedNul) {
    LogRecord rec{};
    const std::string longMsg(400U, 'x');
    rec.setMessage(longMsg);
    EXPECT_EQ(rec.truncated, 1U);
    EXPECT_EQ(rec.messageView().size(), LogRecord::kMaxMessage - 1U);

    LogRecord nulRec{};
    const std::string withNul{"abc\0def", 7U};
    nulRec.setDeviceTag(withNul);
    EXPECT_EQ(nulRec.truncated, 1U);
    EXPECT_EQ(nulRec.deviceTagView(), "abc");
}

TEST(LoggingTypesTests, StorageLogPolicyMcdcShouldFlushVectors) {
    const StorageLogPolicy hdd{StorageLogPolicy::forStorage(StorageKind::LocalHdd)};
    const StorageLogPolicy ssd{StorageLogPolicy::forStorage(StorageKind::LocalSsd)};
    const StorageLogPolicy nas{StorageLogPolicy::forStorage(StorageKind::NetworkShare)};

    EXPECT_GT(hdd.batchBytes, ssd.batchBytes);
    EXPECT_GT(hdd.activeScanBytes, hdd.batchBytes);
    EXPECT_GT(hdd.flushIntervalMs, ssd.flushIntervalMs);
    EXPECT_GT(nas.flushIntervalMs, ssd.flushIntervalMs);

    // MC/DC vector 1: bufferedBytes == 0 -> always false even on Immediate.
    EXPECT_FALSE(hdd.shouldFlush(0U, 99999U, false, FlushUrgency::Immediate));
    // MC/DC vector 2: urgency == Immediate -> true even with 1 byte and 0 ms.
    EXPECT_TRUE(hdd.shouldFlush(1U, 0U, true, FlushUrgency::Immediate));
    // MC/DC vector 3: Normal idle HDD flushes at batchBytes, defers when same-device active.
    EXPECT_TRUE(hdd.shouldFlush(hdd.batchBytes, 0U, false, FlushUrgency::Normal));
    EXPECT_FALSE(hdd.shouldFlush(hdd.batchBytes, 0U, true, FlushUrgency::Normal));
    EXPECT_TRUE(hdd.shouldFlush(hdd.activeScanBytes, 0U, true, FlushUrgency::Normal));
    // MC/DC vector 4: Time threshold flips independently.
    EXPECT_TRUE(hdd.shouldFlush(10U, hdd.flushIntervalMs, false, FlushUrgency::Normal));
    EXPECT_FALSE(hdd.shouldFlush(10U, hdd.flushIntervalMs, true, FlushUrgency::Normal));
    EXPECT_TRUE(hdd.shouldFlush(10U, hdd.activeScanFlushMs, true, FlushUrgency::Normal));
}

TEST(LoggingTypesTests, LogFilterMcdcIndependenceVectors) {
    const LogRecord base{makeRecord(
        LogLevel::Warn, LogCategory::Scanner, StorageKind::LocalHdd, "dev:sdb", "msg", 5000)};

    LogFilter f{};
    f.minLevel = LogLevel::Warn;
    f.categoryMask = tfm::log::categoryBit(LogCategory::Scanner);
    f.storageKindMask = tfm::log::storageKindBit(StorageKind::LocalHdd);
    f.devicePrefix = "dev:sd";
    f.fromTimestampMs = 4000;
    f.toTimestampMs = 6000;
    EXPECT_TRUE(f.matches(base));

    // Flip each single condition independently.
    {
        LogRecord r{base};
        r.level = LogLevel::Info;
        EXPECT_FALSE(f.matches(r));
    }
    {
        LogRecord r{base};
        r.category = LogCategory::Sync;
        EXPECT_FALSE(f.matches(r));
    }
    {
        LogRecord r{base};
        r.storageKind = StorageKind::LocalSsd;
        EXPECT_FALSE(f.matches(r));
    }
    {
        LogRecord r{base};
        r.setDeviceTag("vol:C:/");
        EXPECT_FALSE(f.matches(r));
    }
    {
        LogRecord r{base};
        r.timestampMs = 3999;
        EXPECT_FALSE(f.matches(r));
    }
    {
        LogRecord r{base};
        r.timestampMs = 6001;
        EXPECT_FALSE(f.matches(r));
    }
}

TEST(LogRedactorTests, RedactsSecretsCaseInsensitivelyWithoutRegex) {
    LogRecord clean{makeRecord(
        LogLevel::Info, LogCategory::Scraper, StorageKind::Unknown, "", "Fetched 12 movies")};
    EXPECT_FALSE(LogRedactor::redactInPlace(clean));
    EXPECT_EQ(clean.messageView(), "Fetched 12 movies");

    LogRecord secrets{makeRecord(
        LogLevel::Info,
        LogCategory::Scraper,
        StorageKind::Unknown,
        "",
        "GET /v3?API_KEY=abc123&token=xyz789 Authorization: Bearer eyJhbGci password=\"s3 cr3t\"")};
    EXPECT_TRUE(LogRedactor::redactInPlace(secrets));
    const std::string_view out{secrets.messageView()};
    EXPECT_EQ(out.find("abc123"), std::string_view::npos);
    EXPECT_EQ(out.find("xyz789"), std::string_view::npos);
    EXPECT_EQ(out.find("eyJhbGci"), std::string_view::npos);
    EXPECT_EQ(out.find("s3 cr3t"), std::string_view::npos);
    EXPECT_NE(out.find("API_KEY=[REDACTED]"), std::string_view::npos);
    EXPECT_NE(out.find("password=\"[REDACTED]\""), std::string_view::npos);
}

TEST(LogRingBufferTests, ClampsCapacityAndEnforcesOverflowPolicies) {
    LogRingBuffer minRing{1U};
    EXPECT_EQ(minRing.capacity(), LogRingBuffer::kMinCapacity);

    LogRingBuffer powRing{100U};
    EXPECT_EQ(powRing.capacity(), 128U);

    // Fill 75% (48 of 64) with Info records; PreserveCritical must then drop Info
    // while still accepting Error records up to 64.
    for (std::size_t i{0U}; i < 48U; ++i) {
        EXPECT_TRUE(minRing.tryPush(
            makeRecord(LogLevel::Info, LogCategory::General, StorageKind::Unknown, "", "info"),
            OverflowPolicy::PreserveCritical));
    }
    EXPECT_FALSE(minRing.tryPush(
        makeRecord(LogLevel::Info, LogCategory::General, StorageKind::Unknown, "", "dropped"),
        OverflowPolicy::PreserveCritical));
    for (std::size_t i{48U}; i < 64U; ++i) {
        EXPECT_TRUE(minRing.tryPush(
            makeRecord(LogLevel::Error, LogCategory::General, StorageKind::Unknown, "", "err"),
            OverflowPolicy::PreserveCritical));
    }
    // Now completely full: even Error is dropped without blocking.
    EXPECT_FALSE(minRing.tryPush(
        makeRecord(LogLevel::Fatal, LogCategory::General, StorageKind::Unknown, "", "full"),
        OverflowPolicy::DropNewest));

    LogRecord popped{};
    std::size_t count{0U};
    while (minRing.tryPop(popped)) {
        ++count;
    }
    EXPECT_EQ(count, 64U);
}

TEST(MemoryRingSinkTests, CircularOverwriteMaintainsChronologicalOrder) {
    MemoryRingSink sink{16U, LogLevel::Info};
    EXPECT_EQ(sink.capacity(), 16U);

    std::vector<LogRecord> batch{};
    for (std::uint64_t i{1U}; i <= 25U; ++i) {
        batch.push_back(makeRecord(
            LogLevel::Info, LogCategory::Scanner, StorageKind::LocalHdd, "dev:sda",
            "msg-" + std::to_string(i), 1000 + static_cast<std::int64_t>(i), i));
    }
    // Also include a Debug record below sink minLevel (must be ignored).
    batch.push_back(makeRecord(
        LogLevel::Debug, LogCategory::Scanner, StorageKind::LocalHdd, "dev:sda", "ignored"));

    sink.writeBatch(batch.data(), batch.size(), FlushUrgency::Normal, nullptr);
    EXPECT_EQ(sink.size(), 16U);
    EXPECT_EQ(sink.overwrittenCount(), 9U);

    const std::vector<LogRecord> snap{sink.snapshot()};
    ASSERT_EQ(snap.size(), 16U);
    EXPECT_EQ(snap.front().sequenceId, 10U);
    EXPECT_EQ(snap.back().sequenceId, 25U);

    sink.clear();
    EXPECT_EQ(sink.size(), 0U);
}

TEST(RotatingFileSinkTests, RespectsSameDeviceHddDeferralAndCircularRotation) {
    MockFileSystem fs{};
    fs.setDeviceRoot("/hdd_logs", DeviceRootInfo{"hdd:sda", StorageKind::LocalHdd});
    fs.setFreeSpaceBytes("/hdd_logs", 100U * 1024U * 1024U);

    RotatingFileConfig cfg{};
    cfg.directory = "/hdd_logs";
    cfg.baseName = "tfm.log";
    cfg.maxFileBytes = RotatingFileConfig::kMinFileBytes; // 4096 bytes
    cfg.maxRotatedFiles = 3U;
    cfg.minFreeSpaceBytes = 1024U;
    cfg.minLevel = LogLevel::Info;

    RotatingFileSink sink{fs, cfg};
    EXPECT_EQ(sink.resolvedDevice().storageKind, StorageKind::LocalHdd);
    EXPECT_EQ(sink.activePolicy().batchBytes, 128U * 1024U);

    // While same-device HDD scan is active, a normal Info batch is deferred in RAM.
    FakeActivityQuery activity{};
    activity.activeDevice = "hdd:sda";

    const LogRecord infoRec{makeRecord(
        LogLevel::Info, LogCategory::Scanner, StorageKind::LocalHdd, "hdd:sda", "scanning")};
    sink.writeBatch(&infoRec, 1U, FlushUrgency::Normal, &activity);
    EXPECT_GT(sink.bufferedBytes(), 0U);
    EXPECT_FALSE(fs.exists("/hdd_logs/tfm.log"));

    // Immediate urgency (Error/Fatal) bypasses HDD deferral and writes promptly.
    const LogRecord errRec{makeRecord(
        LogLevel::Error, LogCategory::Scanner, StorageKind::LocalHdd, "hdd:sda", "disk fault")};
    sink.writeBatch(&errRec, 1U, FlushUrgency::Immediate, &activity);
    EXPECT_EQ(sink.bufferedBytes(), 0U);
    EXPECT_TRUE(fs.exists("/hdd_logs/tfm.log"));

    // Trigger >= 5 rotations to verify strict circular cap (.1, .2, .3 only).
    const std::string payload(200U, 'A');
    for (int i{0}; i < 90; ++i) {
        const LogRecord rec{makeRecord(
            LogLevel::Info, LogCategory::Scanner, StorageKind::LocalHdd, "hdd:sda", payload)};
        sink.writeBatch(&rec, 1U, FlushUrgency::Immediate, nullptr);
    }

    EXPECT_GE(sink.rotationCount(), 4U);
    EXPECT_TRUE(fs.exists("/hdd_logs/tfm.log"));
    EXPECT_TRUE(fs.exists("/hdd_logs/tfm.log.1"));
    EXPECT_TRUE(fs.exists("/hdd_logs/tfm.log.2"));
    EXPECT_TRUE(fs.exists("/hdd_logs/tfm.log.3"));
    EXPECT_FALSE(fs.exists("/hdd_logs/tfm.log.4"));
}

TEST(RotatingFileSinkTests, HandlesFreeSpaceExhaustionAndIoFaultsGracefully) {
    MockFileSystem fs{};
    fs.setDeviceRoot("/nas_logs", DeviceRootInfo{"unc://nas/logs", StorageKind::NetworkShare});
    fs.setFreeSpaceBytes("/nas_logs", 512U); // Below minFreeSpaceBytes

    RotatingFileConfig cfg{};
    cfg.directory = "/nas_logs";
    cfg.baseName = "nas.log";
    cfg.minFreeSpaceBytes = 4096U;
    cfg.minLevel = LogLevel::Info;

    RotatingFileSink sink{fs, cfg};
    EXPECT_EQ(sink.resolvedDevice().storageKind, StorageKind::NetworkShare);

    const LogRecord rec{makeRecord(
        LogLevel::Error, LogCategory::Storage, StorageKind::NetworkShare, "unc://nas/logs", "err")};
    sink.writeBatch(&rec, 1U, FlushUrgency::Immediate, nullptr);
    EXPECT_EQ(sink.ioErrorCount(), 1U);
    EXPECT_GT(sink.bufferedBytes(), 0U);
    EXPECT_FALSE(fs.exists("/nas_logs/nas.log"));

    // Restore free space -> next flush drains previously buffered data cleanly.
    fs.setFreeSpaceBytes("/nas_logs", 1024U * 1024U);
    sink.flush(nullptr);
    EXPECT_EQ(sink.bufferedBytes(), 0U);
    EXPECT_TRUE(fs.exists("/nas_logs/nas.log"));

    // Inject transient permission error on next write -> counted without throwing.
    fs.setNextError(FileError::PermissionDenied);
    sink.writeBatch(&rec, 1U, FlushUrgency::Immediate, nullptr);
    EXPECT_EQ(sink.ioErrorCount(), 2U);
}

TEST(LogExporterTests, FormatsPlainJsonlCsvAndRejectsTraversalOrCancel) {
    const std::vector<LogRecord> records{
        makeRecord(LogLevel::Info, LogCategory::Scanner, StorageKind::LocalHdd, "dev:sdb",
                   "=HYPERLINK(\"http://evil\")", 1700000000000, 1U),
        makeRecord(LogLevel::Error, LogCategory::Sync, StorageKind::NetworkShare, "unc://nas",
                   "quote \" slash \\ tab\tctrl\x01", 1700000001000, 2U)
    };

    const std::string csv{LogExporter::formatRecords(records, LogExportFormat::Csv)};
    EXPECT_NE(csv.find("timestamp,seq,thread_id,level,category,storage_kind,device,message\n"),
              std::string::npos);
    // OWASP formula-injection guard prefixes '=' with single quote inside RFC 4180 quotes.
    EXPECT_NE(csv.find("\"'=HYPERLINK(\"\"http://evil\"\")\""), std::string::npos);

    const std::string jsonl{LogExporter::formatRecords(records, LogExportFormat::JsonLines)};
    EXPECT_NE(jsonl.find("\\\" slash \\\\ tab\\tctrl\\u0001"), std::string::npos);

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/exports"), FileError::Ok);

    // Path traversal rejected.
    EXPECT_EQ(LogExporter::exportToFile(
                  fs, "/exports/../escape.log", records, LogExportFormat::PlainText),
              FileError::InvalidPath);
    EXPECT_EQ(LogExporter::exportToFile(fs, "", records, LogExportFormat::PlainText),
              FileError::InvalidPath);

    // Pre-canceled token aborts cleanly.
    tfm::file::CancelSource cancelSrc{};
    cancelSrc.cancel();
    EXPECT_EQ(LogExporter::exportToFile(
                  fs, "/exports/out.log", records, LogExportFormat::PlainText,
                  LogFilter{}, cancelSrc.token()),
              FileError::IoError);

    // Filtered HDD-only export succeeds atomically.
    LogFilter hddOnly{};
    hddOnly.storageKindMask = tfm::log::storageKindBit(StorageKind::LocalHdd);
    EXPECT_EQ(LogExporter::exportToFile(
                  fs, "/exports/hdd.jsonl", records, LogExportFormat::JsonLines, hddOnly),
              FileError::Ok);

    std::vector<std::uint8_t> raw{};
    ASSERT_EQ(fs.readBytes("/exports/hdd.jsonl", raw), FileError::Ok);
    const std::string exported{bytesToString(raw)};
    EXPECT_NE(exported.find("dev:sdb"), std::string::npos);
    EXPECT_EQ(exported.find("unc://nas"), std::string::npos);
}

TEST(ConsoleSinkTests, WritesFormattedLinesToInjectedStream) {
    std::ostringstream oss{};
    ConsoleSink sink{LogLevel::Warn, &oss};
    const std::vector<LogRecord> recs{
        makeRecord(LogLevel::Info, LogCategory::General, StorageKind::Unknown, "", "skip"),
        makeRecord(LogLevel::Warn, LogCategory::Storage, StorageKind::LocalSsd, "nvme0", "warm")
    };
    sink.writeBatch(recs.data(), recs.size(), FlushUrgency::Immediate, nullptr);
    sink.flush(nullptr);
    const std::string out{oss.str()};
    EXPECT_EQ(out.find("skip"), std::string::npos);
    EXPECT_NE(out.find("[WARN] [Storage] [LocalSsd:nvme0] warm\n"), std::string::npos);
}

TEST(LocalFileSystemAppendTests, AppendsSequentiallyAndResolvesLogDir) {
    const std::filesystem::path tmpDir{
        std::filesystem::temp_directory_path() / "tfm_log_append_test"};
    std::error_code ec{};
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    LocalFileSystem fs{};
    const std::string filePath{(tmpDir / "seq.log").generic_u8string()};
    const std::vector<std::uint8_t> part1{'A', 'B', '\n'};
    const std::vector<std::uint8_t> part2{'C', 'D', '\n'};

    EXPECT_EQ(fs.appendBytes(filePath, part1), FileError::Ok);
    EXPECT_EQ(fs.appendBytes(filePath, part2), FileError::Ok);
    EXPECT_EQ(fs.appendBytes("", part1), FileError::InvalidPath);

    std::vector<std::uint8_t> readBack{};
    ASSERT_EQ(fs.readBytes(filePath, readBack), FileError::Ok);
    EXPECT_EQ(bytesToString(readBack), "AB\nCD\n");

    const std::string logDir{PlatformPaths::logDir()};
    if (!logDir.empty()) {
        EXPECT_NE(logDir.find("/tfm/logs"), std::string::npos);
        EXPECT_EQ(logDir.find('\\'), std::string::npos);
    }

    std::filesystem::remove_all(tmpDir, ec);
}

TEST(FileScannerLoggingIntegrationTests, MultiDiskScanEmitsDeviceTaggedLogsAndClearsActivity) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/hdd/movies"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/ssd/music"), FileError::Ok);
    ASSERT_EQ(fs.createDirs("/nas/tv"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/hdd/movies/film.mkv", {1U, 2U}), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ssd/music/track.flac", {3U, 4U}), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/nas/tv/ep01.mkv", {5U, 6U}), FileError::Ok);

    fs.setDeviceRoot("/hdd", DeviceRootInfo{"dev:hdd0", StorageKind::LocalHdd});
    fs.setDeviceRoot("/ssd", DeviceRootInfo{"dev:ssd0", StorageKind::LocalSsd});
    fs.setDeviceRoot("/nas", DeviceRootInfo{"unc://nas/share", StorageKind::NetworkShare});

    LogEngineConfig cfg{};
    cfg.minLevel = LogLevel::Info;
    cfg.pollIntervalMs = 10U;
    LogEngine engine{cfg};
    auto memSink{std::make_shared<MemoryRingSink>(256U, LogLevel::Trace)};
    engine.addSink(memSink);

    const std::vector<std::string> roots{"/hdd", "/ssd", "/nas", "/missing_root"};
    ScanSettings settings{};
    CancelToken cancel{};
    std::vector<ScanRootResult> results{};

    ASSERT_EQ(FileScanner::scanMulti(fs, roots, settings, cancel, results, {}, &engine),
              FileError::Ok);
    engine.flush();

    // All RAII ScanActivityGuards must have been released after scanMulti returns.
    EXPECT_FALSE(engine.isDeviceScanning("dev:hdd0"));
    EXPECT_FALSE(engine.isDeviceScanning("dev:ssd0"));
    EXPECT_FALSE(engine.isDeviceScanning("unc://nas/share"));

    // Verify per-storage-kind filtered snapshots exist.
    LogFilter hddFilter{};
    hddFilter.storageKindMask = tfm::log::storageKindBit(StorageKind::LocalHdd);
    EXPECT_GE(memSink->snapshot(hddFilter).size(), 2U);

    LogFilter ssdFilter{};
    ssdFilter.storageKindMask = tfm::log::storageKindBit(StorageKind::LocalSsd);
    EXPECT_GE(memSink->snapshot(ssdFilter).size(), 2U);

    LogFilter nasFilter{};
    nasFilter.storageKindMask = tfm::log::storageKindBit(StorageKind::NetworkShare);
    EXPECT_GE(memSink->snapshot(nasFilter).size(), 2U);

    // Missing root must have emitted a Warn record.
    LogFilter warnFilter{};
    warnFilter.minLevel = LogLevel::Warn;
    EXPECT_GE(memSink->snapshot(warnFilter).size(), 1U);

    engine.shutdown();
}

} // namespace
