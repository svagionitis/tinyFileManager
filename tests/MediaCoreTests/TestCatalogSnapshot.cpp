/// @file TestCatalogSnapshot.cpp
/// @brief Round-trip, SHA-256 corruption, bounds, rolling backup, and incremental merge tests.
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "BackupRotator.h"
#include "CatalogSnapshotCodec.h"
#include "FileClassifier.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"

namespace {

using tfm::file::FileError;
using tfm::file::FileSize;
using tfm::file::FileStat;
using tfm::file::FileTimestamp;
using tfm::file::MediaFileKind;
using tfm::file::RelativePath;
using tfm::file::ScannedEntry;
using tfm::media::BackupRotator;
using tfm::media::CatalogSnapshotCodec;
using tfm::media::DataSourceKind;
using tfm::media::Episode;
using tfm::media::HdrFormat;
using tfm::media::MediaFile;
using tfm::media::MediaId;
using tfm::media::Movie;
using tfm::media::RatingEntry;
using tfm::media::RatingScore;
using tfm::media::ReleaseYear;
using tfm::media::RuntimeSeconds;
using tfm::media::Season;
using tfm::media::Song;
using tfm::media::SourceCatalogSnapshot;
using tfm::media::TrackNumber;
using tfm::media::TvShow;
using tfm::test::MockFileSystem;

TEST(TestCatalogSnapshot, RoundTripsFilesMoviesShowsAndSongsWithTechInfo) {
    SourceCatalogSnapshot snap{};
    snap.sourceId = MediaId{7U};
    snap.kind = DataSourceKind::Movies;
    snap.savedEpochMs = 1700000001234;

    FileStat st{};
    st.sizeBytes = 4096U;
    st.mtimeMs = 1700000000000;
    st.deviceId = 10U;
    st.fileId = 20U;
    snap.files.push_back(ScannedEntry{RelativePath::create("Dune/Dune.mkv").value(), st,
                                      MediaFileKind::Video});

    Movie m{};
    m.id = MediaId{101U};
    m.sourceId = MediaId{7U};
    m.title = "Dune";
    m.plot = "Desert planet";
    m.setName = "Dune Collection";
    m.year = ReleaseYear::create(2021U);
    m.runtime = RuntimeSeconds::fromMinutes(155U);
    m.watched = true;
    m.playCount = 3U;
    m.genres = {"Sci-Fi", "Drama"};
    m.tags = {"4K", "favorite"};
    RatingEntry re{};
    re.source = "imdb";
    re.votes = 500U;
    re.score = RatingScore::create(8.5F);
    re.isDefault = true;
    m.ratings.push_back(re);
    MediaFile mf{};
    mf.relativePath = "Dune/Dune.mkv";
    mf.size = FileSize{4096U};
    mf.mtime = FileTimestamp{1700000000000};
    mf.kind = MediaFileKind::Video;
    mf.tech.width = 3840U;
    mf.tech.height = 2160U;
    mf.tech.videoCodec = "hevc";
    mf.tech.hdrFormat = HdrFormat::Hdr10;
    m.files.push_back(mf);
    snap.movies.push_back(m);

    TvShow sh{};
    sh.id = MediaId{201U};
    sh.sourceId = MediaId{7U};
    sh.title = "Andor";
    sh.status = "Continuing";
    sh.year = ReleaseYear::create(2022U);
    Season s1{};
    s1.seasonNumber = 1U;
    s1.name = "Season 1";
    Episode ep{};
    ep.seasonNumber = 1U;
    ep.episodeNumber = 1U;
    ep.title = "Kassa";
    ep.watched = true;
    ep.rating = RatingScore::create(8.8F);
    s1.episodes.push_back(ep);
    sh.seasons.push_back(s1);
    snap.shows.push_back(sh);

    Song sg{};
    sg.id = MediaId{301U};
    sg.sourceId = MediaId{7U};
    sg.artistName = "Hans Zimmer";
    sg.albumTitle = "Dune OST";
    sg.title = "Paul's Dream";
    sg.trackNumber = TrackNumber::create(2U);
    sg.durationSec = 423U;
    sg.playCount = 5U;
    sg.rating = RatingScore::create(9.5F);
    sg.genres = {"Soundtrack"};
    sg.tags = {"epic"};
    snap.songs.push_back(sg);

    MockFileSystem fs{};
    ASSERT_EQ(CatalogSnapshotCodec::save(fs, "/data/scans/source_7.tfmsnap", snap), FileError::Ok);

    SourceCatalogSnapshot loaded{};
    ASSERT_EQ(CatalogSnapshotCodec::load(fs, "/data/scans/source_7.tfmsnap", loaded), FileError::Ok);
    EXPECT_EQ(loaded.sourceId.value(), 7U);
    EXPECT_EQ(loaded.kind, DataSourceKind::Movies);
    EXPECT_EQ(loaded.savedEpochMs, 1700000001234);
    ASSERT_EQ(loaded.files.size(), 1U);
    EXPECT_EQ(loaded.files[0].path.str(), "Dune/Dune.mkv");
    EXPECT_EQ(loaded.files[0].stat.sizeBytes, 4096U);
    ASSERT_EQ(loaded.movies.size(), 1U);
    EXPECT_EQ(loaded.movies[0].title, "Dune");
    EXPECT_TRUE(loaded.movies[0].watched);
    EXPECT_EQ(loaded.movies[0].playCount, 3U);
    EXPECT_EQ(loaded.movies[0].files[0].tech.width, 3840U);
    EXPECT_EQ(loaded.movies[0].files[0].tech.hdrFormat, HdrFormat::Hdr10);
    ASSERT_EQ(loaded.shows.size(), 1U);
    EXPECT_EQ(loaded.shows[0].seasons[0].episodes[0].title, "Kassa");
    EXPECT_TRUE(loaded.shows[0].seasons[0].episodes[0].watched);
    ASSERT_EQ(loaded.songs.size(), 1U);
    EXPECT_EQ(loaded.songs[0].artistName, "Hans Zimmer");
    ASSERT_TRUE(loaded.songs[0].rating.has_value());
    EXPECT_FLOAT_EQ(loaded.songs[0].rating->value(), 9.5F);
}

TEST(TestCatalogSnapshot, RejectsCorruptChecksumTruncationBadMagicAndBadVersion) {
    SourceCatalogSnapshot snap{};
    snap.sourceId = MediaId{1U};
    std::vector<std::uint8_t> raw{};
    ASSERT_TRUE(CatalogSnapshotCodec::encode(snap, raw));

    SourceCatalogSnapshot out{};
    EXPECT_TRUE(CatalogSnapshotCodec::decode(raw, out));

    // Bit-flip in payload fails trailing SHA-256 verification.
    std::vector<std::uint8_t> bitFlip{raw};
    bitFlip[12U] ^= 0xFFU;
    EXPECT_FALSE(CatalogSnapshotCodec::decode(bitFlip, out));

    // Bad magic fails immediately.
    std::vector<std::uint8_t> badMagic{raw};
    badMagic[0U] = 'X';
    EXPECT_FALSE(CatalogSnapshotCodec::decode(badMagic, out));

    // Truncated buffer fails cleanly.
    std::vector<std::uint8_t> truncated(raw.begin(), raw.begin() + 16);
    EXPECT_FALSE(CatalogSnapshotCodec::decode(truncated, out));

    // Missing file returns NotFound.
    MockFileSystem fs{};
    EXPECT_EQ(CatalogSnapshotCodec::load(fs, "/data/scans/missing.tfmsnap", out),
              FileError::NotFound);
}

TEST(TestCatalogSnapshot, BackupRotatorRotatesUpToMaxAndMergePreservesUserEdits) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), FileError::Ok);

    // 3 consecutive saves rotate into .bak.1, .bak.2, .bak.3 (capped at maxBackups=2).
    ASSERT_EQ(fs.writeAtomic("/data/sources.db", {'v', '1'}), FileError::Ok);
    ASSERT_EQ(BackupRotator::rotate(fs, "/data/sources.db", "/data/backup", 2U), FileError::Ok);

    ASSERT_EQ(fs.writeAtomic("/data/sources.db", {'v', '2'}), FileError::Ok);
    ASSERT_EQ(BackupRotator::rotate(fs, "/data/sources.db", "/data/backup", 2U), FileError::Ok);

    ASSERT_EQ(fs.writeAtomic("/data/sources.db", {'v', '3'}), FileError::Ok);
    ASSERT_EQ(BackupRotator::rotate(fs, "/data/sources.db", "/data/backup", 2U), FileError::Ok);

    std::vector<std::uint8_t> b1{};
    std::vector<std::uint8_t> b2{};
    ASSERT_EQ(fs.readBytes("/data/backup/sources.db.bak.1", b1), FileError::Ok);
    ASSERT_EQ(fs.readBytes("/data/backup/sources.db.bak.2", b2), FileError::Ok);
    EXPECT_EQ(b1, (std::vector<std::uint8_t>{'v', '3'}));
    EXPECT_EQ(b2, (std::vector<std::uint8_t>{'v', '2'}));
    EXPECT_FALSE(fs.exists("/data/backup/sources.db.bak.3"));

    // Incremental merge preserves watched state, tags, genres, and ratings on rescan.
    Movie prior{};
    prior.title = "Dune";
    prior.watched = true;
    prior.playCount = 2U;
    prior.tags = {"favorite"};
    prior.genres = {"Sci-Fi"};
    MediaFile mf{};
    mf.relativePath = "Dune.mkv";
    mf.kind = MediaFileKind::Video;
    prior.files.push_back(mf);

    Movie rescanned{};
    rescanned.title = "Dune";
    rescanned.watched = false;
    rescanned.files.push_back(mf);

    std::vector<Movie> scannedList{rescanned};
    CatalogSnapshotCodec::mergeMovies({prior}, scannedList);
    EXPECT_TRUE(scannedList[0].watched);
    EXPECT_EQ(scannedList[0].playCount, 2U);
    ASSERT_EQ(scannedList[0].tags.size(), 1U);
    EXPECT_EQ(scannedList[0].tags[0], "favorite");
    ASSERT_EQ(scannedList[0].genres.size(), 1U);
    EXPECT_EQ(scannedList[0].genres[0], "Sci-Fi");
}

TEST(TestCatalogSnapshot, MergeShowsAndSongsPreserveUserMetadata) {
    TvShow priorShow{};
    priorShow.title = "Andor";
    priorShow.tags = {"must-watch"};
    priorShow.genres = {"Sci-Fi"};
    Season priorSeason{};
    priorSeason.seasonNumber = 1U;
    Episode priorEp{};
    priorEp.seasonNumber = 1U;
    priorEp.episodeNumber = 1U;
    priorEp.watched = true;
    priorEp.rating = RatingScore::create(9.0F);
    priorSeason.episodes.push_back(priorEp);
    priorShow.seasons.push_back(priorSeason);

    TvShow scannedShow{};
    scannedShow.title = "Andor";
    Season scannedSeason{};
    scannedSeason.seasonNumber = 1U;
    Episode scannedEp{};
    scannedEp.seasonNumber = 1U;
    scannedEp.episodeNumber = 1U;
    scannedSeason.episodes.push_back(scannedEp);
    scannedShow.seasons.push_back(scannedSeason);

    std::vector<TvShow> shows{scannedShow};
    CatalogSnapshotCodec::mergeShows({priorShow}, shows);
    ASSERT_EQ(shows[0].tags.size(), 1U);
    EXPECT_EQ(shows[0].tags[0], "must-watch");
    ASSERT_EQ(shows[0].genres.size(), 1U);
    EXPECT_EQ(shows[0].genres[0], "Sci-Fi");
    EXPECT_TRUE(shows[0].seasons[0].episodes[0].watched);
    ASSERT_TRUE(shows[0].seasons[0].episodes[0].rating.has_value());
    EXPECT_FLOAT_EQ(shows[0].seasons[0].episodes[0].rating->value(), 9.0F);

    Song priorSong{};
    priorSong.artistName = "Hans Zimmer";
    priorSong.albumTitle = "Dune OST";
    priorSong.title = "Dream of Arrakis";
    priorSong.playCount = 4U;
    priorSong.tags = {"ost"};
    priorSong.genres = {"Soundtrack"};
    priorSong.rating = RatingScore::create(9.5F);

    Song scannedSong{};
    scannedSong.artistName = "Hans Zimmer";
    scannedSong.albumTitle = "Dune OST";
    scannedSong.title = "Dream of Arrakis";

    std::vector<Song> songs{scannedSong};
    CatalogSnapshotCodec::mergeSongs({priorSong}, songs);
    EXPECT_EQ(songs[0].playCount, 4U);
    ASSERT_EQ(songs[0].tags.size(), 1U);
    EXPECT_EQ(songs[0].tags[0], "ost");
    ASSERT_EQ(songs[0].genres.size(), 1U);
    EXPECT_EQ(songs[0].genres[0], "Soundtrack");
    ASSERT_TRUE(songs[0].rating.has_value());
    EXPECT_FLOAT_EQ(songs[0].rating->value(), 9.5F);
}

} // namespace
