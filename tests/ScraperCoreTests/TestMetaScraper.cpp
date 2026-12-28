/// @file TestMetaScraper.cpp
/// @brief Universal MetaScraper field-merging and partial-degradation tests.

#include <cstdint>

#include <map>
#include <memory>
#include <string>
#include <string_view>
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

TEST(MetaScraperTests, FetchesAndMergesTvShowWithEpisodesRatingsAndPartialFailure) {
    class StubTvProvider final : public tfm::scraper::IMetadataScraper {
    public:
        StubTvProvider(std::string slug, tfm::scraper::ScraperError err, tfm::media::TvShow payload)
            : id_{*tfm::scraper::ScraperId::create(slug)}, err_{err}, payload_{std::move(payload)} {}

        const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
        std::string_view displayName() const noexcept override { return id_.view(); }
        tfm::scraper::ScraperCaps capabilities() const noexcept override {
            return tfm::scraper::ScraperCaps{};
        }
        [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> configSchema() const override { return {}; }
        void configure(const tfm::scraper::ScraperConfig&) override {}
        tfm::scraper::ScraperError search(const tfm::scraper::ScraperQuery&,
                                          std::vector<tfm::scraper::SearchResult>&) override {
            return tfm::scraper::ScraperError::NotFound;
        }
        tfm::scraper::ScraperError fetchMovie(const tfm::media::ExternalId&,
                                              const tfm::scraper::ScrapeOptions&,
                                              tfm::media::Movie&) override {
            return tfm::scraper::ScraperError::NotFound;
        }
        tfm::scraper::ScraperError fetchTvShow(const tfm::media::ExternalId&,
                                               const tfm::scraper::ScrapeOptions&,
                                               tfm::media::TvShow& outShow) override {
            ++calls;
            if (err_ != tfm::scraper::ScraperError::Ok) {
                return err_;
            }
            outShow = payload_;
            return tfm::scraper::ScraperError::Ok;
        }

        int calls{0};

    private:
        tfm::scraper::ScraperId id_;
        tfm::scraper::ScraperError err_;
        tfm::media::TvShow payload_;
    };

    tfm::media::TvShow p1{};
    p1.title = "Andor";
    p1.year = tfm::media::ReleaseYear::create(2022U);
    p1.ratings.push_back({"tvdb", 100U, tfm::media::RatingScore::create(8.4F), true});
    tfm::media::Season s1a{};
    s1a.seasonNumber = 1U;
    tfm::media::Episode e1a{};
    e1a.seasonNumber = 1U;
    e1a.episodeNumber = 1U;
    e1a.title = "Kassa";
    s1a.episodes = {e1a};
    p1.seasons = {s1a};

    tfm::media::TvShow p2{};
    p2.title = "Andor Alt";
    p2.plot = "Secondary plot.";
    p2.ratings.push_back({"tmdb", 200U, tfm::media::RatingScore::create(8.2F), false});
    p2.ratings.push_back({"tvdb", 99U, tfm::media::RatingScore::create(1.0F), false}); // duplicate source
    tfm::media::Season s1b{};
    s1b.seasonNumber = 1U;
    tfm::media::Episode e1b{};
    e1b.seasonNumber = 1U;
    e1b.episodeNumber = 1U;
    e1b.title = "Kassa Alt";
    e1b.plot = "Episode 1 plot.";
    e1b.aired = "2022-09-21";
    tfm::media::Episode e2b{};
    e2b.seasonNumber = 1U;
    e2b.episodeNumber = 2U;
    e2b.title = "That Would Be Me";
    s1b.episodes = {e1b, e2b};
    p2.seasons = {s1b};

    auto provA{std::make_shared<StubTvProvider>("tvdb", tfm::scraper::ScraperError::Ok, p1)};
    auto provB{std::make_shared<StubTvProvider>("tmdb", tfm::scraper::ScraperError::Ok, p2)};
    auto provFail{std::make_shared<StubTvProvider>("bad", tfm::scraper::ScraperError::RateLimited,
                                                   tfm::media::TvShow{})};

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(provA));
    ASSERT_TRUE(reg.registerProvider(provB));
    ASSERT_TRUE(reg.registerProvider(provFail));

    tfm::scraper::MetaPolicy policy{};
    policy.coreOrder = {"bad", "tvdb", "tmdb"};
    policy.ratingOrder = {"tvdb", "tmdb"};
    const tfm::scraper::MetaScraper meta{reg, policy};

    const std::map<std::string, tfm::media::ExternalId, std::less<>> ids{
        {"bad", {"1", tfm::media::ExternalProvider::Custom, false}},
        {"tvdb", {"393189", tfm::media::ExternalProvider::Tvdb, true}},
        {"tmdb", {"83867", tfm::media::ExternalProvider::Tmdb, false}}
    };

    tfm::media::TvShow merged{};
    ASSERT_EQ(meta.fetchTvShow(ids, tfm::scraper::LanguageCode::english(), merged),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(merged.title, "Andor");
    EXPECT_EQ(merged.plot, "Secondary plot.");
    ASSERT_EQ(merged.ratings.size(), 2U);
    EXPECT_EQ(merged.ratings[0U].source, "tvdb");
    EXPECT_EQ(merged.ratings[1U].source, "tmdb");
    ASSERT_EQ(merged.seasons.size(), 1U);
    ASSERT_EQ(merged.seasons[0U].episodes.size(), 2U);
    EXPECT_EQ(merged.seasons[0U].episodes[0U].title, "Kassa");
    EXPECT_EQ(merged.seasons[0U].episodes[0U].plot, "Episode 1 plot.");
    EXPECT_EQ(merged.seasons[0U].episodes[0U].aired, "2022-09-21");
    EXPECT_EQ(merged.seasons[0U].episodes[1U].title, "That Would Be Me");
    // Cached per call: each provider queried only once despite appearing in both coreOrder & ratingOrder.
    EXPECT_EQ(provA->calls, 1);
    EXPECT_EQ(provB->calls, 1);

    // All-fail returns last error cleanly.
    tfm::scraper::MetaPolicy failOnly{};
    failOnly.coreOrder = {"bad"};
    const tfm::scraper::MetaScraper failMeta{reg, failOnly};
    tfm::media::TvShow failOut{};
    EXPECT_EQ(failMeta.fetchTvShow(ids, tfm::scraper::LanguageCode::english(), failOut),
              tfm::scraper::ScraperError::RateLimited);
}

TEST(MetaScraperTests, PerFieldRoutingFetchesEachProviderOnceAndFallsBack) {
    class CountingMovieProvider final : public tfm::scraper::IMetadataScraper {
    public:
        CountingMovieProvider(std::string slug, tfm::scraper::ScraperError err,
                              tfm::media::Movie payload)
            : id_{*tfm::scraper::ScraperId::create(slug)}
            , err_{err}
            , payload_{std::move(payload)} {}

        const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
        std::string_view displayName() const noexcept override { return id_.view(); }
        tfm::scraper::ScraperCaps capabilities() const noexcept override {
            tfm::scraper::ScraperCaps c{};
            c.metadata = true;
            return c;
        }
        [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> configSchema() const override {
            return {};
        }
        void configure(const tfm::scraper::ScraperConfig&) override {}
        tfm::scraper::ScraperError search(const tfm::scraper::ScraperQuery&,
                                          std::vector<tfm::scraper::SearchResult>&) override {
            return tfm::scraper::ScraperError::NotFound;
        }
        tfm::scraper::ScraperError fetchMovie(const tfm::media::ExternalId&,
                                              const tfm::scraper::ScrapeOptions&,
                                              tfm::media::Movie& outMovie) override {
            ++calls;
            if (err_ != tfm::scraper::ScraperError::Ok) {
                return err_;
            }
            outMovie = payload_;
            return tfm::scraper::ScraperError::Ok;
        }
        tfm::scraper::ScraperError fetchTvShow(const tfm::media::ExternalId&,
                                               const tfm::scraper::ScrapeOptions&,
                                               tfm::media::TvShow&) override {
            return tfm::scraper::ScraperError::NotFound;
        }

        int calls{0};

    private:
        tfm::scraper::ScraperId id_;
        tfm::scraper::ScraperError err_;
        tfm::media::Movie payload_;
    };

    tfm::media::Movie tmdbMov{};
    tmdbMov.title = "TMDb Title";
    tmdbMov.plot = "TMDb Plot";
    tmdbMov.certification = "PG-13";
    tmdbMov.tagline = "TMDb Tagline";

    tfm::media::Movie imdbMov{};
    imdbMov.title = "IMDb Title";
    imdbMov.plot = "IMDb Plot";
    imdbMov.certification = "R";

    auto tmdb{std::make_shared<CountingMovieProvider>(
        "tmdb", tfm::scraper::ScraperError::Ok, tmdbMov)};
    auto imdb{std::make_shared<CountingMovieProvider>(
        "imdb", tfm::scraper::ScraperError::Ok, imdbMov)};
    auto down{std::make_shared<CountingMovieProvider>(
        "omdb", tfm::scraper::ScraperError::RateLimited, tfm::media::Movie{})};

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(tmdb));
    ASSERT_TRUE(reg.registerProvider(imdb));
    ASSERT_TRUE(reg.registerProvider(down));

    tfm::scraper::MetaPolicy pol{};
    pol.coreOrder = {"tmdb", "imdb"};
    pol.fieldOrder["plot"] = {"omdb", "imdb"};
    pol.fieldOrder["certification"] = {"omdb", "imdb"};
    pol.fieldOrder["tagline"] = {"unknown", "imdb"}; // IMDb has empty tagline -> falls back to coreOrder.

    const tfm::scraper::MetaScraper meta{reg, pol};
    const std::map<std::string, tfm::media::ExternalId, std::less<>> ids{
        {"tmdb", {"1", tfm::media::ExternalProvider::Tmdb, true}},
        {"imdb", {"tt1", tfm::media::ExternalProvider::Imdb, true}},
        {"omdb", {"tt1", tfm::media::ExternalProvider::Imdb, true}},
    };

    tfm::media::Movie merged{};
    ASSERT_EQ(meta.fetchMovie(ids, tfm::scraper::LanguageCode::english(), merged),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(merged.title, "TMDb Title");
    EXPECT_EQ(merged.plot, "IMDb Plot");
    EXPECT_EQ(merged.certification, "R");
    EXPECT_EQ(merged.tagline, "TMDb Tagline");

    // Fetch-once invariant: each provider (including failing omdb) is called at most once.
    EXPECT_EQ(tmdb->calls, 1);
    EXPECT_EQ(imdb->calls, 1);
    EXPECT_EQ(down->calls, 1);
}

} // namespace
