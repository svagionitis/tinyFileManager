/// @file TestMediaLibraryIndexer.cpp
/// @brief Tests for tinyMediaManager-style Movie, TV Show, and Music entity grouping.

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MediaEntities.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"

namespace {

std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

TEST(MediaLibraryIndexerTests, GroupsMoviesWithSubfolderSidecarsStackingDiscFoldersAndNfo) {
    tfm::test::MockFileSystem fs{};
    // 1. Single-movie folder with subs/, trailers/, extras/, artwork, NFO, and sample.
    ASSERT_EQ(fs.createDirs("/movies/The Matrix (1999)/subs"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/movies/The Matrix (1999)/trailers"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/movies/The Matrix (1999)/extras"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/The.Matrix.CD1.mkv", toBytes("cd1")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/The.Matrix.CD2.mkv", toBytes("cd2")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/The.Matrix-sample.mkv", toBytes("smp")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/subs/en.srt", toBytes("srt")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/trailers/official.mp4", toBytes("trl")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/extras/behind.mkv", toBytes("ext")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/poster.jpg", toBytes("jpg")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/The Matrix (1999)/movie.nfo",
                             toBytes("<movie><title>The Matrix</title><year>1999</year></movie>")),
              tfm::file::FileError::Ok);

    // 2. BDMV disc folder collapsed into a single movie entity.
    ASSERT_EQ(fs.createDirs("/movies/Avatar (2009)/BDMV/STREAM"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/Avatar (2009)/BDMV/index.bdmv", toBytes("bd")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/Avatar (2009)/BDMV/STREAM/00001.m2ts", toBytes("v1")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/Avatar (2009)/BDMV/STREAM/00002.m2ts", toBytes("v2")),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/movies", {}, {}, entries),
              tfm::file::FileError::Ok);

    const tfm::media::MediaScanSettings settings{};
    const std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs, tfm::media::MediaId{1U}, "/movies", entries, settings)};

    ASSERT_EQ(movies.size(), 2U);
    EXPECT_EQ(movies[0U].title, "Avatar");
    ASSERT_TRUE(movies[0U].year.has_value());
    EXPECT_EQ(movies[0U].year->value(), 2009U);
    EXPECT_EQ(movies[0U].files.size(), 3U); // 2 m2ts + 1 index.bdmv

    EXPECT_EQ(movies[1U].title, "The Matrix");
    ASSERT_TRUE(movies[1U].year.has_value());
    EXPECT_EQ(movies[1U].year->value(), 1999U);
    // 2 stacked videos + 1 sub + 1 trailer + 1 extra + 1 poster + 1 nfo = 7 (sample ignored!)
    EXPECT_EQ(movies[1U].files.size(), 7U);
    EXPECT_EQ(movies[1U].artwork.size(), 1U);
}

TEST(MediaLibraryIndexerTests, GroupsTvShowsBySeasonAndEpisodeWithSidecars) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tv/Breaking Bad (2008)/Season 01"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/tv/Breaking Bad (2008)/Specials"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Breaking Bad (2008)/tvshow.nfo",
                             toBytes("<tvshow><title>Breaking Bad</title><year>2008</year></tvshow>")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Breaking Bad (2008)/poster.jpg", toBytes("art")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Breaking Bad (2008)/Season 01/Breaking.Bad.S01E01.mkv", toBytes("e1")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Breaking Bad (2008)/Season 01/Breaking.Bad.S01E01.en.srt", toBytes("s1")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Breaking Bad (2008)/Specials/Breaking.Bad.S00E01.mkv", toBytes("sp")),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/tv", {}, {}, entries), tfm::file::FileError::Ok);

    const std::vector<tfm::media::TvShow> shows{
        tfm::media::MediaLibraryIndexer::indexTvShows(
            fs, tfm::media::MediaId{2U}, "/tv", entries, {})};
    ASSERT_EQ(shows.size(), 1U);
    EXPECT_EQ(shows[0U].title, "Breaking Bad");
    ASSERT_EQ(shows[0U].seasons.size(), 2U);
    EXPECT_EQ(shows[0U].seasons[0U].seasonNumber, 0U);
    EXPECT_EQ(shows[0U].seasons[1U].seasonNumber, 1U);
    ASSERT_EQ(shows[0U].seasons[1U].episodes.size(), 1U);
    EXPECT_EQ(shows[0U].seasons[1U].episodes[0U].files.size(), 2U); // video + srt
}

TEST(MediaLibraryIndexerTests, GroupsMusicArtistAlbumDiscTracksCoverAndLyrics) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/music/Pink Floyd/The Wall (1979)/Disc 1"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/music/Pink Floyd/The Wall (1979)/cover.jpg", toBytes("cov")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/music/Pink Floyd/The Wall (1979)/Disc 1/01 - In The Flesh.flac",
                             toBytes("flac1")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/music/Pink Floyd/The Wall (1979)/Disc 1/01 - In The Flesh.lrc",
                             toBytes("[00:01.00]So ya thought ya might like to go to the show")),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/music", {}, {}, entries), tfm::file::FileError::Ok);

    const tfm::media::MusicIndexResult res{
        tfm::media::MediaLibraryIndexer::indexMusic(
            fs, tfm::media::MediaId{3U}, "/music", entries, {})};
    ASSERT_EQ(res.artists.size(), 1U);
    EXPECT_EQ(res.artists[0U].name, "Pink Floyd");
    ASSERT_EQ(res.albums.size(), 1U);
    EXPECT_EQ(res.albums[0U].title, "The Wall");
    ASSERT_TRUE(res.albums[0U].year.has_value());
    EXPECT_EQ(res.albums[0U].year->value(), 1979U);
    EXPECT_EQ(res.albums[0U].artwork.size(), 1U);
    ASSERT_EQ(res.songs.size(), 1U);
    EXPECT_EQ(res.songs[0U].title, "In The Flesh");
    ASSERT_TRUE(res.songs[0U].trackNumber.has_value());
    EXPECT_EQ(res.songs[0U].trackNumber->value(), 1U);
    ASSERT_TRUE(res.songs[0U].discNumber.has_value());
    EXPECT_EQ(res.songs[0U].discNumber->value(), 1U);
    EXPECT_FALSE(res.songs[0U].lyrics.empty());
}

TEST(MediaLibraryIndexerTests, AutoIndexPartitionsMixedGenericFilesAndSkipsNonMedia) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/mixed/Dune (2021)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/mixed/Andor/Season 01"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/mixed/Hans Zimmer/Dune OST"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/mixed/notes"), tfm::file::FileError::Ok);

    ASSERT_EQ(fs.writeAtomic("/mixed/Dune (2021)/Dune (2021).mkv", toBytes("mv")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mixed/Dune (2021)/poster.jpg", toBytes("jpg")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mixed/Andor/Season 01/Andor.S01E01.mkv", toBytes("ep")), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mixed/Hans Zimmer/Dune OST/01 - Dream of Arrakis.mp3", toBytes("mp3")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mixed/notes/readme.txt", toBytes("doc")), tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/mixed", {}, {}, entries), tfm::file::FileError::Ok);

    const tfm::media::AutoIndexResult res{
        tfm::media::MediaLibraryIndexer::indexAuto(
            fs, tfm::media::MediaId{4U}, "/mixed", entries, {})};
    ASSERT_EQ(res.movies.size(), 1U);
    EXPECT_EQ(res.movies[0U].title, "Dune");
    EXPECT_EQ(res.movies[0U].artwork.size(), 1U);
    ASSERT_EQ(res.shows.size(), 1U);
    EXPECT_EQ(res.shows[0U].title, "Andor");
    ASSERT_EQ(res.songs.size(), 1U);
    EXPECT_EQ(res.songs[0U].artistName, "Hans Zimmer");
    EXPECT_EQ(res.songs[0U].albumTitle, "Dune OST");
    EXPECT_EQ(res.songs[0U].title, "Dream of Arrakis");

    // Documents-only folder produces zero media items.
    ASSERT_EQ(fs.createDirs("/docs"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/docs/readme.txt", toBytes("hello")), tfm::file::FileError::Ok);
    std::vector<tfm::file::ScannedEntry> docEntries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/docs", {}, {}, docEntries), tfm::file::FileError::Ok);
    const tfm::media::AutoIndexResult docRes{
        tfm::media::MediaLibraryIndexer::indexAuto(
            fs, tfm::media::MediaId{5U}, "/docs", docEntries, {})};
    EXPECT_TRUE(docRes.movies.empty());
    EXPECT_TRUE(docRes.shows.empty());
    EXPECT_TRUE(docRes.songs.empty());
}

TEST(MediaLibraryIndexerTests, ClassifiesExtendedArtworkSidecarsAndSubfolders) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/ext_movies/Dune (2021)/extrafanart"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/ext_movies/Dune (2021)/extrathumbs"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/Dune.2021.mkv", toBytes("vid")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/clearart.png", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/keyart.jpg", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/characterart.png", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/landscape.jpg", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/extrafanart/fanart1.jpg", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_movies/Dune (2021)/extrathumbs/thumb1.jpg", toBytes("img")),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> mEntries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/ext_movies", {}, {}, mEntries),
              tfm::file::FileError::Ok);
    const std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs, tfm::media::MediaId{10U}, "/ext_movies", mEntries, {})};
    ASSERT_EQ(movies.size(), 1U);

    bool sawClearArt{false};
    bool sawKeyArt{false};
    bool sawCharArt{false};
    bool sawThumb{false};
    bool sawExtraFanart{false};
    bool sawExtraThumbs{false};
    for (const tfm::media::ArtworkRef& art : movies[0U].artwork) {
        if (art.kind == tfm::media::ArtworkKind::ClearArt) {
            sawClearArt = true;
        } else if (art.kind == tfm::media::ArtworkKind::KeyArt) {
            sawKeyArt = true;
        } else if (art.kind == tfm::media::ArtworkKind::CharacterArt) {
            sawCharArt = true;
        } else if (art.kind == tfm::media::ArtworkKind::Thumb) {
            sawThumb = true;
        } else if (art.kind == tfm::media::ArtworkKind::ExtraFanart) {
            sawExtraFanart = true;
        } else if (art.kind == tfm::media::ArtworkKind::ExtraThumbs) {
            sawExtraThumbs = true;
        }
    }
    EXPECT_TRUE(sawClearArt);
    EXPECT_TRUE(sawKeyArt);
    EXPECT_TRUE(sawCharArt);
    EXPECT_TRUE(sawThumb);
    EXPECT_TRUE(sawExtraFanart);
    EXPECT_TRUE(sawExtraThumbs);

    ASSERT_EQ(fs.createDirs("/ext_tv/Andor/Season 01"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_tv/Andor/Season 01/Andor.S01E01.mkv", toBytes("ep")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_tv/Andor/season01-poster.jpg", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_tv/Andor/season02-fanart.jpg", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_tv/Andor/season-all-banner.jpg", toBytes("img")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/ext_tv/Andor/season03-thumb.jpg", toBytes("img")),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> tvEntries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/ext_tv", {}, {}, tvEntries),
              tfm::file::FileError::Ok);
    const std::vector<tfm::media::TvShow> shows{
        tfm::media::MediaLibraryIndexer::indexTvShows(
            fs, tfm::media::MediaId{11U}, "/ext_tv", tvEntries, {})};
    ASSERT_EQ(shows.size(), 1U);

    bool sawSeasonPoster{false};
    bool sawSeasonFanart{false};
    bool sawSeasonBanner{false};
    bool sawSeasonThumb{false};
    for (const tfm::media::ArtworkRef& art : shows[0U].artwork) {
        if (art.kind == tfm::media::ArtworkKind::SeasonPoster) {
            sawSeasonPoster = true;
        } else if (art.kind == tfm::media::ArtworkKind::SeasonFanart) {
            sawSeasonFanart = true;
        } else if (art.kind == tfm::media::ArtworkKind::SeasonBanner) {
            sawSeasonBanner = true;
        } else if (art.kind == tfm::media::ArtworkKind::SeasonThumb) {
            sawSeasonThumb = true;
        }
    }
    EXPECT_TRUE(sawSeasonPoster);
    EXPECT_TRUE(sawSeasonFanart);
    EXPECT_TRUE(sawSeasonBanner);
    EXPECT_TRUE(sawSeasonThumb);
}

} // namespace
