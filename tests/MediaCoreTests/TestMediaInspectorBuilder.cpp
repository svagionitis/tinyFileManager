/// @file TestMediaInspectorBuilder.cpp
/// @brief Unit, security, and edge-case tests for MediaInspectorBuilder.
#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "MediaEntities.h"
#include "MediaInspectorBuilder.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"

namespace {

TEST(MediaInspectorBuilderTests, BuildsMovieSnapshotWithArtworkLinksAndActors) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/The Matrix (1999)/.actors"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/The Matrix (1999)/poster.jpg", {1U, 2U}),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/The Matrix (1999)/fanart.jpg", {3U, 4U}),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/The Matrix (1999)/.actors/Keanu_Reeves.jpg", {5U}),
              tfm::file::FileError::Ok);

    tfm::media::Movie movie{};
    movie.title = "The Matrix";
    movie.year = tfm::media::ReleaseYear::create(1999U);
    movie.runtime = tfm::media::RuntimeSeconds::fromMinutes(136U);
    movie.certification = "R";
    movie.externalIds.push_back({"tt0133093", tfm::media::ExternalProvider::Imdb, true});
    movie.externalIds.push_back({"603", tfm::media::ExternalProvider::Tmdb, false});
    movie.artwork.push_back({"The Matrix (1999)/poster.jpg", tfm::media::ArtworkKind::Poster});
    movie.artwork.push_back({"The Matrix (1999)/fanart.jpg", tfm::media::ArtworkKind::Fanart});
    movie.cast.push_back({"Keanu Reeves", "Neo", ""});
    movie.cast.push_back({"Laurence Fishburne", "Morpheus", "https://example.com/remote.jpg"});

    tfm::media::MediaFile vf{};
    vf.relativePath = "The Matrix (1999)/matrix.mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    movie.files.push_back(vf);

    const tfm::media::InspectorViewData data{
        tfm::media::MediaInspectorBuilder::fromMovie(movie, "/lib", &fs)};

    EXPECT_EQ(data.heading, "The Matrix");
    EXPECT_EQ(data.subheading, "1999 | R | 02:16:00");
    EXPECT_EQ(data.posterPath, "/lib/The Matrix (1999)/poster.jpg");
    EXPECT_EQ(data.fanartPath, "/lib/The Matrix (1999)/fanart.jpg");
    EXPECT_EQ(data.primaryMediaPath, "/lib/The Matrix (1999)/matrix.mkv");
    EXPECT_EQ(data.mediaFolderPath, "/lib/The Matrix (1999)");
    ASSERT_EQ(data.externalLinks.size(), 2U);
    EXPECT_EQ(data.externalLinks[0U].url, "https://www.imdb.com/title/tt0133093/");
    EXPECT_EQ(data.externalLinks[1U].url, "https://www.themoviedb.org/movie/603");
    ASSERT_EQ(data.castCards.size(), 2U);
    EXPECT_EQ(data.castCards[0U].thumbPath, "/lib/The Matrix (1999)/.actors/Keanu_Reeves.jpg");
    EXPECT_TRUE(data.castCards[1U].thumbPath.empty());
}

TEST(MediaInspectorBuilderTests, RejectsMaliciousAndMalformedExternalIds) {
    tfm::media::ExternalLink link{};
    EXPECT_FALSE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"javascript:alert(1)", tfm::media::ExternalProvider::Imdb, false}, false, link));
    EXPECT_FALSE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"tt123/evil", tfm::media::ExternalProvider::Imdb, false}, false, link));
    EXPECT_FALSE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"123?x=1", tfm::media::ExternalProvider::Tmdb, false}, false, link));
    EXPECT_FALSE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"", tfm::media::ExternalProvider::Tvdb, false}, true, link));
    EXPECT_FALSE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"bad id!", tfm::media::ExternalProvider::Tvdb, false}, true, link));

    EXPECT_TRUE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"81189", tfm::media::ExternalProvider::Tvdb, false}, true, link));
    EXPECT_EQ(link.url, "https://thetvdb.com/series/81189");
    EXPECT_TRUE(tfm::media::MediaInspectorBuilder::buildExternalLink(
        {"1396", tfm::media::ExternalProvider::Tmdb, false}, true, link));
    EXPECT_EQ(link.url, "https://www.themoviedb.org/tv/1396");
}

TEST(MediaInspectorBuilderTests, CapsCastListAndHandlesSongAndEmptyEntities) {
    tfm::media::Movie movie{};
    movie.title = "Big Cast";
    for (std::size_t i{0U}; i < 30U; ++i) {
        movie.cast.push_back({"Actor " + std::to_string(i), "Role", ""});
    }
    const tfm::media::InspectorViewData mData{
        tfm::media::MediaInspectorBuilder::fromMovie(movie, "/lib", nullptr)};
    EXPECT_EQ(mData.castCards.size(), tfm::media::MediaInspectorBuilder::kMaxCastCards);
    EXPECT_TRUE(mData.primaryMediaPath.empty());
    EXPECT_FALSE(mData.detailsText.empty());

    tfm::media::Song song{};
    song.title = "Time";
    song.artistName = "Pink Floyd";
    song.albumTitle = "Dark Side";
    song.year = tfm::media::ReleaseYear::create(1973U);
    song.file.relativePath = "Music/time.flac";
    const tfm::media::InspectorViewData sData{
        tfm::media::MediaInspectorBuilder::fromSong(song, "/lib", nullptr)};
    EXPECT_EQ(sData.heading, "Time");
    EXPECT_EQ(sData.subheading, "Pink Floyd - Dark Side (1973)");
    EXPECT_EQ(sData.primaryMediaPath, "/lib/Music/time.flac");
    EXPECT_TRUE(sData.castCards.empty());
}

} // namespace
