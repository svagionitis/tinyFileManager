/// @file TestMediaFilter.cpp
/// @brief Zero-heap (CERT ERR55-CPP), MC/DC, and query-DSL tests for MediaFilter.
#include <cstdint>

#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileValueObjects.h"
#include "MediaEntities.h"
#include "MediaFilter.h"
#include "MediaValueObjects.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::ArtworkKind;
using tfm::media::ArtworkRef;
using tfm::media::Episode;
using tfm::media::FacetCounts;
using tfm::media::HdrFilter;
using tfm::media::HdrFormat;
using tfm::media::MediaFacetOptions;
using tfm::media::MediaFile;
using tfm::media::MediaFilter;
using tfm::media::MediaFilterCriteria;
using tfm::media::MediaId;
using tfm::media::MediaSource;
using tfm::media::Movie;
using tfm::media::ReleaseYear;
using tfm::media::ResolutionFilter;
using tfm::media::Season;
using tfm::media::SubtitleStreamInfo;
using tfm::media::TriFilter;
using tfm::media::TvShow;

Movie makeMovie(const char* title,
                std::uint16_t year,
                bool watched,
                bool withNfo,
                bool withArt,
                bool withSidecarSub,
                bool withEmbeddedSub,
                std::uint32_t w,
                std::uint32_t h,
                const char* vCodec,
                HdrFormat hdr) {
    Movie m{};
    m.title = title;
    if (year > 0U) {
        m.year = ReleaseYear::create(year);
    }
    m.watched = watched;
    if (withArt) {
        m.artwork.push_back(ArtworkRef{"poster.jpg", ArtworkKind::Poster});
    }
    MediaFile vf{};
    vf.relativePath = std::string{title} + ".mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    vf.tech.width = w;
    vf.tech.height = h;
    vf.tech.videoCodec = vCodec;
    vf.tech.hdrFormat = hdr;
    vf.tech.audioStreams.push_back({"A_TRUEHD", "eng", "", 48000U, 0U, 8U, true, false, true});
    if (withEmbeddedSub) {
        vf.tech.subtitleStreams.push_back(SubtitleStreamInfo{"S_TEXT/UTF8", "eng", "", true, false, false});
    }
    m.files.push_back(vf);
    if (withNfo) {
        MediaFile nfo{};
        nfo.relativePath = "movie.nfo";
        nfo.kind = tfm::file::MediaFileKind::Nfo;
        m.files.push_back(nfo);
    }
    if (withSidecarSub) {
        MediaFile sub{};
        sub.relativePath = std::string{title} + ".en.srt";
        sub.kind = tfm::file::MediaFileKind::Subtitle;
        m.files.push_back(sub);
    }
    return m;
}

TEST(TestMediaFilter, FacetEvaluationIsZeroHeapAndCoversMissingMetadataAndBounds) {
    const Movie dune{makeMovie("Dune", 2021U, true, true, true, false, true,
                               3840U, 2160U, "V_MPEGH/ISO/HEVC", HdrFormat::Hdr10)};
    const Movie bare{makeMovie("BareMovie", 0U, false, false, false, false, false,
                               1920U, 1080U, "avc1", HdrFormat::Sdr)};

    MediaFilterCriteria cMissingNfo{};
    cMissingNfo.hasNfo = TriFilter::OnlyNo;
    MediaFilterCriteria cMissingSubs{};
    cMissingSubs.hasSubtitles = TriFilter::OnlyNo;
    MediaFilterCriteria c4kHevc{};
    c4kHevc.resolution = ResolutionFilter::Uhd4K;
    c4kHevc.videoCodec = "hevc";
    c4kHevc.hdr = HdrFilter::Hdr10;
    c4kHevc.audioCodec = "Atmos";
    MediaFilterCriteria cYearRange{};
    cYearRange.minYear = 2020U;
    cYearRange.maxYear = 2022U;
    MediaFilterCriteria cInverted{};
    cInverted.minYear = 2025U;
    cInverted.maxYear = 2020U;
    MediaFilterCriteria cDupOnly{};
    cDupOnly.isDuplicate = TriFilter::OnlyYes;

    tfm::test::ZeroHeapGuard guard{};

    // Embedded MKV subtitle counts as having subtitles (no sidecar needed).
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cMissingNfo));
    EXPECT_TRUE(MediaFilter::matchesMovie(bare, cMissingNfo));
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cMissingSubs));
    EXPECT_TRUE(MediaFilter::matchesMovie(bare, cMissingSubs));

    // Normalized codec, HDR, Atmos audio, and 4K resolution match.
    EXPECT_TRUE(MediaFilter::matchesMovie(dune, c4kHevc));
    EXPECT_FALSE(MediaFilter::matchesMovie(bare, c4kHevc));

    // Year range: missing year fails, valid range passes, inverted range fails cleanly.
    EXPECT_TRUE(MediaFilter::matchesMovie(dune, cYearRange));
    EXPECT_FALSE(MediaFilter::matchesMovie(bare, cYearRange));
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cInverted));

    // Duplicate facet.
    EXPECT_TRUE(MediaFilter::matchesMovie(dune, cDupOnly, true));
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cDupOnly, false));

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(TestMediaFilter, ParsesCompactQueryDslAndComputesFacetCounts) {
    MediaFilterCriteria crit{};
    MediaFilter::parseQueryExpr(
        "missing:nfo missing:subs watched:no year:2010..2024 res:4k hdr:dv codec:hevc dup:yes matrix",
        crit);
    EXPECT_EQ(crit.hasNfo, TriFilter::OnlyNo);
    EXPECT_EQ(crit.hasSubtitles, TriFilter::OnlyNo);
    EXPECT_EQ(crit.watched, TriFilter::OnlyNo);
    EXPECT_EQ(crit.minYear, 2010U);
    EXPECT_EQ(crit.maxYear, 2024U);
    EXPECT_EQ(crit.resolution, ResolutionFilter::Uhd4K);
    EXPECT_EQ(crit.hdr, HdrFilter::DolbyVision);
    EXPECT_EQ(crit.videoCodec, "hevc");
    EXPECT_EQ(crit.isDuplicate, TriFilter::OnlyYes);
    EXPECT_EQ(crit.textQuery, "matrix");

    // Exact single year + open-ended year ranges.
    MediaFilterCriteria exactYr{};
    MediaFilter::parseQueryExpr("year:1999", exactYr);
    EXPECT_EQ(exactYr.minYear, 1999U);
    EXPECT_EQ(exactYr.maxYear, 1999U);

    MediaFilterCriteria openYr{};
    MediaFilter::parseQueryExpr("year:2020..", openYr);
    EXPECT_EQ(openYr.minYear, 2020U);
    EXPECT_EQ(openYr.maxYear, 0U);

    // Aggregate FacetCounts.
    const std::vector<Movie> movies{
        makeMovie("Dune", 2021U, true, true, true, true, false, 3840U, 2160U, "hvc1", HdrFormat::Hdr10),
        makeMovie("Bare", 1999U, false, false, false, false, false, 1920U, 1080U, "avc1", HdrFormat::Sdr)
    };
    const std::set<std::string> dups{"Bare.mkv"};
    const FacetCounts counts{MediaFilter::computeMovieCounts(movies, dups)};
    EXPECT_EQ(counts.total, 2U);
    EXPECT_EQ(counts.missingNfo, 1U);
    EXPECT_EQ(counts.missingArtwork, 1U);
    EXPECT_EQ(counts.missingSubtitles, 1U);
    EXPECT_EQ(counts.unwatched, 1U);
    EXPECT_EQ(counts.uhd4k, 1U);
    EXPECT_EQ(counts.fhd1080p, 1U);
    EXPECT_EQ(counts.duplicates, 1U);
    EXPECT_EQ(counts.missingTrailer, 2U);
    EXPECT_EQ(counts.inMovieSet, 0U);
}

TEST(TestMediaFilter, ExtendedFacetsAreZeroHeapAndCoverMovieAndShowMcdc) {
    Movie matrix{makeMovie("The Matrix", 1999U, true, true, true, false, true,
                           3840U, 2160U, "hvc1", HdrFormat::DolbyVision)};
    matrix.sourceId = MediaId{7U};
    matrix.genres = {"Action", "Sci-Fi"};
    matrix.tags = {"4K-Favorites", "Cyberpunk"};
    matrix.certification = "R";
    matrix.studios = {"Warner Bros.", "Village Roadshow"};
    matrix.mediaSource = MediaSource::UhdBluRay;
    matrix.trailerUrl = "https://example.invalid/matrix-trailer";
    matrix.setName = "The Matrix Collection";

    Movie indie{makeMovie("Indie Film", 2022U, false, true, true, false, false,
                          1920U, 1080U, "avc1", HdrFormat::Sdr)};
    indie.sourceId = MediaId{9U};
    indie.genres = {"Drama"};
    indie.tags = {"Festival"};
    indie.certification = "PG-13";
    indie.studios = {"A24"};
    indie.mediaSource = MediaSource::WebDl;
    // Local trailer sidecar (no trailerUrl) still counts as having a trailer.
    MediaFile sidecarTrailer{};
    sidecarTrailer.relativePath = "Indie Film-trailer.mkv";
    sidecarTrailer.kind = tfm::file::MediaFileKind::Trailer;
    indie.files.push_back(sidecarTrailer);

    Movie bare{makeMovie("NoTrailerNoSet", 2020U, false, false, false, false, false,
                         1280U, 720U, "avc1", HdrFormat::Sdr)};
    bare.sourceId = MediaId{9U};

    // Movie with setId only (empty setName) still counts as in a MovieSet.
    Movie setIdOnly{makeMovie("SetById", 2021U, false, false, false, false, false,
                              1920U, 1080U, "avc1", HdrFormat::Sdr)};
    setIdOnly.setId = MediaId{42U};

    TvShow show{};
    show.title = "Andor";
    show.sourceId = MediaId{12U};
    show.genres = {"Sci-Fi", "Thriller"};
    show.tags = {"Rewatch"};
    show.certification = "TV-14";
    show.studios = {"Lucasfilm"};
    Season s1{};
    s1.seasonNumber = 1U;
    Episode ep1{};
    ep1.seasonNumber = 1U;
    ep1.episodeNumber = 1U;
    ep1.mediaSource = MediaSource::WebDl;
    s1.episodes.push_back(ep1);
    show.seasons.push_back(s1);

    MediaFilterCriteria cAll{};
    cAll.genre = "sci-fi";
    cAll.tag = "cyber";
    cAll.certification = "r";
    cAll.studio = "warner";
    cAll.mediaSource = MediaSource::UhdBluRay;
    cAll.dataSourceId = 7U;
    cAll.hasTrailer = TriFilter::OnlyYes;
    cAll.hasMovieSet = TriFilter::OnlyYes;
    cAll.movieSet = "matrix";

    MediaFilterCriteria cNoTrailer{};
    cNoTrailer.hasTrailer = TriFilter::OnlyNo;
    MediaFilterCriteria cHasTrailer{};
    cHasTrailer.hasTrailer = TriFilter::OnlyYes;
    MediaFilterCriteria cHasSet{};
    cHasSet.hasMovieSet = TriFilter::OnlyYes;
    MediaFilterCriteria cNoSet{};
    cNoSet.hasMovieSet = TriFilter::OnlyNo;
    MediaFilterCriteria cShowMatch{};
    cShowMatch.genre = "thriller";
    cShowMatch.tag = "rewatch";
    cShowMatch.dataSourceId = 12U;
    cShowMatch.mediaSource = MediaSource::WebDl;
    cShowMatch.hasTrailer = TriFilter::OnlyNo;
    MediaFilterCriteria cShowWrongSrc{cShowMatch};
    cShowWrongSrc.mediaSource = MediaSource::BluRay;

    EXPECT_FALSE(cAll.isDefault());
    EXPECT_FALSE(cNoTrailer.isDefault());
    EXPECT_FALSE(cHasSet.isDefault());

    tfm::test::ZeroHeapGuard guard{};

    EXPECT_TRUE(MediaFilter::matchesMovie(matrix, cAll));
    EXPECT_FALSE(MediaFilter::matchesMovie(indie, cAll));
    EXPECT_FALSE(MediaFilter::matchesMovie(bare, cAll));

    // Trailer detection: URL (matrix), local sidecar (indie), neither (bare).
    EXPECT_TRUE(MediaFilter::matchesMovie(matrix, cHasTrailer));
    EXPECT_TRUE(MediaFilter::matchesMovie(indie, cHasTrailer));
    EXPECT_FALSE(MediaFilter::matchesMovie(bare, cHasTrailer));
    EXPECT_TRUE(MediaFilter::matchesMovie(bare, cNoTrailer));

    // MovieSet membership: setName (matrix), setId only (setIdOnly), neither (indie).
    EXPECT_TRUE(MediaFilter::matchesMovie(matrix, cHasSet));
    EXPECT_TRUE(MediaFilter::matchesMovie(setIdOnly, cHasSet));
    EXPECT_FALSE(MediaFilter::matchesMovie(indie, cHasSet));
    EXPECT_TRUE(MediaFilter::matchesMovie(indie, cNoSet));

    // TvShow extended facets including episode-level mediaSource parity.
    EXPECT_TRUE(MediaFilter::matchesShow(show, cShowMatch));
    EXPECT_FALSE(MediaFilter::matchesShow(show, cShowWrongSrc));

    EXPECT_EQ(guard.allocCount(), 0U);

    // FacetCounts tracks missingTrailer and inMovieSet accurately.
    const FacetCounts counts{MediaFilter::computeMovieCounts({matrix, indie, bare, setIdOnly})};
    EXPECT_EQ(counts.total, 4U);
    EXPECT_EQ(counts.missingTrailer, 2U);
    EXPECT_EQ(counts.inMovieSet, 2U);
}

TEST(TestMediaFilter, QuotedDslEdgeCasesAndDynamicFacetCollector) {
    MediaFilterCriteria crit{};
    MediaFilter::parseQueryExpr(
        "genre:\"Sci-Fi\" tag:4k-fav studio:\"Warner Bros.\" cert:\"PG-13\" "
        "set:\"The Matrix Collection\" datasource:42 missing:trailer has:set source:web-dl",
        crit);
    EXPECT_EQ(crit.genre, "Sci-Fi");
    EXPECT_EQ(crit.tag, "4k-fav");
    EXPECT_EQ(crit.studio, "Warner Bros.");
    EXPECT_EQ(crit.certification, "PG-13");
    EXPECT_EQ(crit.movieSet, "The Matrix Collection");
    EXPECT_EQ(crit.dataSourceId, 42U);
    EXPECT_EQ(crit.hasTrailer, TriFilter::OnlyNo);
    EXPECT_EQ(crit.hasMovieSet, TriFilter::OnlyYes);
    EXPECT_EQ(crit.mediaSource, MediaSource::WebDl);
    EXPECT_TRUE(crit.textQuery.empty());

    // Invalid datasource values (0, non-numeric, uint64 overflow) and unterminated quotes fail safely.
    MediaFilterCriteria badDs{};
    MediaFilter::parseQueryExpr("datasource:0 ds:abc datasource:99999999999999999999999999", badDs);
    EXPECT_EQ(badDs.dataSourceId, 0U);
    EXPECT_FALSE(badDs.textQuery.empty());

    MediaFilterCriteria unterm{};
    MediaFilter::parseQueryExpr("studio:\"Warner Bros", unterm);
    EXPECT_EQ(unterm.studio, "Warner Bros");

    // Dynamic facet option collector deduplicates CI, trims whitespace, and sorts deterministically.
    Movie m1{};
    m1.genres = {" Sci-Fi ", "Action", "sci-fi", ""};
    m1.tags = {"Zebra", "alpha"};
    m1.certification = "PG-13";
    m1.studios = {"Warner Bros.", "A24"};
    m1.setName = "The Matrix Collection";

    Movie m2{};
    m2.genres = {"drama", "ACTION"};
    m2.tags = {"ALPHA"};
    m2.certification = "pg-13";
    m2.studios = {"a24"};
    m2.setName = "Alien Anthology";

    const MediaFacetOptions opts{MediaFilter::collectMovieFacets({m1, m2})};
    ASSERT_EQ(opts.genres.size(), 3U);
    EXPECT_EQ(opts.genres[0U], "Action");
    EXPECT_EQ(opts.genres[1U], "drama");
    EXPECT_EQ(opts.genres[2U], "Sci-Fi");
    ASSERT_EQ(opts.tags.size(), 2U);
    EXPECT_EQ(opts.tags[0U], "alpha");
    EXPECT_EQ(opts.tags[1U], "Zebra");
    ASSERT_EQ(opts.certifications.size(), 1U);
    EXPECT_EQ(opts.certifications[0U], "PG-13");
    ASSERT_EQ(opts.studios.size(), 2U);
    EXPECT_EQ(opts.studios[0U], "A24");
    EXPECT_EQ(opts.studios[1U], "Warner Bros.");
    ASSERT_EQ(opts.movieSets.size(), 2U);
    EXPECT_EQ(opts.movieSets[0U], "Alien Anthology");
    EXPECT_EQ(opts.movieSets[1U], "The Matrix Collection");
}

TEST(TestMediaFilter, SupportsSongNegationNumericRangesPeopleAndLanguageZeroHeap) {
    Movie movie{makeMovie("Blade Runner", 1982U, true, true, true, false, true,
                          3840U, 2160U, "hvc1", HdrFormat::Hdr10)};
    movie.genres = {"Sci-Fi", "Neo-Noir"};
    movie.tags = {"Classic"};
    movie.runtime = tfm::media::RuntimeSeconds::fromMinutes(117U);
    movie.ratings.push_back({"imdb", 800000U, tfm::media::RatingScore::create(8.1F), true});
    movie.cast.push_back({"Harrison Ford", "Deckard", ""});
    movie.directors = {"Ridley Scott"};
    movie.countries = {"United States"};
    movie.spokenLanguages = {"English"};

    MediaFilterCriteria crit{};
    MediaFilter::parseQueryExpr(
        "!genre:Horror !tag:Junk rating:7.5..9.0 runtime:90..150 "
        "director:\"Ridley\" lang:eng country:\"United States\"",
        crit);
    EXPECT_EQ(crit.excludeGenre, "Horror");
    EXPECT_EQ(crit.excludeTag, "Junk");
    EXPECT_NEAR(crit.minRating, 7.5F, 0.01F);
    EXPECT_NEAR(crit.maxRating, 9.0F, 0.01F);
    EXPECT_EQ(crit.minRuntime, 90U);
    EXPECT_EQ(crit.maxRuntime, 150U);
    EXPECT_EQ(crit.person, "Ridley");
    EXPECT_EQ(crit.language, "eng");
    EXPECT_EQ(crit.country, "United States");
    EXPECT_FALSE(crit.isDefault());

    MediaFilterCriteria exclHit{};
    exclHit.excludeGenre = "neo-noir";
    MediaFilterCriteria tooHighRating{};
    tooHighRating.minRating = 9.0F;
    MediaFilterCriteria tooShort{};
    tooShort.maxRuntime = 100U;

    tfm::media::Song song{};
    song.title = "Time";
    song.artistName = "Pink Floyd";
    song.albumTitle = "Dark Side";
    song.year = ReleaseYear::create(1973U);
    song.genres = {"Progressive Rock"};
    song.tags = {"Vinyl"};
    song.rating = tfm::media::RatingScore::create(9.2F);
    song.playCount = 5U;
    song.file.relativePath = "Music/time.flac";
    song.file.tech.audioCodec = "flac";

    MediaFilterCriteria songCrit{};
    songCrit.genre = "rock";
    songCrit.excludeTag = "live";
    songCrit.minRating = 8.5F;
    songCrit.person = "floyd";
    songCrit.audioCodec = "flac";
    songCrit.watched = TriFilter::OnlyYes;

    const std::set<std::string> dupSongs{"Music/time.flac"};

    tfm::test::ZeroHeapGuard guard{};

    EXPECT_TRUE(MediaFilter::matchesMovie(movie, crit));
    EXPECT_FALSE(MediaFilter::matchesMovie(movie, exclHit));
    EXPECT_FALSE(MediaFilter::matchesMovie(movie, tooHighRating));
    EXPECT_FALSE(MediaFilter::matchesMovie(movie, tooShort));
    EXPECT_TRUE(MediaFilter::matchesSong(song, songCrit, true));
    EXPECT_TRUE(MediaFilter::isSongDuplicate(song, dupSongs));

    EXPECT_EQ(guard.allocCount(), 0U);

    // Invalid rating (>10 or double dot) falls back to textQuery safely.
    MediaFilterCriteria badRating{};
    MediaFilter::parseQueryExpr("rating:11.5 rating:1.2.3", badRating);
    EXPECT_FLOAT_EQ(badRating.minRating, 0.0F);
    EXPECT_FALSE(badRating.textQuery.empty());

    // collectSongFacets maps artists to studios and albums to movieSets.
    const MediaFacetOptions songOpts{MediaFilter::collectSongFacets({song})};
    ASSERT_EQ(songOpts.genres.size(), 1U);
    EXPECT_EQ(songOpts.genres[0U], "Progressive Rock");
    ASSERT_EQ(songOpts.studios.size(), 1U);
    EXPECT_EQ(songOpts.studios[0U], "Pink Floyd");
    ASSERT_EQ(songOpts.movieSets.size(), 1U);
    EXPECT_EQ(songOpts.movieSets[0U], "Dark Side");
}

} // namespace
