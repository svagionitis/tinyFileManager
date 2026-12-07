/// @file TestProviders.cpp
/// @brief Offline fixture and fault-injection tests for all 8 built-in ScraperCore providers.

#include <cstdint>

#include <map>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "FanartScraper.h"
#include "IHttpClient.h"
#include "ImdbScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "NextEpisodeScraper.h"
#include "OmdbScraper.h"
#include "RottenTomatoesScraper.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "TmdbScraper.h"
#include "TraktScraper.h"
#include "TvdbScraper.h"
#include "WikipediaScraper.h"

namespace {

class StubHttpClient final : public tfm::scraper::IHttpClient {
public:
    void add(std::string urlSubstr, std::uint16_t status, std::string body, bool ok = true) {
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

TEST(ScraperProvidersTests, TmdbOmdbTvdbAndFanartParseFixtures) {
    StubHttpClient http{};
    http.add("/search/movie", 200U,
             R"({"results":[{"id":603,"title":"The Matrix","release_date":"1999-03-31","overview":"Neo wakes up.","poster_path":"/p.jpg"}]})");
    http.add("/movie/603?", 200U,
             R"({"title":"The Matrix","original_title":"The Matrix","release_date":"1999-03-31","runtime":136,"vote_average":8.2,"vote_count":25000,"imdb_id":"tt0133093","genres":[{"name":"Sci-Fi"}]})");
    http.add("omdbapi.com/?i=tt0133093", 200U,
             R"({"Response":"True","Title":"The Matrix","Year":"1999","Genre":"Action, Sci-Fi","Director":"Lana Wachowski","Plot":"A hacker learns truth.","imdbRating":"8.7","imdbVotes":"2,000,000"})");
    http.add("/series/81189/extended", 200U,
             R"({"data":{"name":"Breaking Bad","overview":"Chemistry teacher.","firstAired":"2008-01-20","status":{"name":"Ended"}}})");
    http.add("fanart.tv/v3/movies/603", 200U,
             R"({"hdmovielogo":[{"url":"https://fanart.test/logo.png"}],"movieposter":[{"url":"https://fanart.test/poster.jpg"}]})");

    tfm::scraper::ScraperConfig cfg{};
    cfg.apiKey = tfm::scraper::ApiKey{"test-key"};

    tfm::scraper::TmdbScraper tmdb{http};
    tmdb.configure(cfg);
    std::vector<tfm::scraper::SearchResult> results{};
    tfm::scraper::ScraperQuery q{};
    q.title = "The Matrix";
    q.year = tfm::media::ReleaseYear::create(1999U);
    ASSERT_EQ(tmdb.search(q, results), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0].externalId.id, "603");
    EXPECT_NEAR(results[0].score->value(), 1.0F, 0.01F);

    tfm::media::Movie movie{};
    ASSERT_EQ(tmdb.fetchMovie({"603", tfm::media::ExternalProvider::Tmdb, true},
                              tfm::scraper::LanguageCode::english(), movie),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(movie.title, "The Matrix");
    EXPECT_EQ(movie.runtime->value(), 136U);

    tfm::scraper::OmdbScraper omdb{http};
    omdb.configure(cfg);
    tfm::media::Movie omdbMovie{};
    ASSERT_EQ(omdb.fetchMovie({"tt0133093", tfm::media::ExternalProvider::Imdb, true},
                              tfm::scraper::LanguageCode::english(), omdbMovie),
              tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(omdbMovie.ratings.size(), 1U);
    EXPECT_NEAR(omdbMovie.ratings[0].score->value(), 8.7F, 0.05F);
    EXPECT_EQ(omdbMovie.ratings[0].votes, 2000000U);

    tfm::scraper::TvdbScraper tvdb{http};
    tvdb.configure(cfg);
    tfm::media::TvShow show{};
    ASSERT_EQ(tvdb.fetchTvShow({"81189", tfm::media::ExternalProvider::Tvdb, true},
                               tfm::scraper::LanguageCode::english(), show),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(show.title, "Breaking Bad");
    EXPECT_EQ(show.status, "Ended");

    tfm::scraper::FanartScraper fanart{http};
    fanart.configure(cfg);
    std::vector<tfm::media::ArtworkRef> arts{};
    ASSERT_EQ(fanart.fetchArtwork({"603", tfm::media::ExternalProvider::Tmdb, true},
                                  tfm::scraper::ScraperMediaKind::Movie,
                                  tfm::scraper::LanguageCode::english(), arts),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(arts.size(), 2U);
}

TEST(ScraperProvidersTests, ImdbRottenTomatoesTraktAndNextEpisodeParseFixtures) {
    StubHttpClient http{};
    http.add("/title/tt0133093/", 200U,
             R"(<html><script type="application/ld+json">{"name":"The Matrix","description":"Simulated reality.","datePublished":"1999-03-31","genre":["Action","Sci-Fi"],"aggregateRating":{"ratingValue":8.7,"ratingCount":2050000},"actor":[{"name":"Keanu Reeves"}]}</script></html>)");
    http.add("/m/the_matrix", 200U,
             R"(<html><script type="application/ld+json">{"name":"The Matrix","description":"Cyberpunk classic.","dateCreated":"1999-03-31","aggregateRating":{"ratingValue":83,"ratingCount":210}}</script></html>)");
    http.add("api.trakt.tv/movies/the-matrix-1999", 200U,
             R"({"title":"The Matrix","year":1999,"runtime":136,"rating":8.5,"votes":95000,"overview":"Red pill.","ids":{"slug":"the-matrix-1999","imdb":"tt0133093","tmdb":603}})");
    http.add("next-episode.net/severance", 200U,
             R"(<html><h1>Severance</h1><span id="show_status">Continuing</span><div id="summary">Office memories split.</div><span id="next_ep_title">Cold Harbor</span><span id="next_ep_date">2025-03-21</span></html>)");
    http.add("en.wikipedia.org/api/rest_v1/page/summary/The%20Matrix", 200U,
             R"({"title":"The Matrix","description":"1999 science fiction action film","extract":"The Matrix is a 1999 science fiction film.","originalimage":{"source":"https://upload.wikimedia.test/matrix.jpg"}})");

    tfm::scraper::ImdbScraper imdb{http};
    tfm::media::Movie imdbMovie{};
    ASSERT_EQ(imdb.fetchMovie({"tt0133093", tfm::media::ExternalProvider::Imdb, true},
                              tfm::scraper::LanguageCode::english(), imdbMovie),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(imdbMovie.title, "The Matrix");
    ASSERT_EQ(imdbMovie.ratings.size(), 1U);
    EXPECT_NEAR(imdbMovie.ratings[0].score->value(), 8.7F, 0.05F);
    ASSERT_EQ(imdbMovie.cast.size(), 1U);
    EXPECT_EQ(imdbMovie.cast[0].name, "Keanu Reeves");

    tfm::scraper::RottenTomatoesScraper rt{http};
    tfm::media::Movie rtMovie{};
    ASSERT_EQ(rt.fetchMovie({"the_matrix", tfm::media::ExternalProvider::Custom, false},
                            tfm::scraper::LanguageCode::english(), rtMovie),
              tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(rtMovie.ratings.size(), 1U);
    EXPECT_EQ(rtMovie.ratings[0].source, "rottentomatoes");
    EXPECT_NEAR(rtMovie.ratings[0].score->value(), 8.3F, 0.05F);

    tfm::scraper::ScraperConfig traktCfg{};
    traktCfg.apiKey = tfm::scraper::ApiKey{"trakt-client-id"};
    tfm::scraper::TraktScraper trakt{http};
    trakt.configure(traktCfg);
    tfm::media::Movie traktMovie{};
    ASSERT_EQ(trakt.fetchMovie({"the-matrix-1999", tfm::media::ExternalProvider::Trakt, true},
                               tfm::scraper::LanguageCode::english(), traktMovie),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(traktMovie.title, "The Matrix");
    EXPECT_EQ(traktMovie.externalIds.size(), 3U);

    tfm::scraper::NextEpisodeScraper nextEp{http};
    tfm::media::TvShow show{};
    ASSERT_EQ(nextEp.fetchTvShow({"severance", tfm::media::ExternalProvider::Custom, false},
                                 tfm::scraper::LanguageCode::english(), show),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(show.title, "Severance");
    EXPECT_EQ(show.status, "Continuing");
    ASSERT_EQ(show.seasons.size(), 1U);
    EXPECT_EQ(show.seasons[0].episodes[0].aired, "2025-03-21");

    tfm::scraper::WikipediaScraper wiki{http};
    tfm::media::Movie wikiMovie{};
    ASSERT_EQ(wiki.fetchMovie({"The Matrix", tfm::media::ExternalProvider::Custom, false},
                              tfm::scraper::LanguageCode::english(), wikiMovie),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(wikiMovie.title, "The Matrix");
    ASSERT_TRUE(wikiMovie.year.has_value());
    EXPECT_EQ(wikiMovie.year->value(), 1999U);
    ASSERT_EQ(wikiMovie.artwork.size(), 1U);
}

TEST(ScraperProvidersTests, FaultInjectionMapsHttpAndParseErrorsDeterministically) {
    StubHttpClient http{};
    http.add("netfail", 0U, "", false);
    http.add("ratelimit", 429U, "");
    http.add("badjson", 200U, "{truncated");

    tfm::scraper::ScraperConfig cfg{};
    cfg.apiKey = tfm::scraper::ApiKey{"k"};
    tfm::scraper::TmdbScraper tmdb{http};
    tmdb.configure(cfg);

    tfm::media::Movie m{};
    EXPECT_EQ(tmdb.fetchMovie({"netfail", tfm::media::ExternalProvider::Tmdb, true},
                              tfm::scraper::LanguageCode::english(), m),
              tfm::scraper::ScraperError::NetworkError);
    EXPECT_EQ(tmdb.fetchMovie({"ratelimit", tfm::media::ExternalProvider::Tmdb, true},
                              tfm::scraper::LanguageCode::english(), m),
              tfm::scraper::ScraperError::RateLimited);
    EXPECT_EQ(tmdb.fetchMovie({"badjson", tfm::media::ExternalProvider::Tmdb, true},
                              tfm::scraper::LanguageCode::english(), m),
              tfm::scraper::ScraperError::ParseError);
}

TEST(ScraperProvidersTests, EnforcesUnauthorizedWithoutApiKeyAndExercisesSearchPaths) {
    StubHttpClient http{};
    http.add("v3.sg.media-imdb.com/suggestion", 200U,
             R"({"d":[{"id":"tt0133093","l":"The Matrix","y":1999}]})");
    http.add("/napi/search/all", 200U,
             R"({"movies":[{"name":"The Matrix","releaseYear":"1999","vanity":"the_matrix"}]})");
    http.add("api.trakt.tv/search/movie", 200U,
             R"([{"movie":{"title":"The Matrix","year":1999,"ids":{"slug":"the-matrix-1999"}}}])");
    http.add("next-episode.net/search/", 200U,
             R"({"shows":[{"name":"Severance","slug":"severance"}]})");
    http.add("en.wikipedia.org/w/api.php", 200U,
             R"({"query":{"search":[{"title":"The Matrix","snippet":"1999 film"}]}})");

    // Unconfigured key-requiring providers must return Unauthorized.
    std::vector<tfm::scraper::SearchResult> res{};
    tfm::scraper::ScraperQuery q{};
    q.title = "The Matrix";
    q.year = tfm::media::ReleaseYear::create(1999U);

    tfm::scraper::TmdbScraper tmdbNoKey{http};
    EXPECT_EQ(tmdbNoKey.search(q, res), tfm::scraper::ScraperError::Unauthorized);
    tfm::scraper::OmdbScraper omdbNoKey{http};
    EXPECT_EQ(omdbNoKey.search(q, res), tfm::scraper::ScraperError::Unauthorized);
    tfm::scraper::TvdbScraper tvdbNoKey{http};
    EXPECT_EQ(tvdbNoKey.search(q, res), tfm::scraper::ScraperError::Unauthorized);
    tfm::scraper::TraktScraper traktNoKey{http};
    EXPECT_EQ(traktNoKey.search(q, res), tfm::scraper::ScraperError::Unauthorized);

    // Search paths across key-free and configured providers.
    tfm::scraper::ImdbScraper imdb{http};
    ASSERT_EQ(imdb.search(q, res), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(res.size(), 1U);
    EXPECT_EQ(res[0].externalId.id, "tt0133093");

    tfm::scraper::RottenTomatoesScraper rt{http};
    ASSERT_EQ(rt.search(q, res), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(res.size(), 1U);
    EXPECT_EQ(res[0].externalId.id, "the_matrix");

    tfm::scraper::ScraperConfig traktCfg{};
    traktCfg.apiKey = tfm::scraper::ApiKey{"cid"};
    traktNoKey.configure(traktCfg);
    ASSERT_EQ(traktNoKey.search(q, res), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(res.size(), 1U);

    tfm::scraper::NextEpisodeScraper nextEp{http};
    ASSERT_EQ(nextEp.search(q, res), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(res.size(), 1U);

    tfm::scraper::WikipediaScraper wiki{http};
    ASSERT_EQ(wiki.search(q, res), tfm::scraper::ScraperError::Ok);
    ASSERT_EQ(res.size(), 1U);
}

} // namespace
