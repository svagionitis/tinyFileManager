/// @file TestScraperDoctor.cpp
/// @brief Edge-case, fault-injection, and redaction tests for ScraperDoctor & FieldProvenance.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "FieldProvenance.h"
#include "IHttpClient.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MetadataMerge.h"
#include "RateLimiter.h"
#include "ScraperDoctor.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "TmdbScraper.h"

namespace tfm::scraper {
namespace {

class StubHttpClient final : public IHttpClient {
public:
    bool ok{true};
    std::uint16_t statusCode{200U};
    std::string body{R"({"results":[]})"};

    [[nodiscard]] bool get(const HttpRequest& /*req*/, HttpResponse& outResp) override {
        outResp = HttpResponse{};
        outResp.statusCode = statusCode;
        outResp.body = body;
        return ok;
    }
};

TEST(ScraperDoctorTest, ClassifiesAllHealthStatusesAndNeverLeaksSecrets) {
    StubHttpClient http{};
    TmdbScraper tmdb{http};

    // 1. SSRF baseUrl blocked without touching HTTP.
    {
        ScraperConfig cfg{};
        cfg.apiKey = ApiKey{"top-secret-key"};
        cfg.baseUrl = "http://169.254.169.254/latest";
        const ProviderDiag d{ScraperDoctor::probeOne(tmdb, cfg, true)};
        EXPECT_EQ(d.status, ProviderHealth::BlockedUrl);
        EXPECT_TRUE(d.hasApiKey);
        EXPECT_EQ(d.detail.find("top-secret-key"), std::string::npos);
        EXPECT_EQ(formatDiagJson({d}).find("top-secret-key"), std::string::npos);
    }

    // 2. NoHttpClient.
    {
        ScraperConfig cfg{};
        cfg.apiKey = ApiKey{"k"};
        const ProviderDiag d{ScraperDoctor::probeOne(tmdb, cfg, false)};
        EXPECT_EQ(d.status, ProviderHealth::NoHttpClient);
    }

    // 3. CircuitOpen from RateLimiter.
    {
        RateLimiter limiter{[]() -> std::int64_t { return 1000; }};
        limiter.notifyRateLimited("tmdb", 60000U);
        ScraperConfig cfg{};
        cfg.apiKey = ApiKey{"k"};
        const ProviderDiag d{ScraperDoctor::probeOne(tmdb, cfg, true, &limiter)};
        EXPECT_EQ(d.status, ProviderHealth::CircuitOpen);
    }

    // 4. Unconfigured (empty apiKey).
    {
        ScraperConfig cfg{};
        const ProviderDiag d{ScraperDoctor::probeOne(tmdb, cfg, true)};
        EXPECT_EQ(d.status, ProviderHealth::Unconfigured);
        EXPECT_FALSE(d.hasApiKey);
    }

    // 5. Healthy (200) and deterministic latency calculation.
    {
        int calls{0};
        const auto clockFn = [&calls]() -> std::int64_t {
            return (calls++ == 0) ? 1000 : 1042;
        };
        http.ok = true;
        http.statusCode = 200U;
        ScraperConfig cfg{};
        cfg.apiKey = ApiKey{"real-secret-999"};
        const ProviderDiag d{ScraperDoctor::probeOne(tmdb, cfg, true, nullptr, clockFn)};
        EXPECT_EQ(d.status, ProviderHealth::Ok);
        EXPECT_EQ(d.latencyMs, 42U);
        EXPECT_EQ(formatDiagJson({d}).find("real-secret-999"), std::string::npos);
    }

    // 6. Clock regression clamps latencyMs to 0.
    {
        int calls{0};
        const auto regClock = [&calls]() -> std::int64_t {
            return (calls++ == 0) ? 5000 : 4000;
        };
        const ProviderDiag d{ScraperDoctor::probeOne(tmdb, ScraperConfig{
            "tmdb", ApiKey{"k"}, {}, false, 1000U, {}}, true, nullptr, regClock)};
        EXPECT_EQ(d.latencyMs, 0U);
    }

    // 7. HTTP 401 -> AuthFailed, 429 -> RateLimited, 500 -> Unreachable.
    {
        ScraperConfig cfg{};
        cfg.apiKey = ApiKey{"bad-key"};
        http.statusCode = 401U;
        EXPECT_EQ(ScraperDoctor::probeOne(tmdb, cfg, true).status, ProviderHealth::AuthFailed);
        http.statusCode = 429U;
        EXPECT_EQ(ScraperDoctor::probeOne(tmdb, cfg, true).status, ProviderHealth::RateLimited);
        http.statusCode = 500U;
        EXPECT_EQ(ScraperDoctor::probeOne(tmdb, cfg, true).status, ProviderHealth::Unreachable);
        http.ok = false;
        EXPECT_EQ(ScraperDoctor::probeOne(tmdb, cfg, true).status, ProviderHealth::Unreachable);
    }

    // 8. allHealthyOrUnconfigured helper.
    EXPECT_TRUE(ScraperDoctor::allHealthyOrUnconfigured({
        {"a", "A", ProviderHealth::Ok, 10U, 200U, true, {}, ""},
        {"b", "B", ProviderHealth::Unconfigured, 0U, 0U, false, {}, ""}
    }));
    EXPECT_FALSE(ScraperDoctor::allHealthyOrUnconfigured({
        {"a", "A", ProviderHealth::Ok, 10U, 200U, true, {}, ""},
        {"b", "B", ProviderHealth::AuthFailed, 10U, 401U, true, {}, ""}
    }));
}

TEST(FieldProvenanceTest, RoundTripsJsonAndEnforcesBounds) {
    tfm::media::FieldProvenanceMap prov{};
    tfm::media::markFieldManual(prov, "title", 1000);
    prov["plot"] = tfm::media::FieldOrigin{"tmdb", 2000, false};

    EXPECT_TRUE(tfm::media::isFieldManual(prov, "title"));
    EXPECT_FALSE(tfm::media::isFieldManual(prov, "plot"));
    tfm::media::clearFieldManual(prov, "title");
    EXPECT_FALSE(tfm::media::isFieldManual(prov, "title"));
    tfm::media::markFieldManual(prov, "title", 1500);

    // Invalid key ignored cleanly.
    tfm::media::markFieldManual(prov, "../evil", 1000);
    EXPECT_EQ(prov.size(), 2U);

    const std::string json{tfm::media::serializeProvenance(prov)};
    tfm::media::FieldProvenanceMap parsed{};
    ASSERT_TRUE(tfm::media::parseProvenance(json, parsed));
    ASSERT_EQ(parsed.size(), 2U);
    EXPECT_TRUE(parsed["title"].isManualEdit);
    EXPECT_EQ(parsed["title"].providerId, "manual");
    EXPECT_EQ(parsed["plot"].providerId, "tmdb");
    EXPECT_EQ(parsed["plot"].updatedAtMs, 2000);

    // Fault injection: corrupt, oversized, non-object, >64 entries.
    EXPECT_FALSE(tfm::media::parseProvenance("", parsed));
    EXPECT_FALSE(tfm::media::parseProvenance("{bad", parsed));
    EXPECT_FALSE(tfm::media::parseProvenance("[]", parsed));
    EXPECT_FALSE(tfm::media::parseProvenance(
        std::string(tfm::media::kMaxProvenanceBytes + 1U, ' '), parsed));
    EXPECT_FALSE(tfm::media::parseProvenance(
        R"({"../bad":{"provider":"tmdb","updatedAtMs":1,"manual":false}})", parsed));
}

TEST(FieldProvenanceTest, StaleMaskAndMergeProtectManualEdits) {
    tfm::media::FieldProvenanceMap prov{};
    tfm::media::markFieldManual(prov, "title", 1000);
    prov["plot"] = tfm::media::FieldOrigin{"tmdb", 5000, false};

    // At now=6000, maxAge=2000 -> plot age=1000 (fresh), title manual (locked), tagline missing (stale).
    const ScrapeFieldMask mask{MetadataMerge::computeStaleMask(prov, 6000, 2000)};
    EXPECT_FALSE(mask.title);
    EXPECT_FALSE(mask.plot);
    EXPECT_TRUE(mask.tagline);

    // Exact boundary: now=7000, updated=5000, maxAge=2000 -> stale.
    const ScrapeFieldMask atBoundary{MetadataMerge::computeStaleMask(prov, 7000, 2000)};
    EXPECT_TRUE(atBoundary.plot);

    // Clock skew (now < updated) -> treated as stale.
    const ScrapeFieldMask skewed{MetadataMerge::computeStaleMask(prov, 4000, 2000)};
    EXPECT_TRUE(skewed.plot);

    // maxAgeMs <= 0 -> all non-manual stale.
    const ScrapeFieldMask zeroAge{MetadataMerge::computeStaleMask(prov, 6000, 0)};
    EXPECT_FALSE(zeroAge.title);
    EXPECT_TRUE(zeroAge.plot);

    // mergeMovieProv protects manual edit even under OverwriteAll.
    tfm::media::Movie target{};
    target.title = "User Title";
    target.plot = "Old Plot";

    tfm::media::Movie scraped{};
    scraped.title = "Remote Title";
    scraped.plot = "New Plot";
    scraped.tagline = "Fresh Tagline";

    const MergeReport rep{MetadataMerge::mergeMovieProv(
        target, scraped, ScrapeFieldMask::all(), OverwriteMode::OverwriteAll, prov, "imdb", 9000)};
    EXPECT_EQ(target.title, "User Title");
    EXPECT_EQ(target.plot, "New Plot");
    EXPECT_EQ(target.tagline, "Fresh Tagline");
    EXPECT_GE(rep.fieldsPreserved, 1U);
    EXPECT_EQ(prov["title"].providerId, "manual");
    EXPECT_EQ(prov["plot"].providerId, "imdb");
    EXPECT_EQ(prov["plot"].updatedAtMs, 9000);
    EXPECT_EQ(prov["tagline"].providerId, "imdb");
}

} // namespace
} // namespace tfm::scraper
