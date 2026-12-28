/// @file TestMusicScrapers.cpp
/// @brief Offline fixture, fault-injection, and MetaScraper tests for all 5 music/song scrapers.

#include <cstdint>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "DiscogsScraper.h"
#include "IHttpClient.h"
#include "LastFmScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MetaScraper.h"
#include "MusicBrainzScraper.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "TheAudioDbScraper.h"
#include "WikipediaScraper.h"

namespace {

class MusicStubHttp final : public tfm::scraper::IHttpClient {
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

TEST(MusicScrapersTests, ParsesWikipediaMusicBrainzDiscogsLastFmAndAudioDb) {
    MusicStubHttp http{};
    http.add("en.wikipedia.org/api/rest_v1/page/summary/Daft%20Punk", 200U,
             R"({"title":"Daft Punk","description":"French electronic music duo","extract":"Daft Punk were a French electronic music duo formed in 1993.","originalimage":{"source":"https://wiki.test/daft.jpg"}})");
    http.add("en.wikipedia.org/api/rest_v1/page/summary/One%20More%20Time", 200U,
             R"({"title":"One More Time","description":"2000 song by Daft Punk","extract":"One More Time is a song by Daft Punk."})");
    http.add("musicbrainz.org/ws/2/release/mb-disc-1", 200U,
             R"({"title":"Discovery","date":"2001-03-12","artist-credit":[{"name":"Daft Punk"}],"media":[{"tracks":[{"position":1,"title":"One More Time","length":320000},{"position":2,"title":"Aerodynamic","length":207000}]}]})");
    http.add("musicbrainz.org/ws/2/recording/mb-rec-1", 200U,
             R"({"title":"One More Time","length":320000,"artist-credit":[{"name":"Daft Punk"}],"releases":[{"title":"Discovery","date":"2001-03-12"}]})");
    http.add("api.discogs.com/releases/249504", 200U,
             R"({"title":"Discovery","year":2001,"genres":["Electronic"],"tracklist":[{"title":"One More Time"}]})");
    http.add("ws.audioscrobbler.com/2.0/?method=artist.getInfo", 200U,
             R"({"artist":{"name":"Daft Punk","bio":{"summary":"French duo."},"tags":{"tag":[{"name":"electronic"}]}}})");
    http.add("theaudiodb.com/api/v1/json/2/album.php?m=2115888", 200U,
             R"({"album":[{"strAlbum":"Discovery","strArtist":"Daft Punk","intYearReleased":"2001","strDescriptionEN":"Second studio album.","strAlbumThumb":"https://tadb.test/cover.jpg","strAlbumCDart":"https://tadb.test/cd.png"}]})");

    tfm::scraper::WikipediaScraper wiki{http};
    EXPECT_TRUE(wiki.capabilities().music);
    tfm::media::Artist wikiArtist{};
    ASSERT_EQ(wiki.fetchArtist({"Daft Punk", tfm::media::ExternalProvider::Custom, false},
                               tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), wikiArtist),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(wikiArtist.name, "Daft Punk");
    EXPECT_FALSE(wikiArtist.biography.empty());

    tfm::media::Song wikiSong{};
    ASSERT_EQ(wiki.fetchSong({"One More Time", tfm::media::ExternalProvider::Custom, false},
                             tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), wikiSong),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(wikiSong.title, "One More Time");
    ASSERT_TRUE(wikiSong.year.has_value());
    EXPECT_EQ(wikiSong.year->value(), 2000U);

    tfm::scraper::MusicBrainzScraper mb{http};
    tfm::media::Album mbAlbum{};
    ASSERT_EQ(mb.fetchAlbum({"mb-disc-1", tfm::media::ExternalProvider::MusicBrainz, true},
                            tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), mbAlbum),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(mbAlbum.title, "Discovery");
    ASSERT_EQ(mbAlbum.songs.size(), 2U);
    EXPECT_EQ(mbAlbum.songs[0].durationSec, 320U);
    EXPECT_EQ(mbAlbum.artwork.size(), 1U);

    tfm::media::Song mbSong{};
    ASSERT_EQ(mb.fetchSong({"mb-rec-1", tfm::media::ExternalProvider::MusicBrainz, true},
                           tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), mbSong),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(mbSong.artistName, "Daft Punk");
    EXPECT_EQ(mbSong.albumTitle, "Discovery");

    tfm::scraper::DiscogsScraper discogs{http};
    tfm::media::Album dcAlbum{};
    ASSERT_EQ(discogs.fetchAlbum({"249504", tfm::media::ExternalProvider::Discogs, true},
                                 tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), dcAlbum),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(dcAlbum.genres.size(), 1U);

    tfm::scraper::ScraperConfig lfmCfg{};
    lfmCfg.apiKey = tfm::scraper::ApiKey{"lfm-key"};
    tfm::scraper::LastFmScraper lfm{http};
    lfm.configure(lfmCfg);
    tfm::media::Artist lfmArtist{};
    ASSERT_EQ(lfm.fetchArtist({"mb-daft", tfm::media::ExternalProvider::MusicBrainz, true},
                              tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), lfmArtist),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(lfmArtist.genres.size(), 1U);

    tfm::scraper::TheAudioDbScraper tadb{http};
    tfm::media::Album tadbAlbum{};
    ASSERT_EQ(tadb.fetchAlbum({"2115888", tfm::media::ExternalProvider::Custom, false},
                              tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()), tadbAlbum),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(tadbAlbum.artwork.size(), 2U);
}

TEST(MusicScrapersTests, MetaScraperMergesMusicBrainzWikipediaAndAudioDb) {
    MusicStubHttp http{};
    http.add("musicbrainz.org/ws/2/release/mb-disc-1", 200U,
             R"({"title":"Discovery","date":"2001-03-12","artist-credit":[{"name":"Daft Punk"}],"media":[{"tracks":[{"position":1,"title":"One More Time","length":320000}]}]})");
    http.add("en.wikipedia.org/api/rest_v1/page/summary/Discovery", 200U,
             R"({"title":"Discovery","description":"2001 studio album by Daft Punk","extract":"Discovery is the second studio album by Daft Punk."})");
    // Simulate Discogs returning 429 to confirm graceful partial degradation.
    http.add("api.discogs.com/releases/249504", 429U, "");

    tfm::scraper::ScraperRegistry reg{};
    ASSERT_TRUE(reg.registerProvider(std::make_shared<tfm::scraper::MusicBrainzScraper>(http)));
    ASSERT_TRUE(reg.registerProvider(std::make_shared<tfm::scraper::WikipediaScraper>(http)));
    ASSERT_TRUE(reg.registerProvider(std::make_shared<tfm::scraper::DiscogsScraper>(http)));

    tfm::scraper::MetaPolicy policy{};
    policy.coreOrder = {"musicbrainz", "wikipedia", "discogs"};
    const tfm::scraper::MetaScraper meta{reg, policy};

    const std::map<std::string, tfm::media::ExternalId, std::less<>> ids{
        {"musicbrainz", {"mb-disc-1", tfm::media::ExternalProvider::MusicBrainz, true}},
        {"wikipedia", {"Discovery", tfm::media::ExternalProvider::Custom, false}},
        {"discogs", {"249504", tfm::media::ExternalProvider::Discogs, false}}
    };

    tfm::media::Album merged{};
    ASSERT_EQ(meta.fetchAlbum(ids, tfm::scraper::LanguageCode::english(), merged),
              tfm::scraper::ScraperError::Ok);
    EXPECT_EQ(merged.title, "Discovery");
    EXPECT_EQ(merged.songs.size(), 1U);
    EXPECT_EQ(merged.review, "Discovery is the second studio album by Daft Punk.");
}

} // namespace
