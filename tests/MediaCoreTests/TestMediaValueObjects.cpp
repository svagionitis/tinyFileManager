/// @file TestMediaValueObjects.cpp
/// @brief Unit tests for MediaId, ReleaseYear, RatingScore, RuntimeMinutes, and ExternalProvider.

#include <cmath>
#include <cstdint>

#include <limits>
#include <optional>

#include <gtest/gtest.h>

#include "MediaValueObjects.h"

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
}

} // namespace
