/// @file TestJsonLite.cpp
/// @brief Unit, Unicode, depth-bound, and malformed-input MC/DC tests for JsonLite.

#include <cstddef>

#include <string>

#include <gtest/gtest.h>

#include "JsonLite.h"

namespace {

TEST(JsonLiteTests, ParsesNestedObjectsArraysAndUnicodeEscapes) {
    const std::string payload{
        R"({"title":"Caf\u00e9","year":1999,"rating":8.7,"ok":true,"empty":null,"tags":["sci-fi","action"]})"};
    tfm::scraper::JsonValue root{};
    ASSERT_EQ(tfm::scraper::JsonLite::parse(payload, root), tfm::scraper::JsonError::Ok);
    ASSERT_TRUE(root.isObject());
    EXPECT_EQ(root.getString("title"), "Caf\xC3\xA9");
    EXPECT_EQ(root.getInt64("year"), 1999);
    EXPECT_NEAR(root.getNumber("rating"), 8.7, 0.001);
    ASSERT_NE(root.find("ok"), nullptr);
    EXPECT_TRUE(root.find("ok")->boolVal);
    ASSERT_NE(root.find("tags"), nullptr);
    ASSERT_EQ(root.find("tags")->arrayVal.size(), 2U);
}

TEST(JsonLiteTests, RejectsExcessiveDepthAndMalformedSyntax) {
    // 40 nested arrays (> kMaxDepth = 32) must trigger DepthLimitExceeded.
    const std::string deep{std::string(40U, '[') + std::string(40U, ']')};
    tfm::scraper::JsonValue out{};
    EXPECT_EQ(tfm::scraper::JsonLite::parse(deep, out), tfm::scraper::JsonError::DepthLimitExceeded);

    EXPECT_EQ(tfm::scraper::JsonLite::parse("", out), tfm::scraper::JsonError::EmptyInput);
    EXPECT_EQ(tfm::scraper::JsonLite::parse("{\"a\":1} trailing", out),
              tfm::scraper::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::scraper::JsonLite::parse("{\"unterminated", out),
              tfm::scraper::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::scraper::JsonLite::parse("[1, 2,]", out),
              tfm::scraper::JsonError::MalformedSyntax);
}

} // namespace
