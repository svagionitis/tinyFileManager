/// @file TestBulkEditorAndBatch.cpp
/// @brief Zero-heap, MC/DC, edge-case, and cancellation tests for BulkMetadataEditor and BatchMediaRunner.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "BatchMediaRunner.h"
#include "BulkMetadataEditor.h"
#include "CancelToken.h"
#include "FileClassifier.h"
#include "FileTypes.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "NfoCodec.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::CancelToken;
using tfm::file::FileError;
using tfm::file::MediaFileKind;
using tfm::media::BatchMediaRunner;
using tfm::media::BatchRunResult;
using tfm::media::BulkEditPatch;
using tfm::media::BulkEditReport;
using tfm::media::BulkMetadataEditor;
using tfm::media::Episode;
using tfm::media::ListEditMode;
using tfm::media::MediaFile;
using tfm::media::Movie;
using tfm::media::NfoCodec;
using tfm::media::RatingEdit;
using tfm::media::RatingScore;
using tfm::media::ReleaseYear;
using tfm::media::Season;
using tfm::media::Song;
using tfm::media::TvShow;
using tfm::media::WatchedEdit;
using tfm::test::MockFileSystem;

TEST(TestBulkEditorAndBatch, IsNoOpIsZeroHeapAndTokenParserDeduplicatesCaseInsensitively) {
    BulkEditPatch emptyPatch{};
    BulkEditPatch setNoScore{};
    setNoScore.ratingEdit = RatingEdit::Set;

    BulkEditPatch activePatch{};
    activePatch.watchedEdit = WatchedEdit::MarkWatched;

    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(BulkMetadataEditor::isNoOp(emptyPatch));
        EXPECT_TRUE(BulkMetadataEditor::isNoOp(setNoScore));
        EXPECT_FALSE(BulkMetadataEditor::isNoOp(activePatch));
    }

    const std::vector<std::string> tokens{
        BulkMetadataEditor::parseTokenList(" Sci-Fi , , drama;SCI-FI ; Action \t ")};
    ASSERT_EQ(tokens.size(), 3U);
    EXPECT_EQ(tokens[0], "Sci-Fi");
    EXPECT_EQ(tokens[1], "drama");
    EXPECT_EQ(tokens[2], "Action");
}

TEST(TestBulkEditorAndBatch, AppliesMoviesShowsEpisodesAndSongsWithDedupAndBoundsGuards) {
    Movie m1{};
    m1.title = "Dune";
    m1.genres = {"Sci-Fi"};
    m1.tags = {"4K", "HDR"};
    m1.watched = false;

    Movie m2{};
    m2.title = "Arrival";
    m2.genres = {"Drama"};
    m2.watched = true;
    m2.playCount = 2U;

    std::vector<Movie> movies{m1, m2};

    BulkEditPatch patch{};
    patch.genresMode = ListEditMode::Add;
    patch.genres = {"sci-fi", "Adventure"};
    patch.tagsMode = ListEditMode::Remove;
    patch.tags = {"hdr"};
    patch.watchedEdit = WatchedEdit::MarkWatched;
    patch.ratingEdit = RatingEdit::Set;
    patch.ratingSource = "imdb";
    patch.ratingScore = RatingScore::create(8.5F);
    patch.ratingVotes = 100U;

    // Duplicate index 0 and out-of-range index 99 are safely deduplicated/ignored.
    const BulkEditReport rep{BulkMetadataEditor::applyMovies(movies, {0U, 0U, 99U}, patch)};
    EXPECT_EQ(rep.itemsEvaluated, 1U);
    EXPECT_EQ(rep.itemsModified, 1U);
    EXPECT_EQ(rep.fieldsChanged, 4U);

    ASSERT_EQ(movies[0].genres.size(), 2U);
    EXPECT_EQ(movies[0].genres[0], "Sci-Fi");
    EXPECT_EQ(movies[0].genres[1], "Adventure");
    ASSERT_EQ(movies[0].tags.size(), 1U);
    EXPECT_EQ(movies[0].tags[0], "4K");
    EXPECT_TRUE(movies[0].watched);
    EXPECT_EQ(movies[0].playCount, 1U);
    ASSERT_EQ(movies[0].ratings.size(), 1U);
    EXPECT_EQ(movies[0].ratings[0].source, "imdb");
    EXPECT_FLOAT_EQ(movies[0].ratings[0].score->value(), 8.5F);

    // Movie 1 untouched.
    EXPECT_EQ(movies[1].genres.size(), 1U);
    EXPECT_EQ(movies[1].playCount, 2U);

    // TvShow watched cascade to episodes + Replace genres + Clear ratings.
    TvShow show{};
    show.title = "Andor";
    show.genres = {"Old"};
    Season s1{};
    s1.seasonNumber = 1U;
    Episode ep1{};
    ep1.title = "Kassa";
    ep1.watched = false;
    s1.episodes.push_back(ep1);
    show.seasons.push_back(s1);

    BulkEditPatch showPatch{};
    showPatch.genresMode = ListEditMode::Replace;
    showPatch.genres = {"Sci-Fi", "Thriller"};
    showPatch.watchedEdit = WatchedEdit::MarkWatched;
    showPatch.cascadeWatchedToEpisodes = true;

    std::size_t showFields{0U};
    ASSERT_TRUE(BulkMetadataEditor::applyShow(show, showPatch, showFields));
    EXPECT_EQ(showFields, 2U);
    ASSERT_EQ(show.genres.size(), 2U);
    EXPECT_TRUE(show.seasons[0].episodes[0].watched);

    // Song bulk edit (tags + rating + playCount).
    Song song{};
    song.title = "Time";
    BulkEditPatch songPatch{};
    songPatch.tagsMode = ListEditMode::Add;
    songPatch.tags = {"soundtrack"};
    songPatch.ratingEdit = RatingEdit::Set;
    songPatch.ratingScore = RatingScore::create(9.0F);
    std::size_t songFields{0U};
    ASSERT_TRUE(BulkMetadataEditor::applySong(song, songPatch, songFields));
    EXPECT_EQ(songFields, 2U);
    ASSERT_EQ(song.tags.size(), 1U);
    ASSERT_TRUE(song.rating.has_value());
    EXPECT_FLOAT_EQ(song.rating->value(), 9.0F);
}

TEST(TestBulkEditorAndBatch, BatchRunnerWritesNfosRenamesAndHonorsCancellation) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/a.mkv", {1U, 2U, 3U}), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/movies/b.mkv", {4U, 5U, 6U}), FileError::Ok);

    Movie m1{};
    m1.title = "Dune";
    m1.year = ReleaseYear::create(2021U);
    m1.genres = {"Sci-Fi"};
    m1.watched = true;
    MediaFile f1{};
    f1.relativePath = "a.mkv";
    f1.kind = MediaFileKind::Video;
    m1.files.push_back(f1);

    Movie m2{};
    m2.title = "Arrival";
    m2.year = ReleaseYear::create(2016U);
    MediaFile f2{};
    f2.relativePath = "b.mkv";
    f2.kind = MediaFileKind::Video;
    m2.files.push_back(f2);

    // 1. Atomic NFO rewrite for both movies.
    CancelToken cancel{};
    std::size_t progressCalls{0U};
    const BatchRunResult nfoRes{BatchMediaRunner::writeMovieNfos(
        fs, "/movies", {m1, m2}, cancel,
        [&progressCalls](std::size_t, std::size_t, std::string_view) { ++progressCalls; })};
    EXPECT_EQ(nfoRes.succeeded, 2U);
    EXPECT_EQ(nfoRes.failed, 0U);
    EXPECT_FALSE(nfoRes.canceled);
    EXPECT_EQ(progressCalls, 2U);
    ASSERT_TRUE(fs.exists("/movies/a.nfo"));
    ASSERT_TRUE(fs.exists("/movies/b.nfo"));

    std::vector<std::uint8_t> rawNfo{};
    ASSERT_EQ(fs.readBytes("/movies/a.nfo", rawNfo), FileError::Ok);
    Movie parsed{};
    ASSERT_EQ(NfoCodec::parseMovieNfo(
                  std::string_view{reinterpret_cast<const char*>(rawNfo.data()), rawNfo.size()},
                  parsed),
              tfm::media::XmlError::Ok);
    EXPECT_EQ(parsed.title, "Dune");
    ASSERT_EQ(parsed.genres.size(), 1U);
    EXPECT_EQ(parsed.genres[0], "Sci-Fi");

    // 2. Cooperative cancellation stops before item 2.
    tfm::file::CancelSource midCancel{};
    const BatchRunResult cancelRes{BatchMediaRunner::writeMovieNfos(
        fs, "/movies", {m1, m2}, midCancel.token(),
        [&midCancel](std::size_t done, std::size_t, std::string_view) {
            if (done == 1U) {
                midCancel.cancel();
            }
        })};
    EXPECT_TRUE(cancelRes.canceled);
    EXPECT_EQ(cancelRes.succeeded, 1U);

    // 3. Batch rename dry-run leaves files untouched; apply renames both.
    const BatchRunResult dryRes{BatchMediaRunner::renameMovies(
        fs, "/movies", {m1, m2}, "${title} (${year})", false, cancel)};
    EXPECT_EQ(dryRes.succeeded, 2U);
    EXPECT_TRUE(fs.exists("/movies/a.mkv"));

    const BatchRunResult applyRes{BatchMediaRunner::renameMovies(
        fs, "/movies", {m1, m2}, "${title} (${year})", true, cancel)};
    EXPECT_EQ(applyRes.succeeded, 2U);
    EXPECT_TRUE(fs.exists("/movies/Dune (2021).mkv"));
    EXPECT_TRUE(fs.exists("/movies/Arrival (2016).mkv"));

    // 4. Dialect-specific batch NFO write (Jellyfin with lockdata=true).
    m1.externalIds = {{"tt1160419", tfm::media::ExternalProvider::Imdb, true}};
    const tfm::media::NfoWriteOpts jfOpts{tfm::media::NfoDialect::Jellyfin, true, true};
    const BatchRunResult jfRes{
        BatchMediaRunner::writeMovieNfos(fs, "/movies", {m1}, cancel, {}, jfOpts)};
    EXPECT_EQ(jfRes.succeeded, 1U);
    std::vector<std::uint8_t> jfBytes{};
    ASSERT_EQ(fs.readBytes("/movies/a.nfo", jfBytes), FileError::Ok);
    const std::string jfStr{reinterpret_cast<const char*>(jfBytes.data()), jfBytes.size()};
    EXPECT_NE(jfStr.find("<lockdata>true</lockdata>"), std::string::npos);
    EXPECT_NE(jfStr.find("<imdbid>tt1160419</imdbid>"), std::string::npos);

    // 5. Batch rename with journalPath blocks when an unrecovered journal exists, then succeeds once cleared.
    ASSERT_EQ(fs.writeAtomic("/movies/j1.mkv", {1U}), FileError::Ok);
    Movie jm{};
    jm.title = "Heat";
    jm.year = ReleaseYear::create(1995U);
    tfm::media::MediaFile jmf{};
    jmf.relativePath = "j1.mkv";
    jmf.kind = tfm::file::MediaFileKind::Video;
    jm.files.push_back(jmf);
    const std::string jPath{"/batch_cfg/rename_journal.json"};
    ASSERT_EQ(fs.createDirs("/batch_cfg"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic(jPath, {0x54U}), FileError::Ok);

    const BatchRunResult blocked{
        BatchMediaRunner::renameMovies(fs, "/movies", {jm}, "${title} (${year})", true, cancel, {}, jPath)};
    EXPECT_EQ(blocked.failed, 1U);
    EXPECT_EQ(blocked.succeeded, 0U);
    EXPECT_TRUE(fs.exists("/movies/j1.mkv"));
    EXPECT_TRUE(fs.exists(jPath));

    ASSERT_EQ(fs.removeFile(jPath), FileError::Ok);
    const BatchRunResult okBatch{
        BatchMediaRunner::renameMovies(fs, "/movies", {jm}, "${title} (${year})", true, cancel, {}, jPath)};
    EXPECT_EQ(okBatch.succeeded, 1U);
    EXPECT_EQ(okBatch.failed, 0U);
    EXPECT_TRUE(fs.exists("/movies/Heat (1995).mkv"));
    EXPECT_FALSE(fs.exists(jPath));
}

TEST(TestBulkEditorAndBatch, BatchRunnerWritesShowNfosAndRenamesEpisodes) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/tv/Andor/Season 01"), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Andor/Season 01/ep1.mkv", {1U, 2U}), FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/tv/Andor/Season 01/ep1.en.srt", {3U}), FileError::Ok);

    tfm::media::TvShow show{};
    show.title = "Andor";
    show.year = ReleaseYear::create(2022U);
    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    tfm::media::Episode ep1{};
    ep1.seasonNumber = 1U;
    ep1.episodeNumber = 1U;
    ep1.title = "Kassa";
    MediaFile vf{};
    vf.relativePath = "Andor/Season 01/ep1.mkv";
    vf.kind = MediaFileKind::Video;
    MediaFile sf{};
    sf.relativePath = "Andor/Season 01/ep1.en.srt";
    sf.kind = MediaFileKind::Subtitle;
    ep1.files = {vf, sf};
    tfm::media::Episode noFileEp{};
    noFileEp.seasonNumber = 1U;
    noFileEp.episodeNumber = 2U;
    noFileEp.title = "Missing";
    s1.episodes = {ep1, noFileEp};
    show.seasons = {s1};

    // 1. writeShowNfos places tvshow.nfo at show root (lifted out of Season 01) and ep1.nfo beside video.
    CancelToken cancel{};
    const BatchRunResult nfoRes{BatchMediaRunner::writeShowNfos(fs, "/tv", {show}, cancel)};
    EXPECT_EQ(nfoRes.totalItems, 2U);
    EXPECT_EQ(nfoRes.succeeded, 2U);
    EXPECT_EQ(nfoRes.failed, 0U);
    EXPECT_TRUE(fs.exists("/tv/Andor/tvshow.nfo"));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/ep1.nfo"));

    // 2. renameEpisodes dry-run does not mutate files.
    const BatchRunResult dry{
        BatchMediaRunner::renameEpisodes(fs, "/tv", {show}, "", false, cancel)};
    EXPECT_EQ(dry.succeeded, 1U);
    EXPECT_EQ(dry.failed, 1U); // noFileEp has no video file
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/ep1.mkv"));

    // 3. Invalid template fails cleanly without mutating files.
    const BatchRunResult badTpl{
        BatchMediaRunner::renameEpisodes(fs, "/tv", {show}, "${bogus}", true, cancel)};
    EXPECT_EQ(badTpl.succeeded, 0U);
    EXPECT_EQ(badTpl.failed, 2U);
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/ep1.mkv"));

    // 4. Live apply with default template renames video and couples subtitle sidecar.
    const BatchRunResult apply{
        BatchMediaRunner::renameEpisodes(fs, "/tv", {show}, "", true, cancel)};
    EXPECT_EQ(apply.succeeded, 1U);
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/Andor - S01E01 - Kassa.mkv"));
    EXPECT_TRUE(fs.exists("/tv/Andor/Season 01/Andor - S01E01 - Kassa.en.srt"));

    // 5. Pre-canceled token aborts immediately.
    tfm::file::CancelSource cs{};
    cs.cancel();
    const BatchRunResult canceled{BatchMediaRunner::writeShowNfos(fs, "/tv", {show}, cs.token())};
    EXPECT_TRUE(canceled.canceled);
    EXPECT_EQ(canceled.succeeded, 0U);
}

} // namespace
