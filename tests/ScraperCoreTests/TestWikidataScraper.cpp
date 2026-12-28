/// @file TestWikidataScraper.cpp
/// @brief Offline unit, MC/DC, and fault-injection tests for WikidataScraper.

#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "IHttpClient.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "WikidataScraper.h"

namespace {

class StubHttpClient final : public tfm::scraper::IHttpClient {
public:
    void addRoute(std::string urlSubstr, std::uint16_t status, std::string body, bool ok = true) {
        entries_.push_back({std::move(urlSubstr), status, std::move(body), ok});
    }

    bool get(const tfm::scraper::HttpRequest& req,
             tfm::scraper::HttpResponse& outResp) override {
        for (const Entry& e : entries_) {
            if (req.url.find(e.substr) != std::string::npos) {
                outResp.statusCode = e.status;
                outResp.body = e.body;
                return e.ok;
            }
        }
        outResp.statusCode = 404U;
        outResp.body = "{}";
        return true;
    }

private:
    struct Entry final {
        std::string substr{};
        std::uint16_t status{200U};
        std::string body{};
        bool ok{true};
    };

    std::vector<Entry> entries_{};
};

TEST(WikidataScraperTests, ValidatesQidsWithoutRegex) {
    EXPECT_TRUE(tfm::scraper::WikidataScraper::isValidQid("Q83495"));
    EXPECT_TRUE(tfm::scraper::WikidataScraper::isValidQid("q42"));
    EXPECT_FALSE(tfm::scraper::WikidataScraper::isValidQid(""));
    EXPECT_FALSE(tfm::scraper::WikidataScraper::isValidQid("Q"));
    EXPECT_FALSE(tfm::scraper::WikidataScraper::isValidQid("P345"));
    EXPECT_FALSE(tfm::scraper::WikidataScraper::isValidQid("Q83495&evil=1"));
    EXPECT_FALSE(tfm::scraper::WikidataScraper::isValidQid("Q12345678901234"));
}

TEST(WikidataScraperTests, SearchesAndFetchesMovieWithCrossIdsAndBatchedLabels) {
    StubHttpClient http{};
    tfm::scraper::ResponseCache cache{32U};
    tfm::scraper::WikidataScraper wd{http, nullptr, &cache};

    http.addRoute("action=wbsearchentities", 200U,
                  R"({"search":[{"id":"Q83495","label":"The Matrix","description":"1999 science fiction film"}]})");
    http.addRoute(
        "ids=Q83495", 200U,
        R"({"entities":{"Q83495":{)"
        R"("labels":{"en":{"value":"The Matrix"}},)"
        R"("descriptions":{"en":{"value":"1999 science fiction action film"}},)"
        R"("claims":{)"
        R"("P1476":[{"mainsnak":{"datavalue":{"value":{"text":"The Matrix","language":"en"}}}}],)"
        R"("P577":[{"mainsnak":{"datavalue":{"value":{"time":"+1999-03-31T00:00:00Z"}}}}],)"
        R"("P2047":[{"mainsnak":{"datavalue":{"value":{"amount":"+136","unit":"http://www.wikidata.org/entity/Q7727"}}}}],)"
        R"("P345":[{"mainsnak":{"datavalue":{"value":"tt0133093"}}}],)"
        R"("P4947":[{"mainsnak":{"datavalue":{"value":"603"}}}],)"
        R"("P3383":[{"mainsnak":{"datavalue":{"value":"Matrix_poster.jpg"}}}],)"
        R"("P57":[{"mainsnak":{"datavalue":{"value":{"id":"Q195719"}}}}],)"
        R"("P136":[{"mainsnak":{"datavalue":{"value":{"id":"Q471839"}}}}])"
        R"(}}}})");
    http.addRoute(
        "props=labels&format=json", 200U,
        R"({"entities":{)"
        R"("Q195719":{"labels":{"en":{"value":"Lana Wachowski"}}},)"
        R"("Q471839":{"labels":{"en":{"value":"science fiction film"}}})"
        R"(}})");

    tfm::scraper::ScraperQuery q{};
    q.title = "The Matrix";
    q.year = tfm::media::ReleaseYear::create(1999U);
    q.mediaKind = tfm::scraper::ScraperMediaKind::Movie;

    std::vector<tfm::scraper::SearchResult> results{};
    ASSERT_EQ(wd.search(q, results), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0U].title, "The Matrix");
    EXPECT_EQ(results[0U].externalId.id, "Q83495");
    ASSERT_TRUE(results[0U].year.has_value());
    EXPECT_EQ(results[0U].year->value(), 1999U);

    tfm::media::Movie movie{};
    ASSERT_EQ(wd.fetchMovie(results[0U].externalId, tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), movie),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(movie.title, "The Matrix");
    EXPECT_EQ(movie.originalTitle, "The Matrix");
    ASSERT_TRUE(movie.year.has_value());
    EXPECT_EQ(movie.year->value(), 1999U);
    ASSERT_TRUE(movie.runtime.has_value());
    EXPECT_EQ(movie.runtime->value(), 8160U);
    ASSERT_EQ(movie.directors.size(), 1U);
    EXPECT_EQ(movie.directors[0U], "Lana Wachowski");
    ASSERT_EQ(movie.genres.size(), 1U);
    EXPECT_EQ(movie.genres[0U], "science fiction film");
    ASSERT_EQ(movie.artwork.size(), 1U);
    EXPECT_NE(movie.artwork[0U].urlOrPath.find("Special:FilePath/Matrix_poster.jpg"),
              std::string::npos);
    EXPECT_GE(movie.externalIds.size(), 3U);

    // Invalid Q-ID must be rejected before making any HTTP call.
    tfm::media::Movie bad{};
    EXPECT_EQ(wd.fetchMovie({"../bad", tfm::media::ExternalProvider::Custom, false},
                            tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), bad),
              tfm::scraper::ScraperError::NotFound);
}

TEST(WikidataScraperTests, FetchesTvShowAndMusicEntitiesAndHandlesRateLimit) {
    StubHttpClient http{};
    tfm::scraper::WikidataScraper wd{http};

    http.addRoute(
        "ids=Q1079", 200U,
        R"({"entities":{"Q1079":{)"
        R"("labels":{"en":{"value":"Breaking Bad"}},)"
        R"("descriptions":{"en":{"value":"American crime drama television series"}},)"
        R"("claims":{)"
        R"("P580":[{"mainsnak":{"datavalue":{"value":{"time":"+2008-01-20T00:00:00Z"}}}}],)"
        R"("P4835":[{"mainsnak":{"datavalue":{"value":"81189"}}}],)"
        R"("P4983":[{"mainsnak":{"datavalue":{"value":"1396"}}}]})"
        R"(}}})");
    http.addRoute(
        "ids=Q190377", 200U,
        R"({"entities":{"Q190377":{)"
        R"("labels":{"en":{"value":"The Wall"}},)"
        R"("descriptions":{"en":{"value":"1979 studio album by Pink Floyd"}},)"
        R"("claims":{)"
        R"("P577":[{"mainsnak":{"datavalue":{"value":{"time":"+1979-11-30T00:00:00Z"}}}}],)"
        R"("P436":[{"mainsnak":{"datavalue":{"value":"mb-rg-1"}}}],)"
        R"("P1954":[{"mainsnak":{"datavalue":{"value":"11329"}}}],)"
        R"("P175":[{"mainsnak":{"datavalue":{"value":{"id":"Q2306"}}}}]})"
        R"(}}})");
    http.addRoute(
        "props=labels&format=json", 200U,
        R"({"entities":{"Q2306":{"labels":{"en":{"value":"Pink Floyd"}}}}})");

    tfm::media::TvShow show{};
    ASSERT_EQ(wd.fetchTvShow({"Q1079", tfm::media::ExternalProvider::Custom, false},
                             tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), show),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(show.title, "Breaking Bad");
    ASSERT_TRUE(show.year.has_value());
    EXPECT_EQ(show.year->value(), 2008U);
    EXPECT_GE(show.externalIds.size(), 3U);

    tfm::media::Album album{};
    ASSERT_EQ(wd.fetchAlbum({"wikidata:Q190377", tfm::media::ExternalProvider::Custom, false},
                            tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), album),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(album.title, "The Wall");
    EXPECT_EQ(album.artistName, "Pink Floyd");
    ASSERT_TRUE(album.year.has_value());
    EXPECT_EQ(album.year->value(), 1979U);

    // HTTP 429 must map to ScraperError::RateLimited.
    StubHttpClient http429{};
    http429.addRoute("action=wbsearchentities", 429U, "{}");
    tfm::scraper::WikidataScraper wd429{http429};
    tfm::scraper::ScraperQuery q{};
    q.title = "Dune";
    std::vector<tfm::scraper::SearchResult> res{};
    EXPECT_EQ(wd429.search(q, res), tfm::scraper::ScraperError::RateLimited);
}

} // namespace
