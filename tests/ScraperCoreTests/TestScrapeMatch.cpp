/// @file TestScrapeMatch.cpp
/// @brief Unit, MC/DC, zero-heap, and fault-injection tests for MetadataMerge and ScrapeMatchSession.
#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "IScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MetadataMerge.h"
#include "ScrapeMatchSession.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::ArtworkKind;
using tfm::media::ArtworkRef;
using tfm::media::ExternalId;
using tfm::media::MediaFile;
using tfm::media::MediaId;
using tfm::media::Movie;
using tfm::media::Person;
using tfm::media::RatingEntry;
using tfm::media::RatingScore;
using tfm::media::ReleaseYear;
using tfm::media::RuntimeSeconds;
using tfm::media::Season;
using tfm::media::Song;
using tfm::media::TrackNumber;
using tfm::media::TvShow;
using tfm::scraper::FieldDiffRow;
using tfm::scraper::IMetadataScraper;
using tfm::scraper::IMusicScraper;
using tfm::scraper::LanguageCode;
using tfm::scraper::MatchScore;
using tfm::scraper::MergeReport;
using tfm::scraper::MetadataMerge;
using tfm::scraper::OverwriteMode;
using tfm::scraper::ScrapeFieldMask;
using tfm::scraper::ScrapeMatchSession;
using tfm::scraper::ScrapeOptions;
using tfm::scraper::ScraperCaps;
using tfm::scraper::ScraperConfig;
using tfm::scraper::ScraperError;
using tfm::scraper::ScraperId;
using tfm::scraper::ScraperMediaKind;
using tfm::scraper::ScraperOptionDef;
using tfm::scraper::ScraperQuery;
using tfm::scraper::ScraperRegistry;
using tfm::scraper::SearchResult;

class FakeMetaProvider final : public IMetadataScraper {
public:
    FakeMetaProvider(std::string slug, ScraperError err = ScraperError::Ok)
        : id_{*ScraperId::create(slug)}
        , error_{err} {}

    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return id_.view(); }
    [[nodiscard]] ScraperCaps capabilities() const noexcept override {
        ScraperCaps c{};
        c.metadata = true;
        return c;
    }
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }
    void configure(const ScraperConfig&) override {}

    [[nodiscard]] ScraperError search(const ScraperQuery&,
                                      std::vector<SearchResult>& outResults) override {
        if (error_ != ScraperError::Ok) {
            return error_;
        }
        outResults = results;
        return ScraperError::Ok;
    }

    [[nodiscard]] ScraperError fetchMovie(const ExternalId&,
                                          const ScrapeOptions&,
                                          Movie& outMovie) override {
        if (error_ != ScraperError::Ok) {
            return error_;
        }
        outMovie = movie;
        return ScraperError::Ok;
    }

    [[nodiscard]] ScraperError fetchTvShow(const ExternalId&,
                                           const ScrapeOptions&,
                                           TvShow& outShow) override {
        if (error_ != ScraperError::Ok) {
            return error_;
        }
        outShow = show;
        return ScraperError::Ok;
    }

    std::vector<SearchResult> results{};
    Movie movie{};
    TvShow show{};

private:
    ScraperId id_;
    ScraperError error_{ScraperError::Ok};
};

class FakeMusicProvider final : public IMusicScraper {
public:
    explicit FakeMusicProvider(std::string slug)
        : id_{*ScraperId::create(slug)} {}

    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return id_.view(); }
    [[nodiscard]] ScraperCaps capabilities() const noexcept override {
        ScraperCaps c{};
        c.music = true;
        return c;
    }
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }
    void configure(const ScraperConfig&) override {}

    [[nodiscard]] ScraperError searchMusic(const ScraperQuery&,
                                           std::vector<SearchResult>& outResults) override {
        outResults = results;
        return ScraperError::Ok;
    }
    [[nodiscard]] ScraperError fetchArtist(const ExternalId&,
                                           const ScrapeOptions&,
                                           tfm::media::Artist&) override {
        return ScraperError::NotFound;
    }
    [[nodiscard]] ScraperError fetchAlbum(const ExternalId&,
                                          const ScrapeOptions&,
                                          tfm::media::Album&) override {
        return ScraperError::NotFound;
    }
    [[nodiscard]] ScraperError fetchSong(const ExternalId&,
                                         const ScrapeOptions&,
                                         Song& outSong) override {
        outSong = song;
        return ScraperError::Ok;
    }

    std::vector<SearchResult> results{};
    Song song{};

private:
    ScraperId id_;
};

TEST(TestScrapeMatch, MaskZeroHeapAndKeyLookup) {
    ScrapeFieldMask mask{ScrapeFieldMask::none()};
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_FALSE(mask.anySelected());
        EXPECT_EQ(mask.selectedCount(), 0U);
        EXPECT_TRUE(mask.setByKey("title", true));
        EXPECT_TRUE(mask.setByKey("plot", true));
        EXPECT_FALSE(mask.setByKey("unknown_key", true));
        EXPECT_TRUE(mask.getByKey("title"));
        EXPECT_FALSE(mask.getByKey("year"));
        EXPECT_FALSE(mask.getByKey("unknown_key"));
        EXPECT_TRUE(mask.anySelected());
        EXPECT_EQ(mask.selectedCount(), 2U);
    }

    const ScrapeFieldMask allMask{ScrapeFieldMask::all()};
    EXPECT_EQ(allMask.selectedCount(), 29U);
}

TEST(TestScrapeMatch, LockDataBlocksOverwriteAndRichFieldsMergeWhenUnlocked) {
    Movie locked{};
    locked.title = "Keep Me";
    locked.lockData = true;

    Movie scraped{};
    scraped.title = "Overwritten";
    scraped.certification = "R";
    scraped.studios = {"A24"};
    scraped.top250 = 42U;

    const MergeReport lockedRep{
        MetadataMerge::mergeMovie(locked, scraped, ScrapeFieldMask::all(), OverwriteMode::OverwriteAll)};
    EXPECT_EQ(lockedRep.fieldsUpdated, 0U);
    EXPECT_EQ(locked.title, "Keep Me");
    EXPECT_TRUE(locked.certification.empty());

    locked.lockData = false;
    const MergeReport unlockedRep{
        MetadataMerge::mergeMovie(locked, scraped, ScrapeFieldMask::all(), OverwriteMode::OverwriteAll)};
    EXPECT_GE(unlockedRep.fieldsUpdated, 4U);
    EXPECT_EQ(locked.certification, "R");
    EXPECT_EQ(locked.top250, 42U);
}

TEST(TestScrapeMatch, MergeMovieOverwriteVsFillEmptyAndPreservesLocalState) {
    Movie target{};
    target.id = MediaId{42U};
    target.sourceId = MediaId{7U};
    target.title = "Local Title";
    target.plot = "";
    target.year = ReleaseYear::create(1999U);
    target.watched = true;
    target.playCount = 3U;
    MediaFile mf{};
    mf.relativePath = "Matrix (1999)/matrix.mkv";
    target.files.push_back(mf);

    Movie scraped{};
    scraped.id = MediaId{999U};
    scraped.title = "The Matrix";
    scraped.originalTitle = "The Matrix";
    scraped.plot = "A hacker discovers reality is a simulation.";
    scraped.tagline = "Free your mind";
    scraped.year = ReleaseYear::create(1999U);
    scraped.runtime = RuntimeSeconds::fromMinutes(136U);
    scraped.genres = {"Sci-Fi", "sci-fi", "Action", ""};
    scraped.directors = {"Lana Wachowski"};
    scraped.externalIds = {
        ExternalId{"603", tfm::media::ExternalProvider::Tmdb, true},
        ExternalId{"603", tfm::media::ExternalProvider::Tmdb, false},
        ExternalId{"tt0133093", tfm::media::ExternalProvider::Imdb, false}};
    scraped.ratings = {RatingEntry{"tmdb", 24000U, RatingScore::create(8.7F), true},
                       RatingEntry{"TMDB", 100U, RatingScore::create(8.0F), false}};
    scraped.artwork = {ArtworkRef{"https://img.example/matrix.jpg", ArtworkKind::Poster}};
    scraped.watched = false;
    scraped.playCount = 0U;

    // 1. FillEmptyOnly: preserves existing title & year, fills empty plot/runtime/genres/etc.
    Movie fillTarget{target};
    const MergeReport fillRep{
        MetadataMerge::mergeMovie(fillTarget, scraped, ScrapeFieldMask::all(), OverwriteMode::FillEmptyOnly)};
    EXPECT_EQ(fillTarget.title, "Local Title");
    EXPECT_EQ(fillTarget.plot, scraped.plot);
    EXPECT_EQ(fillTarget.tagline, "Free your mind");
    ASSERT_TRUE(fillTarget.runtime.has_value());
    EXPECT_EQ(fillTarget.runtime->value(), 8160U);
    EXPECT_EQ(fillTarget.genres.size(), 2U);      // ASCII case-insensitive dedup
    EXPECT_EQ(fillTarget.externalIds.size(), 2U); // ASCII case-insensitive dedup
    EXPECT_EQ(fillTarget.ratings.size(), 1U);     // ASCII case-insensitive dedup
    EXPECT_GE(fillRep.fieldsUpdated, 7U);
    EXPECT_GE(fillRep.fieldsPreserved, 2U);
    // Immutable local state preserved.
    EXPECT_EQ(fillTarget.id, MediaId{42U});
    EXPECT_EQ(fillTarget.sourceId, MediaId{7U});
    EXPECT_TRUE(fillTarget.watched);
    EXPECT_EQ(fillTarget.playCount, 3U);
    ASSERT_EQ(fillTarget.files.size(), 1U);
    EXPECT_EQ(fillTarget.files[0U].relativePath, "Matrix (1999)/matrix.mkv");

    // 2. OverwriteAll with selective mask: only title updated, empty scraped setName never wipes.
    Movie owTarget{target};
    owTarget.setName = "Matrix Collection";
    ScrapeFieldMask selective{ScrapeFieldMask::none()};
    selective.title = true;
    selective.setName = true;
    const MergeReport owRep{
        MetadataMerge::mergeMovie(owTarget, scraped, selective, OverwriteMode::OverwriteAll)};
    EXPECT_EQ(owTarget.title, "The Matrix");
    EXPECT_EQ(owTarget.setName, "Matrix Collection"); // Empty scraped never wipes existing
    EXPECT_TRUE(owTarget.plot.empty());
    EXPECT_EQ(owRep.fieldsUpdated, 1U);
    EXPECT_EQ(owRep.fieldsSkippedEmpty, 1U);

    // 3. Diff table accuracy.
    const std::vector<FieldDiffRow> diffs{MetadataMerge::diffMovie(target, scraped)};
    EXPECT_EQ(diffs.size(), 15U);
    EXPECT_EQ(diffs[0U].fieldKey, "title");
    EXPECT_TRUE(diffs[0U].differs);
    EXPECT_FALSE(diffs[0U].currentEmpty);
    EXPECT_FALSE(diffs[0U].scrapedEmpty);
}

TEST(TestScrapeMatch, MergeTvShowAndSongPreservesSeasonsAndFiles) {
    TvShow show{};
    show.id = MediaId{10U};
    show.title = "Breaking Bad";
    Season s1{};
    s1.seasonNumber = 1U;
    show.seasons.push_back(s1);

    TvShow scrapedShow{};
    scrapedShow.title = "Breaking Bad";
    scrapedShow.status = "Ended";
    scrapedShow.plot = "Chemistry teacher turns to crime.";
    scrapedShow.genres = {"Drama", "Crime"};
    const MergeReport showRep{
        MetadataMerge::mergeTvShow(show, scrapedShow, ScrapeFieldMask::all(), OverwriteMode::OverwriteAll)};
    EXPECT_GE(showRep.fieldsUpdated, 3U);
    EXPECT_EQ(show.status, "Ended");
    EXPECT_EQ(show.seasons.size(), 1U);
    EXPECT_EQ(show.id, MediaId{10U});

    const std::vector<FieldDiffRow> showDiffs{MetadataMerge::diffTvShow(show, scrapedShow)};
    EXPECT_EQ(showDiffs.size(), 11U);

    Song song{};
    song.id = MediaId{20U};
    song.title = "Time";
    song.file.relativePath = "01-time.flac";
    Song scrapedSong{};
    scrapedSong.title = "Time";
    scrapedSong.artistName = "Pink Floyd";
    scrapedSong.albumTitle = "The Dark Side of the Moon";
    scrapedSong.trackNumber = TrackNumber::create(4U);
    scrapedSong.year = ReleaseYear::create(1973U);
    const MergeReport songRep{
        MetadataMerge::mergeSong(song, scrapedSong, ScrapeFieldMask::all(), OverwriteMode::FillEmptyOnly)};
    EXPECT_GE(songRep.fieldsUpdated, 4U);
    EXPECT_EQ(song.artistName, "Pink Floyd");
    EXPECT_EQ(song.file.relativePath, "01-time.flac");
    EXPECT_EQ(MetadataMerge::diffSong(song, scrapedSong).size(), 10U);
}

TEST(TestScrapeMatch, SessionFanOutDedupRankingCapAndFaultInjection) {
    ScraperRegistry reg{};
    auto tmdb{std::make_shared<FakeMetaProvider>("tmdb", ScraperError::Ok)};
    auto broken{std::make_shared<FakeMetaProvider>("omdb", ScraperError::RateLimited)};
    auto mb{std::make_shared<FakeMusicProvider>("musicbrainz")};

    // Populate > kMaxSearchResults + duplicate entry to test dedup, year bonus, and cap.
    SearchResult r1{};
    r1.title = "The Matrix";
    r1.year = ReleaseYear::create(1999U);
    r1.externalId = ExternalId{"603", tfm::media::ExternalProvider::Tmdb, true};
    r1.score = MatchScore::create(0.80F);
    r1.overview = "Neo wakes up.";

    SearchResult rDup{r1};
    SearchResult r2{};
    r2.title = "The Matrix Reloaded";
    r2.year = ReleaseYear::create(2003U);
    r2.externalId = ExternalId{"604", tfm::media::ExternalProvider::Tmdb, true};
    r2.score = MatchScore::create(0.85F);

    tmdb->results.push_back(r2);
    tmdb->results.push_back(r1);
    tmdb->results.push_back(rDup);
    for (std::uint32_t i{0U}; i < 60U; ++i) {
        SearchResult extra{};
        extra.title = "Extra " + std::to_string(i);
        extra.externalId = ExternalId{"ex_" + std::to_string(i), tfm::media::ExternalProvider::Tmdb, false};
        extra.score = MatchScore::create(0.20F);
        tmdb->results.push_back(std::move(extra));
    }
    tmdb->movie.title = "The Matrix";
    tmdb->movie.plot = "Full plot from TMDb.";

    SearchResult songRes{};
    songRes.title = "Time";
    songRes.externalId = ExternalId{"mb-1", tfm::media::ExternalProvider::MusicBrainz, true};
    songRes.providerId = ScraperId::create("musicbrainz");
    mb->results.push_back(songRes);
    mb->song.title = "Time";
    mb->song.artistName = "Pink Floyd";

    ASSERT_TRUE(reg.registerProvider(tmdb));
    ASSERT_TRUE(reg.registerProvider(broken));
    ASSERT_TRUE(reg.registerProvider(mb));

    const ScrapeMatchSession session{reg};
    EXPECT_EQ(session.listProviders(ScraperMediaKind::Movie).size(), 2U);
    EXPECT_EQ(session.listProviders(ScraperMediaKind::Song).size(), 1U);

    // Empty query rejected.
    std::vector<SearchResult> out{};
    ScraperQuery emptyQ{};
    EXPECT_EQ(session.search("all", emptyQ, out), ScraperError::InvalidConfig);

    // Unknown provider returns NotFound.
    ScraperQuery q{};
    q.title = "The Matrix";
    q.year = ReleaseYear::create(1999U);
    q.mediaKind = ScraperMediaKind::Movie;
    EXPECT_EQ(session.search("does_not_exist", q, out), ScraperError::NotFound);

    // Fan-out tolerates omdb RateLimited fault, deduplicates r1/rDup, boosts year match, caps at 50.
    ASSERT_EQ(session.search("all", q, out), ScraperError::Ok);
    EXPECT_EQ(out.size(), ScrapeMatchSession::kMaxSearchResults);
    ASSERT_FALSE(out.empty());
    EXPECT_EQ(out[0U].title, "The Matrix"); // 0.80 + 0.15 year bonus = 0.95 > 0.85
    ASSERT_TRUE(out[0U].providerId.has_value());
    EXPECT_EQ(out[0U].providerId->view(), "tmdb");

    // Fetch full Movie from candidate.
    Movie fetched{};
    ASSERT_EQ(session.fetchMovie(out[0U], LanguageCode::english(), fetched), ScraperError::Ok);
    EXPECT_EQ(fetched.plot, "Full plot from TMDb.");

    // Capability mismatch: fetching Movie from musicbrainz fails cleanly.
    EXPECT_EQ(session.fetchMovie(songRes, LanguageCode::english(), fetched), ScraperError::InvalidConfig);

    // Music search & fetchSong succeed.
    ScraperQuery mq{};
    mq.title = "Time";
    mq.mediaKind = ScraperMediaKind::Song;
    std::vector<SearchResult> musicOut{};
    ASSERT_EQ(session.search("all", mq, musicOut), ScraperError::Ok);
    ASSERT_EQ(musicOut.size(), 1U);
    Song fetchedSong{};
    ASSERT_EQ(session.fetchSong(musicOut[0U], LanguageCode::english(), fetchedSong), ScraperError::Ok);
    EXPECT_EQ(fetchedSong.artistName, "Pink Floyd");
}

} // namespace
