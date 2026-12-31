/// @file TestScraperImGui.cpp
/// @brief Headless edge-case unit and concurrency tests for ScraperUiCore (zero GPU/Qt).
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "BatchRetryQueue.h"
#include "CapTabsModel.h"
#include "HttpClientConfig.h"
#include "HttpLogBuffer.h"
#include "MatchPinStore.h"
#include "NullHttpClient.h"
#include "ResponseCache.h"
#include "SchemaFormModel.h"
#include "ScraperDoctor.h"
#include "ScraperRegistry.h"
#include "ScraperUiArgs.h"
#include "ScraperUiTypes.h"
#include "ScraperUiWorker.h"
#include "ScraperUtils.h"
#include "SqliteResponseCacheStore.h"
#include "ThemeImagePolicy.h"
#include "ZeroHeapGuard.h"

namespace {

using namespace tfm::scraperui;

TEST(ScraperUiArgsTest, ParsesValidFlagsAndRejectsEdgeCases) {
    ScraperUiArgs args{};
    std::string err{};

    ASSERT_TRUE(parseScraperUiArgs({}, args, err));
    EXPECT_FALSE(args.offline);
    EXPECT_FALSE(args.singleProvider);
    EXPECT_FALSE(args.showHelp);

    ASSERT_TRUE(parseScraperUiArgs(
        {"--provider", "tmdb", "--single-provider", "--data-dir", "/tmp/d", "--offline"},
        args,
        err));
    EXPECT_EQ(args.providerId, "tmdb");
    EXPECT_TRUE(args.singleProvider);
    EXPECT_EQ(args.dataDir, "/tmp/d");
    EXPECT_TRUE(args.offline);

    ASSERT_TRUE(parseScraperUiArgs({"-h"}, args, err));
    EXPECT_TRUE(args.showHelp);

    // Invalid / incomplete cases.
    EXPECT_FALSE(parseScraperUiArgs({"--single-provider"}, args, err));
    EXPECT_FALSE(parseScraperUiArgs({"--provider"}, args, err));
    EXPECT_FALSE(parseScraperUiArgs({"--provider", "BAD SLUG!"}, args, err));
    EXPECT_FALSE(parseScraperUiArgs({"--data-dir"}, args, err));
    EXPECT_FALSE(parseScraperUiArgs({"--data-dir", ""}, args, err));
    EXPECT_FALSE(parseScraperUiArgs({"--data-dir", std::string{"a\0b", 3U}}, args, err));
    EXPECT_FALSE(parseScraperUiArgs({"--unknown"}, args, err));
}

TEST(SchemaFormModelTest, LoadsAll32ProvidersAndZeroizesSecrets) {
    tfm::scraper::NullHttpClient nullHttp{};
    tfm::scraper::ScraperRegistry reg{};
    reg.registerBuiltins(nullHttp);
    const auto providers{reg.listAll()};
    ASSERT_EQ(providers.size(), 32U);

    SchemaFormModel model{};
    for (const auto& p : providers) {
        tfm::test::ZeroHeapGuard guard{};
        const std::string_view defUrl{p->defaultBaseUrl()};
        EXPECT_EQ(guard.allocCount(), 0U);
        EXPECT_FALSE(defUrl.empty()) << p->id().str();
        EXPECT_EQ(tfm::scraper::validateBaseUrl(defUrl, false),
                  tfm::scraper::UrlGuardResult::Ok)
            << p->id().str() << ": " << defUrl;

        tfm::scraper::ScraperConfig cfg{};
        cfg.providerId = p->id().str();
        model.load(p->id().str(), p->configSchema(), cfg, defUrl);
        EXPECT_EQ(model.providerId(), p->id().str());
        EXPECT_EQ(model.defaultBaseUrl(), defUrl);
        EXPECT_EQ(model.effectiveBaseUrl(), defUrl);
        EXPECT_FALSE(model.isDirty());
        const tfm::scraper::ScraperConfig roundTrip{model.toConfig()};
        EXPECT_EQ(roundTrip.providerId, p->id().str());
        EXPECT_TRUE(roundTrip.baseUrl.empty());
    }

    // Custom override, revert to default, and reset semantics.
    {
        tfm::scraper::ScraperConfig baseCfg{};
        baseCfg.providerId = "tmdb";
        model.load("tmdb", {}, baseCfg, "https://api.themoviedb.org/3");
        EXPECT_EQ(model.effectiveBaseUrl(), "https://api.themoviedb.org/3");
        EXPECT_TRUE(model.toConfig().baseUrl.empty());

        model.setBaseUrl("https://mirror.example/v3");
        EXPECT_EQ(model.effectiveBaseUrl(), "https://mirror.example/v3");
        EXPECT_EQ(model.toConfig().baseUrl, "https://mirror.example/v3");

        model.setBaseUrl("https://api.themoviedb.org/3");
        EXPECT_TRUE(model.toConfig().baseUrl.empty());

        model.setBaseUrl("https://mirror.example/v3");
        model.setTimeoutMs(10U);
        EXPECT_EQ(model.timeoutMs(), 500U);
        EXPECT_TRUE(model.isDirty());
        model.setTimeoutMs(999999U);
        EXPECT_EQ(model.timeoutMs(), 120000U);
        model.setTimeoutMs(25000U);
        model.setAllowPrivate(true);
        EXPECT_TRUE(model.allowPrivate());
        const auto overrideCfg{model.toConfig()};
        EXPECT_EQ(overrideCfg.timeoutMs, 25000U);
        EXPECT_TRUE(overrideCfg.allowPrivateBaseUrl);

        model.resetToDefaults();
        EXPECT_EQ(model.effectiveBaseUrl(), "https://api.themoviedb.org/3");
        EXPECT_TRUE(model.toConfig().baseUrl.empty());
        EXPECT_EQ(model.timeoutMs(), 10000U);
        EXPECT_FALSE(model.allowPrivate());
    }

    // Synthetic schema covering Secret, Int clamping, and SectionLabel.
    tfm::scraper::ScraperOptionDef secDef{};
    secDef.key = "tok";
    secDef.type = tfm::scraper::ScraperOptionType::Secret;
    secDef.defaultValue = tfm::scraper::ScraperOptionValue::makeSecret({});

    tfm::scraper::ScraperOptionDef intDef{};
    intDef.key = "limit";
    intDef.type = tfm::scraper::ScraperOptionType::Int;
    intDef.minInt = 1;
    intDef.maxInt = 10;
    intDef.defaultValue = tfm::scraper::ScraperOptionValue::makeInt(5);

    tfm::scraper::ScraperOptionDef lblDef{};
    lblDef.key = "hdr";
    lblDef.type = tfm::scraper::ScraperOptionType::SectionLabel;

    tfm::scraper::ScraperConfig cfg{};
    cfg.providerId = "custom";
    model.load("custom", {lblDef, secDef, intDef}, cfg);
    EXPECT_FALSE(model.setRowValue("hdr", tfm::scraper::ScraperOptionValue::makeText("x")));
    EXPECT_FALSE(model.setRowValue("missing", tfm::scraper::ScraperOptionValue::makeInt(1)));

    model.setApiKey("SUPER_SECRET");
    EXPECT_TRUE(model.isDirty());
    ASSERT_TRUE(model.setRowValue("tok", tfm::scraper::ScraperOptionValue::makeSecret("s3cr3t")));
    ASSERT_TRUE(model.setRowValue("limit", tfm::scraper::ScraperOptionValue::makeInt(999)));

    const auto built{model.toConfig()};
    EXPECT_EQ(built.options.count("hdr"), 0U);
    EXPECT_EQ(built.getInt("limit"), 10);
    EXPECT_EQ(built.getString("tok"), "s3cr3t");

    model.clearSecrets();
    EXPECT_TRUE(model.apiKey().empty());
    EXPECT_TRUE(model.toConfig().getString("tok").empty());
    model.markClean();
    EXPECT_FALSE(model.isDirty());
    model.resetToDefaults();
    EXPECT_TRUE(model.isDirty());
    EXPECT_EQ(model.toConfig().getInt("limit"), 5);
}

TEST(ScraperUiWorkerTest, HandlesSubmitCancelExceptionsCapAndStop) {
    ScraperUiWorker worker{};
    EXPECT_EQ(worker.submit({}), 0U);

    const std::uint64_t okId{worker.submit(
        [](std::uint64_t, const tfm::file::CancelToken&) -> WorkerTaskResult {
            return {0U, true, false, "ok"};
        })};
    ASSERT_GT(okId, 0U);

    const std::uint64_t exId{worker.submit(
        [](std::uint64_t, const tfm::file::CancelToken&) -> WorkerTaskResult {
            throw std::runtime_error("boom");
        })};
    ASSERT_GT(exId, 0U);

    std::vector<WorkerTaskResult> results{};
    for (int i{0}; i < 50 && results.size() < 2U; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
        std::vector<WorkerTaskResult> chunk{};
        worker.drainResults(chunk);
        for (auto& r : chunk) {
            results.push_back(std::move(r));
        }
    }
    ASSERT_EQ(results.size(), 2U);
    EXPECT_TRUE(results[0].ok);
    EXPECT_EQ(results[0].taskId, okId);
    EXPECT_FALSE(results[1].ok);
    EXPECT_EQ(results[1].taskId, exId);

    // Block worker and fill queue to kMaxPendingTasks.
    std::atomic<bool> release{false};
    ASSERT_GT(worker.submit(
                  [&](std::uint64_t, const tfm::file::CancelToken& tok) -> WorkerTaskResult {
                      while (!release.load() && !tok.isCanceled()) {
                          std::this_thread::sleep_for(std::chrono::milliseconds{2});
                      }
                      return {0U, false, tok.isCanceled(), "done"};
                  }),
              0U);
    std::this_thread::sleep_for(std::chrono::milliseconds{10});
    for (std::size_t i{0U}; i < ScraperUiWorker::kMaxPendingTasks; ++i) {
        EXPECT_GT(worker.submit(
                      [](std::uint64_t, const tfm::file::CancelToken&) -> WorkerTaskResult {
                          return {0U, true, false, "q"};
                      }),
                  0U);
    }
    EXPECT_EQ(worker.submit(
                  [](std::uint64_t, const tfm::file::CancelToken&) -> WorkerTaskResult {
                      return {0U, true, false, "overflow"};
                  }),
              0U);

    worker.cancelAll();
    release.store(true);
    worker.stop();
    EXPECT_EQ(worker.submit(
                  [](std::uint64_t, const tfm::file::CancelToken&) -> WorkerTaskResult {
                      return {0U, true, false, "after_stop"};
                  }),
              0U);
}

TEST(HttpLogBufferTest, FormatsRedactedEventsAndSanitizesControls) {
    tfm::scraper::HttpLogEvent okEv{};
    okEv.method = "GET";
    okEv.host = "api.themoviedb.org";
    okEv.statusCode = 200U;
    okEv.elapsedMs = 142U;
    okEv.bodyBytes = 1234U;
    EXPECT_EQ(formatHttpLog(okEv), "GET api.themoviedb.org -> 200 (142 ms, 1234 B)");

    tfm::scraper::HttpLogEvent failEv{};
    failEv.method = "POST";
    failEv.host = "api.trakt.tv";
    failEv.statusCode = 0U;
    failEv.elapsedMs = 10002U;
    failEv.error = "timeout";
    EXPECT_EQ(formatHttpLog(failEv), "POST api.trakt.tv -> 0 (timeout, 10002 ms)");

    tfm::scraper::HttpLogEvent emptyEv{};
    EXPECT_EQ(formatHttpLog(emptyEv), "HTTP unknown -> 0 (error, 0 ms)");

    tfm::scraper::HttpLogEvent ctrlEv{};
    ctrlEv.method = "GET\r\n";
    ctrlEv.host = "evil\x7Fhost";
    ctrlEv.statusCode = 403U;
    EXPECT_EQ(formatHttpLog(ctrlEv), "GET?? evil?host -> 403 (0 ms, 0 B)");

    const std::string longHost(200U, 'a');
    tfm::scraper::HttpLogEvent longEv{};
    longEv.method = "GET";
    longEv.host = longHost;
    longEv.statusCode = 200U;
    const std::string formatted{formatHttpLog(longEv)};
    EXPECT_NE(formatted.find("... -> 200"), std::string::npos);
}

TEST(HttpLogBufferTest, FormatsByteSizesWithFixedPointUnits) {
    EXPECT_EQ(formatByteSize(0U), "0 B");
    EXPECT_EQ(formatByteSize(512U), "512 B");
    EXPECT_EQ(formatByteSize(1023U), "1023 B");
    EXPECT_EQ(formatByteSize(1024U), "1.0 KiB");
    EXPECT_EQ(formatByteSize(1536U), "1.5 KiB");
    EXPECT_EQ(formatByteSize(1048576U), "1.0 MiB");
    EXPECT_EQ(formatByteSize(1572864U), "1.5 MiB");
}

TEST(HttpLogBufferTest, EnforcesCapacityEvictionDrainClearAndConcurrency) {
    HttpLogBuffer zeroCap{0U};
    EXPECT_EQ(zeroCap.capacity(), 1U);
    zeroCap.push("a");
    zeroCap.push("b");
    std::vector<std::string> out{};
    zeroCap.drain(out);
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0], "b");

    HttpLogBuffer buf{3U};
    buf.push("1");
    buf.push("2");
    buf.push("3");
    buf.push("4");
    EXPECT_EQ(buf.size(), 3U);
    buf.drain(out);
    ASSERT_EQ(out.size(), 3U);
    EXPECT_EQ(out[0], "2");
    EXPECT_EQ(out[2], "4");
    EXPECT_EQ(buf.size(), 0U);

    buf.push("x");
    buf.clear();
    EXPECT_EQ(buf.size(), 0U);

    HttpLogBuffer mtBuf{kMaxUiLogLines};
    std::vector<std::thread> threads{};
    for (int t{0}; t < 4; ++t) {
        threads.emplace_back([&mtBuf]() {
            tfm::scraper::HttpLogEvent ev{};
            ev.method = "GET";
            ev.host = "example.org";
            ev.statusCode = 200U;
            for (int i{0}; i < 100; ++i) {
                mtBuf.pushEvent(ev);
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    EXPECT_EQ(mtBuf.size(), kMaxUiLogLines);
}

TEST(HttpLogBufferTest, WorkerCarriesDiagAndCachePruneClearWork) {
    ScraperUiWorker worker{};
    const std::uint64_t id{worker.submit(
        [](std::uint64_t, const tfm::file::CancelToken&) -> WorkerTaskResult {
            tfm::scraper::ProviderDiag d{};
            d.providerId = "tmdb";
            d.status = tfm::scraper::ProviderHealth::Ok;
            d.httpStatus = 200U;
            d.latencyMs = 42U;
            WorkerTaskResult r{};
            r.ok = true;
            r.summary = "tmdb: ok";
            r.diag = d;
            return r;
        })};
    ASSERT_GT(id, 0U);
    std::vector<WorkerTaskResult> results{};
    for (int i{0}; i < 50 && results.empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
        worker.drainResults(results);
    }
    ASSERT_EQ(results.size(), 1U);
    ASSERT_TRUE(results[0].diag.has_value());
    EXPECT_EQ(results[0].diag->providerId, "tmdb");
    EXPECT_EQ(results[0].diag->httpStatus, 200U);
    worker.stop();

    const std::filesystem::path tempDb{
        std::filesystem::temp_directory_path() / "tfm_scraper_ui_cache_test.sqlite"};
    std::error_code ec{};
    std::filesystem::remove(tempDb, ec);

    tfm::scraper::SqliteResponseCacheStore::Config cfg{};
    cfg.dbPath = tempDb.string();
    auto store{std::make_shared<tfm::scraper::SqliteResponseCacheStore>(cfg)};
    ASSERT_TRUE(store->open());

    const std::int64_t nowMs{std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count()};
    ASSERT_TRUE(store->save("expired", "old", nowMs - 1000, false, nowMs - 5000));
    ASSERT_TRUE(store->save("fresh", "new", nowMs + 60000, false, nowMs));
    EXPECT_EQ(store->entryCount(), 2U);
    EXPECT_GT(store->totalBytes(), 0U);

    EXPECT_EQ(store->pruneExpired(nowMs), 1U);
    EXPECT_EQ(store->entryCount(), 1U);

    tfm::scraper::ResponseCache cache{};
    cache.attachStore(store);
    cache.put("l1_key", "l1_val");
    cache.clear();
    EXPECT_EQ(cache.size(), 0U);
    EXPECT_EQ(store->entryCount(), 0U);
    EXPECT_EQ(store->totalBytes(), 0U);

    store->close();
    std::filesystem::remove(tempDb, ec);
}

TEST(CapTabsModelTest, ValidatesScraperAndSubtitleQueries) {
    MetaQueryInput mq{};
    mq.title = "  The Matrix  ";
    mq.year = "1999";
    mq.externalId = "603";
    mq.language = "el";
    mq.certCountry = "GR";
    tfm::scraper::ScraperQuery sq{};
    std::string err{};
    ASSERT_TRUE(buildScraperQuery(mq, sq, err));
    EXPECT_EQ(sq.title, "The Matrix");
    ASSERT_TRUE(sq.year.has_value());
    EXPECT_EQ(sq.year->value(), 1999U);
    ASSERT_TRUE(sq.externalId.has_value());
    EXPECT_EQ(sq.options.language.view(), "el");
    EXPECT_EQ(sq.options.certificationCountry, "GR");

    MetaQueryInput emptyMq{};
    EXPECT_FALSE(buildScraperQuery(emptyMq, sq, err));

    MetaQueryInput badYearMq{};
    badYearMq.title = "X";
    badYearMq.year = "99";
    EXPECT_FALSE(buildScraperQuery(badYearMq, sq, err));
    badYearMq.year = "abcd";
    EXPECT_FALSE(buildScraperQuery(badYearMq, sq, err));

    MetaQueryInput badLangMq{};
    badLangMq.title = "X";
    badLangMq.language = "greek";
    EXPECT_FALSE(buildScraperQuery(badLangMq, sq, err));

    SubQueryInput si{};
    si.title = "Show";
    si.season = 1;
    si.episode = 2;
    si.languages = " en , el , ";
    tfm::scraper::SubtitleQuery subQ{};
    ASSERT_TRUE(buildSubtitleQuery(si, subQ, err));
    ASSERT_EQ(subQ.languages.size(), 2U);
    EXPECT_EQ(subQ.languages[0].view(), "en");
    EXPECT_EQ(subQ.languages[1].view(), "el");
    EXPECT_EQ(subQ.seasonNumber, 1U);
    EXPECT_EQ(subQ.episodeNumber, 2U);

    si.languages = "  ";
    ASSERT_TRUE(buildSubtitleQuery(si, subQ, err));
    ASSERT_EQ(subQ.languages.size(), 1U);
    EXPECT_EQ(subQ.languages[0].view(), "en");

    si.languages = "invalid";
    EXPECT_FALSE(buildSubtitleQuery(si, subQ, err));
    si.languages = "en";
    si.season = -1;
    EXPECT_FALSE(buildSubtitleQuery(si, subQ, err));
    si.season = 70000;
    EXPECT_FALSE(buildSubtitleQuery(si, subQ, err));
}

TEST(CapTabsModelTest, FiltersArtworkValidatesStrmPathsAndStalePayloads) {
    tfm::scraper::ArtworkCandidate p1{};
    p1.kind = tfm::media::ArtworkKind::Poster;
    p1.language = "en";
    p1.width = 1000U;
    p1.height = 1500U;
    p1.likes = 5U;

    tfm::scraper::ArtworkCandidate p2{};
    p2.kind = tfm::media::ArtworkKind::Poster;
    p2.language = "";
    p2.width = 1000U;
    p2.height = 1500U;
    p2.likes = 2U;

    tfm::scraper::ArtworkCandidate f1{};
    f1.kind = tfm::media::ArtworkKind::Fanart;
    f1.language = "en";
    f1.width = 640U;
    f1.height = 360U;

    const std::vector<tfm::scraper::ArtworkCandidate> all{p1, p2, f1};
    ArtworkFilter filt{};
    filt.filterByKind = true;
    filt.kind = tfm::media::ArtworkKind::Poster;
    filt.preferTextless = true;
    const auto posters{filterArtwork(all, filt)};
    ASSERT_EQ(posters.size(), 2U);
    EXPECT_TRUE(posters[0].language.empty());
    EXPECT_EQ(posters[1].language, "en");

    filt.textlessOnly = true;
    EXPECT_EQ(filterArtwork(all, filt).size(), 1U);

    filt.textlessOnly = false;
    filt.filterByKind = false;
    filt.language = "EN";
    filt.minWidth = 800U;
    EXPECT_EQ(filterArtwork(all, filt).size(), 1U);

    EXPECT_EQ(formatStrmContent("https://example.org/t.mp4"), "https://example.org/t.mp4\n");
    EXPECT_EQ(formatStrmContent("HTTP://example.org/t.mp4"), "HTTP://example.org/t.mp4\n");
    EXPECT_TRUE(formatStrmContent("").empty());
    EXPECT_TRUE(formatStrmContent("file:///etc/passwd").empty());
    EXPECT_TRUE(formatStrmContent("javascript:alert(1)").empty());
    EXPECT_TRUE(formatStrmContent("https://example.org/a\nb").empty());

    EXPECT_TRUE(isSafeOutputDir("/tmp/out"));
    EXPECT_TRUE(isSafeOutputDir("C:\\media\\movies"));
    EXPECT_FALSE(isSafeOutputDir(""));
    EXPECT_FALSE(isSafeOutputDir("/tmp/../etc"));
    EXPECT_FALSE(isSafeOutputDir("a\\..\\b"));
    EXPECT_FALSE(isSafeOutputDir(std::string{"a\0b", 3U}));

    CapTaskPayload payload{};
    payload.providerId = "tmdb";
    EXPECT_TRUE(matchesActiveProv(payload, "tmdb"));
    EXPECT_FALSE(matchesActiveProv(payload, "tvdb"));
    payload.providerId.clear();
    EXPECT_FALSE(matchesActiveProv(payload, "tmdb"));
}

TEST(PinsAndRetryHelpersTest, ListsUnpinsClearsRejectionsAndListsAllRetryItems) {
    tfm::scraper::MatchPinStore pins{};
    EXPECT_TRUE(pins.listEntries().empty());
    EXPECT_FALSE(pins.unpinKey("movie:missing"));
    EXPECT_FALSE(pins.clearRejKey("movie:missing"));

    tfm::scraper::MatchPinKey k1{};
    k1.mediaKind = tfm::scraper::ScraperMediaKind::Movie;
    k1.normalizedTitle = "zebra";
    tfm::media::ExternalId id1{};
    id1.id = "101";
    ASSERT_TRUE(pins.pinMatch(k1, "tmdb", id1, 1000));
    ASSERT_TRUE(pins.rejectCandidate(k1, "imdb", id1, 1001));

    tfm::scraper::MatchPinKey k2{};
    k2.mediaKind = tfm::scraper::ScraperMediaKind::Movie;
    k2.normalizedTitle = "alpha";
    tfm::media::ExternalId id2{};
    id2.id = "202";
    ASSERT_TRUE(pins.pinMatch(k2, "tvdb", id2, 1002));

    const auto listed{pins.listEntries()};
    ASSERT_EQ(listed.size(), 2U);
    EXPECT_EQ(listed[0].first, "movie:alpha");
    EXPECT_EQ(listed[1].first, "movie:zebra");

    // Unpin keeps rejections on zebra, removes alpha entirely.
    EXPECT_TRUE(pins.unpinKey("movie:zebra"));
    EXPECT_FALSE(pins.unpinKey("movie:zebra"));
    EXPECT_EQ(pins.size(), 2U);
    EXPECT_TRUE(pins.unpinKey("movie:alpha"));
    EXPECT_EQ(pins.size(), 1U);
    EXPECT_TRUE(pins.clearRejKey("movie:zebra"));
    EXPECT_FALSE(pins.clearRejKey("movie:zebra"));
    EXPECT_EQ(pins.size(), 0U);

    tfm::scraper::BatchRetryQueue q{};
    EXPECT_TRUE(q.listAll().empty());
    ASSERT_TRUE(q.enqueue("b", tfm::scraper::ScraperMediaKind::Movie, "tmdb",
                          tfm::scraper::ScraperError::NetworkError, 1000, 50000));
    ASSERT_TRUE(q.enqueue("a", tfm::scraper::ScraperMediaKind::Movie, "tvdb",
                          tfm::scraper::ScraperError::RateLimited, 1000, 1000));
    ASSERT_TRUE(q.enqueue("c", tfm::scraper::ScraperMediaKind::TvShow, "trakt",
                          tfm::scraper::ScraperError::NetworkError, 1000, 1000));

    // collectDue at t=2000 hides "b"; listAll() returns all 3 sorted by nextRetryAtMs, itemKey.
    EXPECT_EQ(q.collectDue(2000).size(), 2U);
    const auto all{q.listAll()};
    ASSERT_EQ(all.size(), 3U);
    EXPECT_EQ(all[0].itemKey, "a");
    EXPECT_EQ(all[1].itemKey, "c");
    EXPECT_EQ(all[2].itemKey, "b");
}

TEST(ThemeImagePolicyTest, ComputesDpiScaleAndValidatesImagesZeroHeap) {
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_FLOAT_EQ(computeDpiScale(0.0F), 1.0F);
        EXPECT_FLOAT_EQ(computeDpiScale(-120.0F), 1.0F);
        EXPECT_FLOAT_EQ(computeDpiScale(std::numeric_limits<float>::quiet_NaN()), 1.0F);
        EXPECT_FLOAT_EQ(computeDpiScale(std::numeric_limits<float>::infinity()), 1.0F);
        EXPECT_FLOAT_EQ(computeDpiScale(72.0F), 1.0F);
        EXPECT_FLOAT_EQ(computeDpiScale(96.0F), 1.0F);
        EXPECT_FLOAT_EQ(computeDpiScale(144.0F), 1.5F);
        EXPECT_FLOAT_EQ(computeDpiScale(480.0F), 3.0F);
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    const std::string png{"\x89PNG\r\n\x1a\n" "body", 12U};
    const std::string jpg{"\xFF\xD8\xFF" "data", 7U};
    const std::string webp{"RIFF1234WEBP", 12U};
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_EQ(sniffImageMagic(png), ImageMagic::Png);
        EXPECT_EQ(sniffImageMagic(jpg), ImageMagic::Jpeg);
        EXPECT_EQ(sniffImageMagic(webp), ImageMagic::WebP);
        EXPECT_EQ(sniffImageMagic("GIF89a"), ImageMagic::Unknown);
        EXPECT_EQ(sniffImageMagic("\x89PNG"), ImageMagic::Unknown);
        EXPECT_EQ(sniffImageMagic(""), ImageMagic::Unknown);

        EXPECT_TRUE(validateImagePayload(png, 100U, 200U));
        EXPECT_FALSE(validateImagePayload("", 100U, 200U));
        EXPECT_FALSE(validateImagePayload("plain text", 100U, 200U));
        EXPECT_FALSE(validateImagePayload(png, 0U, 200U));
        EXPECT_FALSE(validateImagePayload(png, 100U, 0U));
        EXPECT_FALSE(validateImagePayload(png, kMaxImageDim + 1U, 10U));
        EXPECT_FALSE(validateImagePayload(png, 10U, kMaxImageDim + 1U));

        EXPECT_TRUE(validateRgbaBuffer(10U, 20U, 800U));
        EXPECT_FALSE(validateRgbaBuffer(10U, 20U, 799U));
        EXPECT_FALSE(validateRgbaBuffer(0U, 20U, 0U));
        EXPECT_FALSE(validateRgbaBuffer(kMaxImageDim + 1U, 1U, (kMaxImageDim + 1U) * 4U));
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    std::string oversized(kMaxImageBytes + 1U, 'x');
    oversized[0] = static_cast<char>(0x89U);
    oversized[1] = 'P';
    oversized[2] = 'N';
    oversized[3] = 'G';
    oversized[4] = '\r';
    oversized[5] = '\n';
    oversized[6] = 0x1A;
    oversized[7] = '\n';
    EXPECT_FALSE(validateImagePayload(oversized, 16U, 16U));
}

TEST(ThemeImagePolicyTest, FitsPreviewBoundsWithAspectAndZeroHeap) {
    tfm::test::ZeroHeapGuard guard{};
    std::uint32_t dw{99U};
    std::uint32_t dh{99U};

    // Invalid inputs zero outputs and return false.
    EXPECT_FALSE(fitPreviewBounds(0U, 100U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 0U);
    EXPECT_EQ(dh, 0U);
    EXPECT_FALSE(fitPreviewBounds(100U, 0U, kMaxPreviewDim, dw, dh));
    EXPECT_FALSE(fitPreviewBounds(100U, 100U, 0U, dw, dh));
    EXPECT_FALSE(fitPreviewBounds(kMaxImageDim + 1U, 100U, kMaxPreviewDim, dw, dh));
    EXPECT_FALSE(fitPreviewBounds(100U, kMaxImageDim + 1U, kMaxPreviewDim, dw, dh));

    // Exact boundary and smaller inputs are never upscaled.
    ASSERT_TRUE(fitPreviewBounds(512U, 512U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 512U);
    EXPECT_EQ(dh, 512U);
    ASSERT_TRUE(fitPreviewBounds(300U, 450U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 300U);
    EXPECT_EQ(dh, 450U);

    // Just over boundary triggers downscale.
    ASSERT_TRUE(fitPreviewBounds(513U, 513U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 512U);
    EXPECT_EQ(dh, 512U);

    // Landscape 4K fanart (3840x2160 -> 512x288).
    ASSERT_TRUE(fitPreviewBounds(3840U, 2160U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 512U);
    EXPECT_EQ(dh, 288U);

    // Portrait poster (2000x3000 -> 341x512).
    ASSERT_TRUE(fitPreviewBounds(2000U, 3000U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 341U);
    EXPECT_EQ(dh, 512U);

    // Extreme aspect ratio clamps minor axis to at least 1.
    ASSERT_TRUE(fitPreviewBounds(4000U, 1U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 512U);
    EXPECT_EQ(dh, 1U);
    ASSERT_TRUE(fitPreviewBounds(1U, 4000U, kMaxPreviewDim, dw, dh));
    EXPECT_EQ(dw, 1U);
    EXPECT_EQ(dh, 512U);

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(CapTabsModelTest, FormatsEntitiesAndMapsPoliciesAndRetryErrors) {
    EXPECT_EQ(formatEpisodeGroups({}), "No episode groups found.");
    tfm::media::EpisodeGroup g{};
    g.name = "DVD Order";
    g.order = tfm::media::EpisodeOrder::Dvd;
    g.entries.push_back(tfm::media::EpisodeGroupEntry{1U, 1U, 1U, 2U});
    g.truncated = true;
    const std::string gText{formatEpisodeGroups({g})};
    EXPECT_NE(gText.find("DVD Order"), std::string::npos);
    EXPECT_NE(gText.find("truncated"), std::string::npos);

    tfm::scraper::MovieSetResult ms{};
    ms.set.name = "Matrix Collection";
    ms.set.overview = "Sci-fi trilogy";
    tfm::media::Movie m{};
    m.title = "The Matrix";
    m.year = tfm::media::ReleaseYear::create(1999U);
    ms.movies.push_back(m);
    const std::string msText{formatMovieSetResult(ms)};
    EXPECT_NE(msText.find("Matrix Collection"), std::string::npos);
    EXPECT_NE(msText.find("The Matrix (1999)"), std::string::npos);

    tfm::media::Artist art{};
    art.name = "Daft Punk";
    art.genres = {"Electronic", "House"};
    art.biography = "French duo.";
    EXPECT_NE(formatArtistDetail(art).find("Electronic, House"), std::string::npos);

    tfm::media::Album alb{};
    alb.title = "Discovery";
    alb.artistName = "Daft Punk";
    alb.year = tfm::media::ReleaseYear::create(2001U);
    tfm::media::Song s{};
    s.title = "One More Time";
    s.durationSec = 320U;
    alb.songs.push_back(s);
    const std::string albText{formatAlbumDetail(alb)};
    EXPECT_NE(albText.find("1. One More Time (320 s)"), std::string::npos);

    s.artistName = "Daft Punk";
    s.albumTitle = "Discovery";
    EXPECT_NE(formatSongDetail(s).find("Album: Discovery"), std::string::npos);

    EXPECT_EQ(mapSubEncodingIdx(0), tfm::scraper::SubtitleEncoding::Auto);
    EXPECT_EQ(mapSubEncodingIdx(1), tfm::scraper::SubtitleEncoding::Utf8);
    EXPECT_EQ(mapSubEncodingIdx(2), tfm::scraper::SubtitleEncoding::Utf16Le);
    EXPECT_EQ(mapSubEncodingIdx(3), tfm::scraper::SubtitleEncoding::Windows1253);
    EXPECT_EQ(mapSubEncodingIdx(4), tfm::scraper::SubtitleEncoding::Windows1251);
    EXPECT_EQ(mapSubEncodingIdx(5), tfm::scraper::SubtitleEncoding::Windows1250);
    EXPECT_EQ(mapSubEncodingIdx(6), tfm::scraper::SubtitleEncoding::Windows1256);
    EXPECT_EQ(mapSubEncodingIdx(7), tfm::scraper::SubtitleEncoding::Windows1252);
    EXPECT_EQ(mapSubEncodingIdx(99), tfm::scraper::SubtitleEncoding::Auto);

    EXPECT_EQ(mapArtCollisionIdx(0), tfm::scraper::ArtworkCollisionPolicy::SkipExisting);
    EXPECT_EQ(mapArtCollisionIdx(1), tfm::scraper::ArtworkCollisionPolicy::Overwrite);
    EXPECT_EQ(mapArtCollisionIdx(2), tfm::scraper::ArtworkCollisionPolicy::AppendIndex);
    EXPECT_EQ(mapArtCollisionIdx(-1), tfm::scraper::ArtworkCollisionPolicy::SkipExisting);

    EXPECT_EQ(mapSubCollisionIdx(0), tfm::scraper::SubtitleCollisionPolicy::SkipExisting);
    EXPECT_EQ(mapSubCollisionIdx(1), tfm::scraper::SubtitleCollisionPolicy::Overwrite);
    EXPECT_EQ(mapSubCollisionIdx(2), tfm::scraper::SubtitleCollisionPolicy::AppendIndex);
    EXPECT_EQ(mapSubCollisionIdx(9), tfm::scraper::SubtitleCollisionPolicy::SkipExisting);

    EXPECT_EQ(mapRetryError(tfm::scraper::ScraperError::Ok),
              tfm::scraper::RetryDisposition::Succeeded);
    EXPECT_EQ(mapRetryError(tfm::scraper::ScraperError::Canceled),
              tfm::scraper::RetryDisposition::Canceled);
    EXPECT_EQ(mapRetryError(tfm::scraper::ScraperError::NotSupported),
              tfm::scraper::RetryDisposition::PermanentFail);
    EXPECT_EQ(mapRetryError(tfm::scraper::ScraperError::RateLimited),
              tfm::scraper::RetryDisposition::RetryableFail);
    EXPECT_EQ(mapRetryError(tfm::scraper::ScraperError::NetworkError),
              tfm::scraper::RetryDisposition::RetryableFail);

    tfm::scraper::ActorCacheReport rep{};
    rep.downloaded = 3U;
    rep.skippedExisting = 2U;
    rep.skippedInvalid = 1U;
    rep.failed = 0U;
    EXPECT_EQ(formatActorReport(rep), "Actors: downloaded=3 skipped=2 invalid=1 failed=0");
    rep.canceled = true;
    EXPECT_EQ(formatActorReport(rep),
              "Actors: downloaded=3 skipped=2 invalid=1 failed=0 (canceled)");
}

} // namespace
