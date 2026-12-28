/// @file TestAdditionalScrapers.cpp
/// @brief Offline MockHttpClient unit, edge-case, and fault-injection tests for all 9 new scrapers.
#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "AniDbScraper.h"
#include "AniListScraper.h"
#include "DeezerScraper.h"
#include "IHttpClient.h"
#include "ItunesScraper.h"
#include "MalScraper.h"
#include "MdbListScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MpdbScraper.h"
#include "OfdbScraper.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "TvMazeScraper.h"

namespace {

using tfm::media::Album;
using tfm::media::Artist;
using tfm::media::ArtworkRef;
using tfm::media::ExternalId;
using tfm::media::ExternalProvider;
using tfm::media::Movie;
using tfm::media::Song;
using tfm::media::TvShow;
using tfm::scraper::AniDbScraper;
using tfm::scraper::AniListScraper;
using tfm::scraper::ApiKey;
using tfm::scraper::DeezerScraper;
using tfm::scraper::HttpRequest;
using tfm::scraper::HttpResponse;
using tfm::scraper::IHttpClient;
using tfm::scraper::ItunesScraper;
using tfm::scraper::LanguageCode;
using tfm::scraper::MalScraper;
using tfm::scraper::MdbListScraper;
using tfm::scraper::MpdbScraper;
using tfm::scraper::OfdbScraper;
using tfm::scraper::RateLimitConfig;
using tfm::scraper::RateLimiter;
using tfm::scraper::ResponseCache;
using tfm::scraper::ScrapeOptions;
using tfm::scraper::ScraperConfig;
using tfm::scraper::ScraperError;
using tfm::scraper::ScraperMediaKind;
using tfm::scraper::ScraperQuery;
using tfm::scraper::ScraperRegistry;
using tfm::scraper::SearchResult;
using tfm::scraper::TvMazeScraper;

class StubHttp final : public IHttpClient {
public:
    struct Canned final {
        bool transportOk{true};
        std::uint16_t statusCode{200U};
        std::string body{};
    };

    void onGet(std::string urlSubstr, Canned resp) {
        getRoutes_.emplace_back(std::move(urlSubstr), std::move(resp));
    }

    void onPost(std::string bodySubstr, Canned resp) {
        postRoutes_.emplace_back(std::move(bodySubstr), std::move(resp));
    }

    bool get(const HttpRequest& req, HttpResponse& outResp) override {
        ++getCalls;
        lastHeaders = req.headers;
        lastUrl = req.url;
        for (const auto& kv : getRoutes_) {
            if (req.url.find(kv.first) != std::string::npos) {
                outResp.statusCode = kv.second.statusCode;
                outResp.body = kv.second.body;
                return kv.second.transportOk;
            }
        }
        outResp.statusCode = 404U;
        return true;
    }

    bool post(const HttpRequest& req, std::string_view body, HttpResponse& outResp) override {
        ++postCalls;
        lastHeaders = req.headers;
        lastUrl = req.url;
        for (const auto& kv : postRoutes_) {
            if (body.find(kv.first) != std::string_view::npos) {
                outResp.statusCode = kv.second.statusCode;
                outResp.body = kv.second.body;
                return kv.second.transportOk;
            }
        }
        outResp.statusCode = 404U;
        return true;
    }

    std::size_t getCalls{0U};
    std::size_t postCalls{0U};
    std::string lastUrl{};
    std::vector<std::pair<std::string, std::string>> lastHeaders{};

private:
    std::vector<std::pair<std::string, Canned>> getRoutes_{};
    std::vector<std::pair<std::string, Canned>> postRoutes_{};
};

TEST(TestAdditionalScrapers, OfdbScraperSearchFetchAndFaults) {
    StubHttp http{};
    http.onGet("/ofdbgw/search/", {true, 200U,
        "<ofdbgw><resultat><eintrag><id>154</id><titel>Matrix</titel>"
        "<titel_orig>The Matrix</titel_orig><jahr>1999</jahr>"
        "<bild>https://img.ofdb.de/154.jpg</bild></eintrag></resultat></ofdbgw>"});
    http.onGet("/ofdbgw/movie/154", {true, 200U,
        "<ofdbgw><resultat><titel>Matrix</titel><alternativ>The Matrix</alternativ>"
        "<jahr>1999</jahr><beschreibung>Neo erwacht.</beschreibung>"
        "<imdbid>0133093</imdbid><bewertung><note>8.6</note></bewertung>"
        "<genre><titel>Sci-Fi</titel><titel>Action</titel></genre>"
        "<regie><person><name>Lana Wachowski</name></person></regie>"
        "<besetzung><person><name>Keanu Reeves</name><rolle>Neo</rolle></person></besetzung>"
        "<bild>https://img.ofdb.de/154.jpg</bild></resultat></ofdbgw>"});
    http.onGet("/ofdbgw/movie/evil", {true, 200U,
        "<!DOCTYPE foo><ofdbgw><resultat><titel>Bad</titel></resultat></ofdbgw>"});

    OfdbScraper scraper{http};
    ScraperQuery q{};
    q.title = "Matrix";
    q.mediaKind = ScraperMediaKind::Movie;
    std::vector<SearchResult> results{};
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0].externalId.provider, ExternalProvider::Ofdb);
    EXPECT_EQ(results[0].externalId.id, "154");

    Movie mov{};
    ASSERT_EQ(scraper.fetchMovie(results[0].externalId, ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::Ok);
    EXPECT_EQ(mov.title, "Matrix");
    EXPECT_EQ(mov.genres.size(), 2U);
    ASSERT_EQ(mov.directors.size(), 1U);
    ASSERT_EQ(mov.cast.size(), 1U);
    EXPECT_EQ(mov.cast[0].name, "Keanu Reeves");
    ASSERT_EQ(mov.externalIds.size(), 2U);
    EXPECT_EQ(mov.externalIds[1].id, "tt0133093");

    // DTD rejected as ParseError; TV show returns NotFound.
    Movie bad{};
    EXPECT_EQ(scraper.fetchMovie({"evil", ExternalProvider::Ofdb, true}, ScrapeOptions::withLanguage(LanguageCode::english()), bad),
              ScraperError::ParseError);
    TvShow sh{};
    EXPECT_EQ(scraper.fetchTvShow({"154", ExternalProvider::Ofdb, true}, ScrapeOptions::withLanguage(LanguageCode::english()), sh),
              ScraperError::NotFound);
}

TEST(TestAdditionalScrapers, AniDbScraperSearchFetchBanAndCache) {
    StubHttp http{};
    http.onGet("/search?q=", {true, 200U,
        "<results><anime aid=\"23\"><title>Cowboy Bebop</title><year>1998</year></anime></results>"});
    http.onGet("aid=23", {true, 200U,
        "<anime id=\"23\"><titles><title type=\"main\" xml:lang=\"x-jat\">Cowboy Bebop</title>"
        "<title type=\"official\" xml:lang=\"en\">Cowboy Bebop</title></titles>"
        "<startdate>1998-04-03</startdate><description>Space bounty hunters.</description>"
        "<picture>23.jpg</picture><ratings><permanent count=\"12000\">8.9</permanent></ratings>"
        "<tags><tag><name>Sci-Fi</name></tag></tags></anime>"});
    http.onGet("aid=999", {true, 200U, "<error code=\"500\">Banned</error>"});

    ResponseCache cache{32U, 60000};
    AniDbScraper scraper{http, nullptr, &cache};

    // Missing API key -> InvalidConfig.
    ScraperQuery q{};
    q.title = "Cowboy Bebop";
    std::vector<SearchResult> results{};
    EXPECT_EQ(scraper.search(q, results), ScraperError::InvalidConfig);

    ScraperConfig cfg{};
    cfg.apiKey = ApiKey{"tfmclient"};
    scraper.configure(cfg);
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);

    TvShow show{};
    ASSERT_EQ(scraper.fetchTvShow({"23", ExternalProvider::AniDb, true}, ScrapeOptions::withLanguage(LanguageCode::english()), show),
              ScraperError::Ok);
    EXPECT_EQ(show.title, "Cowboy Bebop");
    ASSERT_EQ(show.ratings.size(), 1U);
    EXPECT_EQ(show.ratings[0].votes, 12000U);
    const std::size_t callsAfterFirst{http.getCalls};

    // Second fetch hits ResponseCache (zero extra HTTP calls).
    Movie mov{};
    ASSERT_EQ(scraper.fetchMovie({"23", ExternalProvider::AniDb, true}, ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::Ok);
    EXPECT_EQ(http.getCalls, callsAfterFirst);

    // AniDB XML <error code="500"> maps to RateLimited.
    EXPECT_EQ(scraper.fetchTvShow({"999", ExternalProvider::AniDb, true}, ScrapeOptions::withLanguage(LanguageCode::english()), show),
              ScraperError::RateLimited);
}

TEST(TestAdditionalScrapers, MalScraperOfficialAndKeylessJikanModes) {
    StubHttp http{};
    http.onGet("api.jikan.moe/v4/anime?q=", {true, 200U,
        "{\"data\":[{\"mal_id\":16498,\"title\":\"Shingeki no Kyojin\","
        "\"title_english\":\"Attack on Titan\",\"year\":2013,\"score\":8.5,\"scored_by\":2500000,"
        "\"synopsis\":\"Humanity fights Titans.\",\"genres\":[{\"name\":\"Action\"}],"
        "\"images\":{\"jpg\":{\"large_image_url\":\"https://cdn.mal/16498.jpg\"}}}]}"});
    http.onGet("api.myanimelist.net/v2/anime/16498", {true, 200U,
        "{\"id\":16498,\"title\":\"Shingeki no Kyojin\","
        "\"alternative_titles\":{\"en\":\"Attack on Titan\",\"ja\":\"Shingeki\"},"
        "\"start_date\":\"2013-04-07\",\"mean\":8.6,\"num_scoring_users\":2600000,"
        "\"status\":\"finished_airing\",\"synopsis\":\"Official MAL.\","
        "\"main_picture\":{\"large\":\"https://cdn.mal/official.jpg\"},"
        "\"genres\":[{\"name\":\"Drama\"}]}"});

    // 1. Keyless mode automatically uses Jikan v4.
    MalScraper scraper{http};
    ScraperQuery q{};
    q.title = "Attack on Titan";
    std::vector<SearchResult> results{};
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0].externalId.provider, ExternalProvider::Mal);
    EXPECT_EQ(results[0].externalId.id, "16498");

    // 2. With API key, uses official MAL v2 with X-MAL-CLIENT-ID header.
    ScraperConfig cfg{};
    cfg.apiKey = ApiKey{"mal-client-id"};
    scraper.configure(cfg);
    TvShow show{};
    ASSERT_EQ(scraper.fetchTvShow({"16498", ExternalProvider::Mal, true}, ScrapeOptions::withLanguage(LanguageCode::english()), show),
              ScraperError::Ok);
    EXPECT_EQ(show.title, "Attack on Titan");
    EXPECT_EQ(show.status, "finished_airing");
    ASSERT_FALSE(http.lastHeaders.empty());
    EXPECT_EQ(http.lastHeaders[0].first, "X-MAL-CLIENT-ID");
}

TEST(TestAdditionalScrapers, MdbListScraperNormalizesMultiSourceRatings) {
    StubHttp http{};
    http.onGet("&s=", {true, 200U,
        "{\"search\":[{\"title\":\"Dune\",\"year\":2021,\"imdbid\":\"tt1160419\",\"tmdbid\":438631}]}"});
    http.onGet("&i=tt1160419", {true, 200U,
        "{\"title\":\"Dune\",\"year\":2021,\"runtime\":155,\"description\":\"Arrakis.\","
        "\"imdbid\":\"tt1160419\",\"tmdbid\":438631,\"tvdbid\":0,\"traktid\":310838,"
        "\"poster\":\"https://img.mdb/dune.jpg\",\"genres\":[\"Sci-Fi\"],"
        "\"ratings\":["
        "{\"source\":\"imdb\",\"value\":8.0,\"votes\":800000},"
        "{\"source\":\"tomatoes\",\"value\":83,\"votes\":500},"
        "{\"source\":\"metacritic\",\"value\":74,\"votes\":68},"
        "{\"source\":\"letterboxd\",\"value\":4.0,\"votes\":1000000}"
        "]}"});
    http.onGet("&i=unauth", {true, 401U, "{}"});
    http.onGet("&i=limit", {true, 429U, "{}"});

    MdbListScraper scraper{http};
    Movie mov{};
    EXPECT_EQ(scraper.fetchMovie({"tt1160419", ExternalProvider::Imdb, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::InvalidConfig);

    ScraperConfig cfg{};
    cfg.apiKey = ApiKey{"mdb-key"};
    scraper.configure(cfg);

    ScraperQuery q{};
    q.title = "Dune";
    std::vector<SearchResult> results{};
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);

    ASSERT_EQ(scraper.fetchMovie({"tt1160419", ExternalProvider::Imdb, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::Ok);
    EXPECT_EQ(mov.title, "Dune");
    ASSERT_EQ(mov.ratings.size(), 4U);
    EXPECT_FLOAT_EQ(mov.ratings[0].score->value(), 8.0F);
    EXPECT_FLOAT_EQ(mov.ratings[1].score->value(), 8.3F);
    EXPECT_FLOAT_EQ(mov.ratings[2].score->value(), 7.4F);
    EXPECT_FLOAT_EQ(mov.ratings[3].score->value(), 8.0F);
    EXPECT_EQ(mov.externalIds.size(), 3U);

    EXPECT_EQ(scraper.fetchMovie({"unauth", ExternalProvider::Imdb, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::Unauthorized);
    EXPECT_EQ(scraper.fetchMovie({"limit", ExternalProvider::Imdb, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::RateLimited);
}

TEST(TestAdditionalScrapers, MpdbScraperMovieAndArtworkFetch) {
    StubHttp http{};
    http.onGet("/search?", {true, 200U,
        "{\"movies\":[{\"id\":77,\"title\":\"Amelie\",\"original_title\":\"Le Fabuleux Destin\","
        "\"release_date\":\"2001-04-25\",\"poster\":\"https://mpdb.tv/77p.jpg\"}]}"});
    http.onGet("/movie/77?", {true, 200U,
        "{\"title\":\"Amelie\",\"original_title\":\"Le Fabuleux Destin\",\"synopsis\":\"Montmartre.\","
        "\"release_date\":\"2001-04-25\",\"runtime\":122,\"rating\":8.3,\"imdb_id\":\"tt0211915\","
        "\"tmdb_id\":194,\"genres\":[\"Comedy\"],\"directors\":[\"Jean-Pierre Jeunet\"],"
        "\"actors\":[{\"name\":\"Audrey Tautou\",\"role\":\"Amelie\"}],"
        "\"poster\":\"https://mpdb.tv/77p.jpg\",\"fanart\":\"https://mpdb.tv/77f.jpg\"}"});

    MpdbScraper scraper{http};
    ScraperConfig cfg{};
    cfg.apiKey = ApiKey{"mpdb-key"};
    scraper.configure(cfg);

    ScraperQuery q{};
    q.title = "Amelie";
    std::vector<SearchResult> results{};
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);

    std::vector<ArtworkRef> art{};
    ASSERT_EQ(scraper.fetchArtwork({"77", ExternalProvider::Mpdb, true},
                                   ScraperMediaKind::Movie, ScrapeOptions::withLanguage(LanguageCode::english()), art),
              ScraperError::Ok);
    EXPECT_EQ(art.size(), 2U);
}

TEST(TestAdditionalScrapers, TvMazeScraperKeylessSearchCastAndImdbLookup) {
    StubHttp http{};
    http.onGet("/search/shows?q=", {true, 200U,
        "[{\"score\":0.95,\"show\":{\"id\":82,\"name\":\"Game of Thrones\","
        "\"premiered\":\"2011-04-17\",\"summary\":\"<p>Winter is <b>coming</b>.</p>\","
        "\"image\":{\"medium\":\"https://tvmaze/82.jpg\"}}}]"});
    http.onGet("/shows/82?embed=cast", {true, 200U,
        "{\"id\":82,\"name\":\"Game of Thrones\",\"status\":\"Ended\",\"premiered\":\"2011-04-17\","
        "\"summary\":\"<p>Seven Kingdoms.</p>\",\"genres\":[\"Drama\",\"Fantasy\"],"
        "\"rating\":{\"average\":8.9},\"externals\":{\"imdb\":\"tt0944947\",\"thetvdb\":121361},"
        "\"image\":{\"original\":\"https://tvmaze/82o.jpg\"},"
        "\"_embedded\":{\"cast\":[{\"person\":{\"name\":\"Peter Dinklage\"},"
        "\"character\":{\"name\":\"Tyrion\"}}]}}"});
    http.onGet("/lookup/shows?imdb=tt0944947", {true, 200U,
        "{\"id\":82,\"name\":\"Game of Thrones\",\"status\":\"Ended\"}"});

    TvMazeScraper scraper{http};
    ScraperQuery q{};
    q.title = "Game of Thrones";
    q.mediaKind = ScraperMediaKind::TvShow;
    std::vector<SearchResult> results{};
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0].overview, "Winter is coming.");

    TvShow show{};
    ASSERT_EQ(scraper.fetchTvShow({"82", ExternalProvider::TvMaze, true},
                                  ScrapeOptions::withLanguage(LanguageCode::english()), show),
              ScraperError::Ok);
    EXPECT_EQ(show.plot, "Seven Kingdoms.");
    ASSERT_EQ(show.cast.size(), 1U);
    EXPECT_EQ(show.cast[0].name, "Peter Dinklage");
    EXPECT_EQ(show.externalIds.size(), 3U);

    TvShow byImdb{};
    ASSERT_EQ(scraper.fetchTvShow({"tt0944947", ExternalProvider::Imdb, true},
                                  ScrapeOptions::withLanguage(LanguageCode::english()), byImdb),
              ScraperError::Ok);
    EXPECT_EQ(byImdb.title, "Game of Thrones");
}

TEST(TestAdditionalScrapers, AniListScraperKeylessGraphQlAndFaults) {
    StubHttp http{};
    http.onPost("Page(perPage:10)", {true, 200U,
        "{\"data\":{\"Page\":{\"media\":[{\"id\":21519,\"idMal\":32281,"
        "\"title\":{\"romaji\":\"Kimi no Na wa.\",\"english\":\"Your Name.\",\"native\":\"Kimi\"},"
        "\"startDate\":{\"year\":2016},\"description\":\"Body swap.\","
        "\"coverImage\":{\"large\":\"https://anilist/21519.jpg\"},\"averageScore\":85}]}}}"});
    http.onPost("\"id\":21519", {true, 200U,
        "{\"data\":{\"Media\":{\"id\":21519,\"idMal\":32281,"
        "\"title\":{\"romaji\":\"Kimi no Na wa.\",\"english\":\"Your Name.\",\"native\":\"Kimi\"},"
        "\"startDate\":{\"year\":2016},\"description\":\"Body swap.\",\"status\":\"FINISHED\","
        "\"averageScore\":85,\"genres\":[\"Romance\",\"Drama\"],"
        "\"coverImage\":{\"extraLarge\":\"https://anilist/21519xl.jpg\"},"
        "\"bannerImage\":\"https://anilist/21519b.jpg\"}}}"});
    http.onPost("\"id\":500", {true, 500U, ""});
    http.onPost("\"id\":777", {true, 200U, "{not valid json"});

    AniListScraper scraper{http};
    ScraperQuery q{};
    q.title = "Your Name";
    std::vector<SearchResult> results{};
    ASSERT_EQ(scraper.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0].externalId.provider, ExternalProvider::AniList);

    Movie mov{};
    ASSERT_EQ(scraper.fetchMovie({"21519", ExternalProvider::AniList, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::Ok);
    EXPECT_EQ(mov.title, "Your Name.");
    ASSERT_EQ(mov.ratings.size(), 1U);
    EXPECT_FLOAT_EQ(mov.ratings[0].score->value(), 8.5F);
    EXPECT_EQ(mov.externalIds.size(), 2U);
    EXPECT_EQ(mov.artwork.size(), 2U);

    EXPECT_EQ(scraper.fetchMovie({"500", ExternalProvider::AniList, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::NetworkError);
    EXPECT_EQ(scraper.fetchMovie({"777", ExternalProvider::AniList, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), mov),
              ScraperError::ParseError);
}

TEST(TestAdditionalScrapers, ItunesAndDeezerKeylessMultiDomainAndMusic) {
    StubHttp http{};
    http.onGet("/lookup?id=1001&entity=song", {true, 200U,
        "{\"results\":["
        "{\"wrapperType\":\"collection\",\"collectionName\":\"Random Access Memories\","
        "\"artistName\":\"Daft Punk\",\"releaseDate\":\"2013-05-17T07:00:00Z\","
        "\"primaryGenreName\":\"Electronic\",\"artworkUrl100\":\"https://is1.mzstatic.com/100x100bb.jpg\"},"
        "{\"wrapperType\":\"track\",\"trackName\":\"Give Life Back to Music\","
        "\"artistName\":\"Daft Punk\",\"trackNumber\":1,\"trackTimeMillis\":274000}"
        "]}"});
    http.onGet("/album/302127", {true, 200U,
        "{\"title\":\"Discovery\",\"release_date\":\"2001-03-07\","
        "\"artist\":{\"name\":\"Daft Punk\"},\"cover_xl\":\"https://dz/cov.jpg\","
        "\"genres\":{\"data\":[{\"name\":\"Electro\"}]},"
        "\"tracks\":{\"data\":[{\"title\":\"One More Time\",\"track_position\":1,\"duration\":320}]}}"});

    ItunesScraper itunes{http};
    Album itAlbum{};
    ASSERT_EQ(itunes.fetchAlbum({"1001", ExternalProvider::Itunes, true},
                                ScrapeOptions::withLanguage(LanguageCode::english()), itAlbum),
              ScraperError::Ok);
    EXPECT_EQ(itAlbum.title, "Random Access Memories");
    ASSERT_EQ(itAlbum.artwork.size(), 1U);
    EXPECT_NE(itAlbum.artwork[0].urlOrPath.find("1200x1200bb"), std::string::npos);
    ASSERT_EQ(itAlbum.songs.size(), 1U);
    EXPECT_EQ(itAlbum.songs[0].durationSec, 274U);

    DeezerScraper deezer{http};
    Album dzAlbum{};
    ASSERT_EQ(deezer.fetchAlbum({"302127", ExternalProvider::Deezer, true},
                                ScrapeOptions::withLanguage(LanguageCode::english()), dzAlbum),
              ScraperError::Ok);
    EXPECT_EQ(dzAlbum.title, "Discovery");
    EXPECT_EQ(dzAlbum.artistName, "Daft Punk");
    ASSERT_EQ(dzAlbum.songs.size(), 1U);
    EXPECT_EQ(dzAlbum.songs[0].title, "One More Time");
    EXPECT_EQ(dzAlbum.songs[0].durationSec, 320U);

    // Unregistered track returns HTTP 404 -> NotFound.
    Song missing{};
    EXPECT_EQ(deezer.fetchSong({"999999", ExternalProvider::Deezer, true},
                               ScrapeOptions::withLanguage(LanguageCode::english()), missing),
              ScraperError::NotFound);

    // Verify ScraperRegistry::registerBuiltins() registers all 32 built-in providers.
    ScraperRegistry reg{};
    reg.registerBuiltins(http);
    EXPECT_EQ(reg.listAll().size(), 32U);
    EXPECT_NE(reg.findById("ofdb"), nullptr);
    EXPECT_NE(reg.findById("anidb"), nullptr);
    EXPECT_NE(reg.findById("mal"), nullptr);
    EXPECT_NE(reg.findById("mdblist"), nullptr);
    EXPECT_NE(reg.findById("mpdb"), nullptr);
    EXPECT_NE(reg.findById("tvmaze"), nullptr);
    EXPECT_NE(reg.findById("anilist"), nullptr);
    EXPECT_NE(reg.findById("itunes"), nullptr);
    EXPECT_NE(reg.findById("deezer"), nullptr);
    EXPECT_NE(reg.findById("hdtrailers"), nullptr);
    EXPECT_NE(reg.findById("subdl"), nullptr);
    EXPECT_NE(reg.findById("yifysubtitles"), nullptr);
    EXPECT_NE(reg.findById("podnapisi"), nullptr);
    EXPECT_NE(reg.findById("gestdown"), nullptr);
    EXPECT_NE(reg.findById("bsplayer"), nullptr);
    EXPECT_NE(reg.findById("subsource"), nullptr);
    EXPECT_NE(reg.findById("jimaku"), nullptr);
}

} // namespace
