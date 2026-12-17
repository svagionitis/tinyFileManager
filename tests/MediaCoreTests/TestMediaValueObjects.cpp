/// @file TestMediaValueObjects.cpp
/// @brief Unit tests for MediaId, ReleaseYear, RatingScore, RuntimeMinutes, and ExternalProvider.

#include <cmath>
#include <cstdint>

#include <limits>
#include <optional>
#include <string_view>

#include <gtest/gtest.h>

#include "MediaValueObjects.h"
#include "ZeroHeapGuard.h"

namespace {

TEST(MediaValueObjects, ValidatesReleaseYearBounds) {
    EXPECT_FALSE(tfm::media::ReleaseYear::create(1887U).has_value());
    EXPECT_TRUE(tfm::media::ReleaseYear::create(1888U).has_value());
    EXPECT_TRUE(tfm::media::ReleaseYear::create(1999U).has_value());
    EXPECT_TRUE(tfm::media::ReleaseYear::create(2150U).has_value());
    EXPECT_FALSE(tfm::media::ReleaseYear::create(2151U).has_value());
}

TEST(MediaValueObjects, ValidatesRatingScoreAndRejectsNonFinite) {
    EXPECT_TRUE(tfm::media::RatingScore::create(0.0F).has_value());
    EXPECT_TRUE(tfm::media::RatingScore::create(8.7F).has_value());
    EXPECT_TRUE(tfm::media::RatingScore::create(10.0F).has_value());

    EXPECT_FALSE(tfm::media::RatingScore::create(-0.1F).has_value());
    EXPECT_FALSE(tfm::media::RatingScore::create(10.1F).has_value());
    EXPECT_FALSE(tfm::media::RatingScore::create(std::numeric_limits<float>::quiet_NaN()).has_value());
    EXPECT_FALSE(tfm::media::RatingScore::create(std::numeric_limits<float>::infinity()).has_value());
}

TEST(MediaValueObjects, ParsesProviderSlugsCaseInsensitively) {
    EXPECT_EQ(tfm::media::parseProvider("TMDB"), tfm::media::ExternalProvider::Tmdb);
    EXPECT_EQ(tfm::media::parseProvider("imdb"), tfm::media::ExternalProvider::Imdb);
    EXPECT_EQ(tfm::media::parseProvider("TvDb"), tfm::media::ExternalProvider::Tvdb);
    EXPECT_EQ(tfm::media::parseProvider("trakt"), tfm::media::ExternalProvider::Trakt);
    EXPECT_EQ(tfm::media::parseProvider("unknown"), tfm::media::ExternalProvider::Custom);
    EXPECT_EQ(tfm::media::providerSlug(tfm::media::ExternalProvider::Tmdb), "tmdb");

    const tfm::media::ExternalProvider allProviders[]{
        tfm::media::ExternalProvider::Tmdb,
        tfm::media::ExternalProvider::Imdb,
        tfm::media::ExternalProvider::Tvdb,
        tfm::media::ExternalProvider::Trakt,
        tfm::media::ExternalProvider::MusicBrainz,
        tfm::media::ExternalProvider::Discogs,
        tfm::media::ExternalProvider::Custom,
        tfm::media::ExternalProvider::Ofdb,
        tfm::media::ExternalProvider::AniDb,
        tfm::media::ExternalProvider::Mal,
        tfm::media::ExternalProvider::MdbList,
        tfm::media::ExternalProvider::Mpdb,
        tfm::media::ExternalProvider::TvMaze,
        tfm::media::ExternalProvider::AniList,
        tfm::media::ExternalProvider::Itunes,
        tfm::media::ExternalProvider::Deezer};
    tfm::test::ZeroHeapGuard guard{};
    for (const tfm::media::ExternalProvider p : allProviders) {
        const std::string_view slug{tfm::media::providerSlug(p)};
        EXPECT_FALSE(slug.empty());
        EXPECT_EQ(tfm::media::parseProvider(slug), p);
    }
    EXPECT_EQ(tfm::media::parseProvider("MyAnimeList"), tfm::media::ExternalProvider::Mal);
}

} // namespace
