/// @file TestMetaScraper.cpp
/// @brief Universal MetaScraper field-merging and partial-degradation tests.

#include <cstdint>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "FanartScraper.h"
#include "IHttpClient.h"
#include "ImdbScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MetaScraper.h"
#include "RottenTomatoesScraper.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "TmdbScraper.h"

namespace {

class MetaStubHttp final : public tfm::scraper::IHttpClient {
public:
    void add(std::string substr, std::uint16_t status, std::string body) {
        routes_.push_back({std::move(substr), status, std::move(body)});
    }

    bool get(const tfm::scraper::HttpRequest& req,
             tfm::scraper::HttpResponse& outResp) override {
        for (const Route& r : routes_) {
            if (req.url.find(r.substr) != std::string::npos) {
                outResp.statusCode = r.status;
                outResp.body = r.body;
                return true;
            }
        }
        outResp.statusCode = 404U;
        return true;
    }

private:
    struct Route final {
        std::string substr{};
        std::uint16_t status{200U};
        std::string body{};
    };

    std::vector<Route> routes_{};
};

TEST(MetaScraperTests, MergesFieldsRatingsAndArtworkWithGracefulDegradation) {
    MetaStubHttp http{};
    http.add("/movie/603?", 200U,
             R"({"title":"The Matrix","release_date":"1999-03-31","overview":"TMDb plot.","vote_average":8.2,"vote_count":25000,"imdb_id":"tt0133093"})");
    http.add("/title/tt0133093/", 200U,
             R"(<html><script type="application/ld+json">{"name":"The Matrix","aggregateRating":{"ratingValue":8.7,"ratingCount":2000000},"actor":[{"name":"Keanu Reeves"}]}</script></html>)");
    // Simulate Rotten Tomatoes returning HTTP 429 (degraded provider).
    http.add("/m/the_matrix", 429U, "");
    http.add("fanart.tv/v3/movies/603", 200U,
             R"({"hdmovielogo":[{"url":"https://fanart.test/matrix-logo.png"}]})");

    tfm::scraper::ScraperConfig cfg{};
    cfg.apiKey = tfm::scraper::ApiKey{"key"};

    auto tmdb{std::make_shared<tfm::scraper::TmdbScraper>(http)};
    tmdb->configure(cfg);
    auto imdb{std::make_shared<tfm::scraper::ImdbScraper>(http)};
    auto rt{std::make_shared<tfm::scraper::RottenTomatoesScraper>(http)};
    auto fanart{std::make_shared<tfm::scraper::FanartScraper>(http)};
    fanart->configure(cfg);

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(tmdb));
    ASSERT_TRUE(reg.registerProvider(imdb));
    ASSERT_TRUE(reg.registerProvider(rt));
    ASSERT_TRUE(reg.registerProvider(fanart));

    tfm::scraper::MetaPolicy policy{};
    policy.coreOrder = {"tmdb", "imdb"};
    policy.ratingOrder = {"imdb", "rottentomatoes", "tmdb"};
    policy.artworkOrder = {"fanart"};

    const tfm::scraper::MetaScraper meta{reg, policy};
    const std::map<std::string, tfm::media::ExternalId, std::less<>> ids{
        {"tmdb", {"603", tfm::media::ExternalProvider::Tmdb, true}},
        {"imdb", {"tt0133093", tfm::media::ExternalProvider::Imdb, false}},
        {"rottentomatoes", {"the_matrix", tfm::media::ExternalProvider::Custom, false}},
        {"fanart", {"603", tfm::media::ExternalProvider::Tmdb, false}}
    };

    tfm::media::Movie merged{};
    ASSERT_EQ(meta.fetchMovie(ids, tfm::scraper::LanguageCode::english(), merged),
              tfm::scraper::ScraperError::Ok);

    // Core from TMDb + cast filled from IMDb + ratings from IMDb & TMDb (RT 429 degraded gracefully) + artwork from Fanart.
    EXPECT_EQ(merged.title, "The Matrix");
    EXPECT_EQ(merged.plot, "TMDb plot.");
    ASSERT_EQ(merged.cast.size(), 1U);
    EXPECT_EQ(merged.cast[0].name, "Keanu Reeves");
    EXPECT_EQ(merged.ratings.size(), 2U);
    EXPECT_EQ(merged.ratings[0].source, "imdb");
    EXPECT_EQ(merged.ratings[1].source, "tmdb");
    ASSERT_EQ(merged.artwork.size(), 1U);
    EXPECT_EQ(merged.artwork[0].kind, tfm::media::ArtworkKind::ClearLogo);
}

TEST(MetaScraperTests, ReturnsErrorWhenAllConfiguredProvidersFail) {
    MetaStubHttp http{};
    http.add("/movie/603?", 429U, "");
    http.add("/title/tt0133093/", 500U, "");

    tfm::scraper::ScraperConfig cfg{};
    cfg.apiKey = tfm::scraper::ApiKey{"key"};
    auto tmdb{std::make_shared<tfm::scraper::TmdbScraper>(http)};
    tmdb->configure(cfg);
    auto imdb{std::make_shared<tfm::scraper::ImdbScraper>(http)};

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(tmdb));
    ASSERT_TRUE(reg.registerProvider(imdb));

    tfm::scraper::MetaPolicy policy{};
    policy.coreOrder = {"tmdb", "imdb"};
    const tfm::scraper::MetaScraper meta{reg, policy};

    const std::map<std::string, tfm::media::ExternalId, std::less<>> ids{
        {"tmdb", {"603", tfm::media::ExternalProvider::Tmdb, true}},
        {"imdb", {"tt0133093", tfm::media::ExternalProvider::Imdb, false}}
    };

    tfm::media::Movie out{};
    EXPECT_NE(meta.fetchMovie(ids, tfm::scraper::LanguageCode::english(), out),
              tfm::scraper::ScraperError::Ok);
}

} // namespace
