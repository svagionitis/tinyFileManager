/// @file TestScraperValueObjects.cpp
/// @brief MC/DC boundary and redaction tests for ScraperValueObjects and ScraperRegistry.

#include <limits>
#include <string>

#include <gtest/gtest.h>

#include "ScraperRegistry.h"
#include "ScraperUtils.h"
#include "ScraperValueObjects.h"

namespace {

TEST(ScraperValueObjects, ValidatesScraperIdMcdcVectors) {
    EXPECT_TRUE(tfm::scraper::ScraperId::create("tmdb").has_value());
    EXPECT_TRUE(tfm::scraper::ScraperId::create("next_episode-1").has_value());
    EXPECT_FALSE(tfm::scraper::ScraperId::create("").has_value());
    EXPECT_FALSE(tfm::scraper::ScraperId::create("TMDb").has_value());
    EXPECT_FALSE(tfm::scraper::ScraperId::create("bad slug!").has_value());
    EXPECT_FALSE(tfm::scraper::ScraperId::create(std::string(33U, 'a')).has_value());
}

TEST(ScraperValueObjects, ValidatesLanguageCodeAndMatchScore) {
    const auto en{tfm::scraper::LanguageCode::create("EN")};
    ASSERT_TRUE(en.has_value());
    EXPECT_EQ(en->view(), "en");
    EXPECT_FALSE(tfm::scraper::LanguageCode::create("eng").has_value());
    EXPECT_FALSE(tfm::scraper::LanguageCode::create("e1").has_value());

    EXPECT_TRUE(tfm::scraper::MatchScore::create(0.0F).has_value());
    EXPECT_TRUE(tfm::scraper::MatchScore::create(1.0F).has_value());
    EXPECT_FALSE(tfm::scraper::MatchScore::create(-0.01F).has_value());
    EXPECT_FALSE(tfm::scraper::MatchScore::create(1.01F).has_value());
    EXPECT_FALSE(tfm::scraper::MatchScore::create(std::numeric_limits<float>::quiet_NaN()).has_value());
    EXPECT_FALSE(tfm::scraper::MatchScore::create(std::numeric_limits<float>::infinity()).has_value());
}

TEST(ScraperValueObjects, ApiKeyRedactsSecretAndUrlEncodesSafely) {
    const tfm::scraper::ApiKey emptyKey{};
    EXPECT_TRUE(emptyKey.empty());
    EXPECT_EQ(emptyKey.redacted(), "<EMPTY>");

    const tfm::scraper::ApiKey key{"super-secret-token-123"};
    EXPECT_FALSE(key.empty());
    EXPECT_EQ(key.redacted(), "<REDACTED>");
    EXPECT_EQ(tfm::scraper::urlEncode("The Matrix: Reloaded?"), "The%20Matrix%3A%20Reloaded%3F");
}

} // namespace
