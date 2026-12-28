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

TEST(MediaValueObjects, ValidatesRuntimeSecondsAndRoundsMinutesBoundaries) {
    EXPECT_FALSE(tfm::media::RuntimeSeconds::create(
        tfm::media::RuntimeSeconds::kMaxSeconds + 1U).has_value());
    EXPECT_FALSE(tfm::media::RuntimeSeconds::fromMinutes(
        static_cast<std::uint16_t>(tfm::media::RuntimeSeconds::kMaxMinutes + 1U)).has_value());

    const auto zero{tfm::media::RuntimeSeconds::create(0U)};
    ASSERT_TRUE(zero.has_value());
    EXPECT_EQ(zero->value(), 0U);
    EXPECT_EQ(zero->toMinutes(), 0U);

    const auto twoSec{tfm::media::RuntimeSeconds::create(2U)};
    ASSERT_TRUE(twoSec.has_value());
    EXPECT_EQ(twoSec->value(), 2U);
    EXPECT_EQ(twoSec->toMinutes(), 0U);

    const auto twentyNine{tfm::media::RuntimeSeconds::create(29U)};
    ASSERT_TRUE(twentyNine.has_value());
    EXPECT_EQ(twentyNine->toMinutes(), 0U);

    const auto thirty{tfm::media::RuntimeSeconds::create(30U)};
    ASSERT_TRUE(thirty.has_value());
    EXPECT_EQ(thirty->toMinutes(), 1U);

    const auto fromMin{tfm::media::RuntimeSeconds::fromMinutes(136U)};
    ASSERT_TRUE(fromMin.has_value());
    EXPECT_EQ(fromMin->value(), 8160U);
    EXPECT_EQ(fromMin->toMinutes(), 136U);

    const auto maxSec{tfm::media::RuntimeSeconds::create(tfm::media::RuntimeSeconds::kMaxSeconds)};
    ASSERT_TRUE(maxSec.has_value());
    EXPECT_EQ(maxSec->toMinutes(), tfm::media::RuntimeSeconds::kMaxMinutes);
}

TEST(MediaValueObjects, FormatsHmsEdgeCasesWithoutHeapAllocation) {
    EXPECT_EQ(tfm::media::formatHms(0U), "00:00:00");
    EXPECT_EQ(tfm::media::formatHms(1U), "00:00:01");
    EXPECT_EQ(tfm::media::formatHms(2U), "00:00:02");
    EXPECT_EQ(tfm::media::formatHms(59U), "00:00:59");
    EXPECT_EQ(tfm::media::formatHms(60U), "00:01:00");
    EXPECT_EQ(tfm::media::formatHms(65U), "00:01:05");
    EXPECT_EQ(tfm::media::formatHms(3599U), "00:59:59");
    EXPECT_EQ(tfm::media::formatHms(3600U), "01:00:00");
    EXPECT_EQ(tfm::media::formatHms(8160U), "02:16:00");
    EXPECT_EQ(tfm::media::formatHms(360000U), "100:00:00");
    EXPECT_EQ(tfm::media::formatHms(tfm::media::RuntimeSeconds::kMaxSeconds), "1000:00:00");

    // Boundary / fault-injection checks on the buffer overload.
    char tiny[8]{};
    EXPECT_EQ(tfm::media::formatDurationHms(0U, nullptr, 16U), 0U);
    EXPECT_EQ(tfm::media::formatDurationHms(0U, tiny, sizeof(tiny)), 0U);
    char exact9[9]{};
    EXPECT_EQ(tfm::media::formatDurationHms(360000U, exact9, sizeof(exact9)), 0U);

    char buf[16]{};
    tfm::test::ZeroHeapGuard guard{};
    const std::size_t n{tfm::media::formatDurationHms(3661U, buf, sizeof(buf))};
    EXPECT_EQ(n, 8U);
    EXPECT_STREQ(buf, "01:01:01");
    EXPECT_EQ(guard.allocCount(), 0U);
}

} // namespace
