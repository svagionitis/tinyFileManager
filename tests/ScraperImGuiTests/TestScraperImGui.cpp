/// @file TestScraperImGui.cpp
/// @brief Headless edge-case unit and concurrency tests for ScraperUiCore (zero GPU/Qt).
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "NullHttpClient.h"
#include "SchemaFormModel.h"
#include "ScraperRegistry.h"
#include "ScraperUiArgs.h"
#include "ScraperUiTypes.h"
#include "ScraperUiWorker.h"
#include "ScraperUtils.h"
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

} // namespace
