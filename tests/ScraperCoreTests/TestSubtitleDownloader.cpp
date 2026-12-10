/// @file TestSubtitleDownloader.cpp
/// @brief Edge-case, zero-heap, security, and end-to-end tests for OpenSubtitles & SubtitleDownloader.

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "IHttpClient.h"
#include "MockFileSystem.h"
#include "OpenSubtitlesHash.h"
#include "OpenSubtitlesScraper.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"
#include "ZeroHeapGuard.h"

namespace {

class MockSubHttpClient final : public tfm::scraper::IHttpClient {
public:
    std::map<std::string, tfm::scraper::HttpResponse> getFixtures{};
    std::map<std::string, tfm::scraper::HttpResponse> postFixtures{};
    std::vector<std::string> getUrls{};
    std::vector<std::pair<std::string, std::string>> postCalls{};
    bool sawApiKeyHeader{false};
    bool sawUserAgentHeader{false};

    [[nodiscard]] bool get(const tfm::scraper::HttpRequest& req,
                           tfm::scraper::HttpResponse& outResp) override {
        getUrls.push_back(req.url);
        for (const auto& kv : req.headers) {
            if (kv.first == "Api-Key" && !kv.second.empty()) {
                sawApiKeyHeader = true;
            }
            if (kv.first == "User-Agent" && !kv.second.empty()) {
                sawUserAgentHeader = true;
            }
        }
        const auto it{getFixtures.find(req.url)};
        if (it == getFixtures.end()) {
            outResp = tfm::scraper::HttpResponse{"", 0U, 404U};
            return true;
        }
        outResp = it->second;
        return outResp.statusCode != 0U;
    }

    [[nodiscard]] bool post(const tfm::scraper::HttpRequest& req,
                            std::string_view body,
                            tfm::scraper::HttpResponse& outResp) override {
        postCalls.emplace_back(req.url, std::string{body});
        const auto it{postFixtures.find(req.url)};
        if (it == postFixtures.end()) {
            outResp = tfm::scraper::HttpResponse{"", 0U, 404U};
            return true;
        }
        outResp = it->second;
        return outResp.statusCode != 0U;
    }
};

TEST(SubtitleDownloaderTests, OpenSubtitlesHashMatchesKnownVectorBoundariesAndIsZeroHeap) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/v"), tfm::file::FileError::Ok);

    // Boundary 1: 65535 bytes (< 64 KiB) must be rejected.
    ASSERT_EQ(fs.writeAtomic("/v/too_small.mkv", std::vector<std::uint8_t>(65535U, 1U)),
              tfm::file::FileError::Ok);
    std::uint64_t hashVal{0U};
    std::uint64_t sizeVal{0U};
    EXPECT_EQ(tfm::scraper::OpenSubtitlesHash::compute(fs, "/v/too_small.mkv", hashVal, sizeVal),
              tfm::file::FileError::InvalidPath);
    EXPECT_EQ(tfm::scraper::OpenSubtitlesHash::compute(fs, "/v", hashVal, sizeVal),
              tfm::file::FileError::InvalidPath);
    EXPECT_EQ(tfm::scraper::OpenSubtitlesHash::compute(fs, "/v/missing.mkv", hashVal, sizeVal),
              tfm::file::FileError::NotFound);

    // Boundary 2: Exact 65536 bytes (head == tail): all 0x01 bytes ->
    // each LE64 word is 0x0101010101010101ULL, 8192 words in head + 8192 words in tail.
    ASSERT_EQ(fs.writeAtomic("/v/exact64k.mkv", std::vector<std::uint8_t>(65536U, 0x01U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(tfm::scraper::OpenSubtitlesHash::compute(fs, "/v/exact64k.mkv", hashVal, sizeVal),
              tfm::file::FileError::Ok);
    EXPECT_EQ(sizeVal, 65536U);
    const std::uint64_t expected64k{
        65536ULL + (2ULL * 8192ULL * 0x0101010101010101ULL)};
    EXPECT_EQ(hashVal, expected64k);
    EXPECT_EQ(tfm::scraper::OpenSubtitlesHash::toHex(hashVal).size(), 16U);

    // Zero-heap verification on sumLe64Block & formatHex (CERT ERR55-CPP).
    const std::uint8_t sample[16]{1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
                                  2U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    char hexBuf[tfm::scraper::OpenSubtitlesHash::kHashHexLen]{};
    std::uint64_t blockSum{0U};
    std::uint64_t nullSum{1U};
    std::uint64_t shortSum{1U};
    {
        tfm::test::ZeroHeapGuard guard{};
        blockSum = tfm::scraper::OpenSubtitlesHash::sumLe64Block(sample, 16U);
        nullSum = tfm::scraper::OpenSubtitlesHash::sumLe64Block(nullptr, 16U);
        shortSum = tfm::scraper::OpenSubtitlesHash::sumLe64Block(sample, 7U);
        tfm::scraper::OpenSubtitlesHash::formatHex(0x0123456789ABCDEFULL, hexBuf);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    EXPECT_EQ(blockSum, 3U);
    EXPECT_EQ(nullSum, 0U);
    EXPECT_EQ(shortSum, 0U);
    EXPECT_EQ(std::string_view(hexBuf, 16U), "0123456789abcdef");
}

TEST(SubtitleDownloaderTests, OpenSubtitlesScraperHashFirstFallbackQuotaAndErrorEdgeCases) {
    MockSubHttpClient http{};
    tfm::scraper::OpenSubtitlesScraper scraper{http};

    // Missing API key must return InvalidConfig.
    tfm::scraper::SubtitleQuery q{};
    q.title = "Breaking Bad";
    q.seasonNumber = 2U;
    q.episodeNumber = 9U;
    q.movieHash = "0123456789abcdef";
    std::vector<tfm::scraper::SubtitleResult> subs{};
    EXPECT_EQ(scraper.searchByQuery(q, subs), tfm::scraper::ScraperError::InvalidConfig);

    tfm::scraper::ScraperConfig cfg{};
    cfg.apiKey = tfm::scraper::ApiKey{"secret-test-key"};
    cfg.baseUrl = "https://mock.osub.local/api/v1";
    scraper.configure(cfg);

    // HashOnly with invalid hash length returns InvalidConfig.
    tfm::scraper::SubtitleQuery badHashQ{q};
    badHashQ.searchMode = tfm::scraper::SubtitleSearchMode::HashOnly;
    badHashQ.movieHash = "short";
    EXPECT_EQ(scraper.searchByQuery(badHashQ, subs), tfm::scraper::ScraperError::InvalidConfig);

    // HashThenName: hash search returns empty data -> falls back to name + S/E search.
    http.getFixtures["https://mock.osub.local/api/v1/subtitles?"
                     "moviehash=0123456789abcdef&languages=en&hearing_impaired=include"] =
        tfm::scraper::HttpResponse{"{\"data\":[]}", 0U, 200U};
    http.getFixtures["https://mock.osub.local/api/v1/subtitles?"
                     "query=Breaking%20Bad&season_number=2&episode_number=9&languages=en&hearing_impaired=include"] =
        tfm::scraper::HttpResponse{
            "{\"data\":[{\"attributes\":{"
            "\"language\":\"en\",\"release\":\"Breaking.Bad.S02E09.1080p\","
            "\"download_count\":4200,\"fps\":23.976,\"ratings\":9.5,"
            "\"moviehash_match\":false,\"hearing_impaired\":true,"
            "\"ai_translated\":false,\"from_trusted\":true,"
            "\"files\":[{\"file_id\":98765,\"file_name\":\"bb_s02e09.srt\"}]}}]}",
            0U, 200U};

    ASSERT_EQ(scraper.searchByQuery(q, subs), tfm::scraper::ScraperError::Ok);
    EXPECT_TRUE(http.sawApiKeyHeader);
    EXPECT_TRUE(http.sawUserAgentHeader);
    ASSERT_EQ(subs.size(), 1U);
    EXPECT_EQ(subs[0U].fileId, 98765U);
    EXPECT_EQ(subs[0U].downloadCount, 4200U);
    EXPECT_TRUE(subs[0U].hearingImpaired);
    EXPECT_TRUE(subs[0U].trustedUploader);
    EXPECT_EQ(subs[0U].format, "srt");

    // Download via POST /download -> GET signed URL + quota parsing.
    http.postFixtures["https://mock.osub.local/api/v1/download"] =
        tfm::scraper::HttpResponse{
            "{\"link\":\"https://cdn.osub.local/sub/98765.srt\","
            "\"remaining\":19,\"reset_time_utc\":\"2026-12-11T00:00:00Z\"}",
            0U, 200U};
    http.getFixtures["https://cdn.osub.local/sub/98765.srt"] =
        tfm::scraper::HttpResponse{"1\n00:00:01,000 --> 00:00:03,000\nHello world\n", 0U, 200U};

    std::string payload{};
    tfm::scraper::SubtitleQuotaInfo quota{};
    ASSERT_EQ(scraper.downloadSubtitle(subs[0U], payload, &quota), tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(quota.remaining, 19U);
    EXPECT_EQ(quota.resetTimeUtc, "2026-12-11T00:00:00Z");
    EXPECT_NE(payload.find("Hello world"), std::string::npos);

    // Security edge: non-HTTP link and NUL byte in subtitle payload must be rejected.
    tfm::scraper::SubtitleResult evilLink{subs[0U]};
    evilLink.downloadUrl = "file:///etc/passwd";
    EXPECT_EQ(scraper.downloadSubtitle(evilLink, payload), tfm::scraper::ScraperError::ParseError);

    http.getFixtures["https://cdn.osub.local/sub/nul.srt"] =
        tfm::scraper::HttpResponse{std::string{"abc\0def", 7U}, 0U, 200U};
    tfm::scraper::SubtitleResult nulSub{subs[0U]};
    nulSub.downloadUrl = "https://cdn.osub.local/sub/nul.srt";
    EXPECT_EQ(scraper.downloadSubtitle(nulSub, payload), tfm::scraper::ScraperError::ParseError);

    // Error status mapping: 401 -> Unauthorized, 429 -> RateLimited.
    http.getFixtures["https://mock.osub.local/api/v1/subtitles?"
                     "query=RateTest&languages=en&hearing_impaired=include"] =
        tfm::scraper::HttpResponse{"{}", 30U, 429U};
    tfm::scraper::SubtitleQuery rateQ{};
    rateQ.title = "RateTest";
    rateQ.searchMode = tfm::scraper::SubtitleSearchMode::NameOnly;
    EXPECT_EQ(scraper.searchByQuery(rateQ, subs), tfm::scraper::ScraperError::RateLimited);
}

TEST(SubtitleDownloaderTests, FilenameParsingRankingCollisionAndTraversalEdgeCases) {
    // Zero-regex filename parsing for TV SxxExx, NxNN, and Movie (Year) / .Year.
    const auto tv1{tfm::scraper::SubtitleDownloader::parseQueryFromPath(
        "/tv/Breaking.Bad.S02E09.1080p.BluRay.mkv")};
    EXPECT_EQ(tv1.title, "Breaking Bad");
    EXPECT_EQ(tv1.seasonNumber, 2U);
    EXPECT_EQ(tv1.episodeNumber, 9U);

    const auto tv2{tfm::scraper::SubtitleDownloader::parseQueryFromPath(
        "/tv/The.Wire.1x04.HDTV.avi")};
    EXPECT_EQ(tv2.title, "The Wire");
    EXPECT_EQ(tv2.seasonNumber, 1U);
    EXPECT_EQ(tv2.episodeNumber, 4U);

    const auto mv1{tfm::scraper::SubtitleDownloader::parseQueryFromPath(
        "/movies/Dune (2021) 2160p HDR.mkv")};
    EXPECT_EQ(mv1.title, "Dune");
    ASSERT_TRUE(mv1.year.has_value());
    EXPECT_EQ(mv1.year->value(), 2021U);

    // Candidate ranking: hashMatched > human > trusted > downloadCount.
    tfm::scraper::SubtitleResult aiSub{};
    aiSub.releaseName = "AI.Sub";
    aiSub.aiTranslated = true;
    aiSub.downloadCount = 99999U;

    tfm::scraper::SubtitleResult humanSub{};
    humanSub.releaseName = "Human.Sub";
    humanSub.trustedUploader = true;
    humanSub.downloadCount = 500U;

    tfm::scraper::SubtitleResult hashSub{};
    hashSub.releaseName = "Hash.Sub";
    hashSub.hashMatched = true;
    hashSub.downloadCount = 10U;

    std::vector<tfm::scraper::SubtitleResult> list{aiSub, humanSub, hashSub};
    tfm::scraper::SubtitleDownloader::rankCandidates(list);
    EXPECT_EQ(list[0U].releaseName, "Hash.Sub");
    EXPECT_EQ(list[1U].releaseName, "Human.Sub");
    EXPECT_EQ(list[2U].releaseName, "AI.Sub");

    // Path traversal sanitization in format/lang + HI suffix + collision policies.
    tfm::scraper::SubtitleResult dirty{};
    dirty.language = *tfm::scraper::LanguageCode::create("el");
    dirty.format = "../../srt";
    dirty.hearingImpaired = true;
    EXPECT_EQ(tfm::scraper::SubtitleDownloader::buildSidecarPath(
                  "/movies/Dune.mkv", dirty, tfm::scraper::HiSuffixPolicy::OmitHi),
              "/movies/Dune.el.srt");
    EXPECT_EQ(tfm::scraper::SubtitleDownloader::buildSidecarPath(
                  "/movies/Dune.mkv", dirty, tfm::scraper::HiSuffixPolicy::AppendHi),
              "/movies/Dune.el.hi.srt");

    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies"), tfm::file::FileError::Ok);
    std::string savedPath{};
    ASSERT_EQ(tfm::scraper::SubtitleDownloader::saveSidecar(
                  fs, "/movies/Dune.mkv", dirty, "1\n00:00:01,000 --> 00:00:02,000\nHi\n",
                  tfm::scraper::SubtitleCollisionPolicy::SkipExisting,
                  tfm::scraper::HiSuffixPolicy::OmitHi, savedPath),
              tfm::file::FileError::Ok);
    EXPECT_EQ(savedPath, "/movies/Dune.el.srt");

    // Second save with SkipExisting returns AlreadyExists; AppendIndex writes .1.srt.
    EXPECT_EQ(tfm::scraper::SubtitleDownloader::saveSidecar(
                  fs, "/movies/Dune.mkv", dirty, "v2",
                  tfm::scraper::SubtitleCollisionPolicy::SkipExisting,
                  tfm::scraper::HiSuffixPolicy::OmitHi, savedPath),
              tfm::file::FileError::AlreadyExists);
    ASSERT_EQ(tfm::scraper::SubtitleDownloader::saveSidecar(
                  fs, "/movies/Dune.mkv", dirty, "v2",
                  tfm::scraper::SubtitleCollisionPolicy::AppendIndex,
                  tfm::scraper::HiSuffixPolicy::OmitHi, savedPath),
              tfm::file::FileError::Ok);
    EXPECT_EQ(savedPath, "/movies/Dune.el.1.srt");

    // NUL byte in payload or empty payload must be rejected.
    EXPECT_EQ(tfm::scraper::SubtitleDownloader::saveSidecar(
                  fs, "/movies/Dune.mkv", dirty, "",
                  tfm::scraper::SubtitleCollisionPolicy::Overwrite,
                  tfm::scraper::HiSuffixPolicy::OmitHi, savedPath),
              tfm::file::FileError::InvalidPath);

    // Zero-heap mode/HI slug parsing MC/DC.
    tfm::scraper::SubtitleSearchMode mode{};
    tfm::scraper::HearingImpairedPolicy hi{};
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(tfm::scraper::SubtitleDownloader::parseSearchMode("hash", mode));
        EXPECT_FALSE(tfm::scraper::SubtitleDownloader::parseSearchMode("bad", mode));
        EXPECT_TRUE(tfm::scraper::SubtitleDownloader::parseHiPolicy("only", hi));
        EXPECT_FALSE(tfm::scraper::SubtitleDownloader::parseHiPolicy("bad", hi));
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    EXPECT_EQ(mode, tfm::scraper::SubtitleSearchMode::HashOnly);
    EXPECT_EQ(hi, tfm::scraper::HearingImpairedPolicy::Only);
}

} // namespace
