/// @file TestNfoCodec.cpp
/// @brief Unit and security tests for XmlLite and Kodi-compatible NfoCodec.

#include <cstddef>

#include <string>

#include <gtest/gtest.h>

#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "NfoCodec.h"
#include "XmlLite.h"

namespace {

TEST(NfoCodecTests, MovieNfoRoundTripWithEscaping) {
    tfm::media::Movie src{};
    src.title = "Tom & Jerry: <Escape>";
    src.originalTitle = "Tom & Jerry";
    src.year = tfm::media::ReleaseYear::create(1999U);
    src.runtime = tfm::media::RuntimeMinutes::create(136U);
    src.plot = "A \"classic\" battle & chase.";
    src.setName = "Classic Collection";
    src.genres = {"Action", "Sci-Fi"};
    src.tags = {"4K", "HDR"};
    src.directors = {"Lana Wachowski"};
    src.externalIds.push_back({"603", tfm::media::ExternalProvider::Tmdb, true});
    src.externalIds.push_back({"tt0133093", tfm::media::ExternalProvider::Imdb, false});
    src.cast.push_back({"Keanu Reeves", "Neo", "https://img.test/neo.jpg"});
    src.ratings.push_back({"imdb", 2000000U, tfm::media::RatingScore::create(8.7F), true});
    src.playCount = 2U;
    src.watched = true;

    const std::string xml{tfm::media::NfoCodec::writeMovieNfo(src)};

    tfm::media::Movie dst{};
    ASSERT_EQ(tfm::media::NfoCodec::parseMovieNfo(xml, dst), tfm::media::XmlError::Ok);
    EXPECT_EQ(dst.title, src.title);
    EXPECT_EQ(dst.plot, src.plot);
    ASSERT_TRUE(dst.year.has_value());
    EXPECT_EQ(dst.year->value(), 1999U);
    ASSERT_TRUE(dst.runtime.has_value());
    EXPECT_EQ(dst.runtime->value(), 136U);
    EXPECT_EQ(dst.setName, "Classic Collection");
    EXPECT_EQ(dst.genres.size(), 2U);
    EXPECT_EQ(dst.externalIds.size(), 2U);
    EXPECT_EQ(dst.externalIds[0].provider, tfm::media::ExternalProvider::Tmdb);
    EXPECT_EQ(dst.cast.size(), 1U);
    EXPECT_EQ(dst.cast[0].role, "Neo");
    ASSERT_EQ(dst.ratings.size(), 1U);
    ASSERT_TRUE(dst.ratings[0].score.has_value());
    EXPECT_NEAR(dst.ratings[0].score->value(), 8.7F, 0.05F);
    EXPECT_TRUE(dst.watched);
}

TEST(NfoCodecTests, TvShowAndEpisodeRoundTrip) {
    tfm::media::TvShow show{};
    show.title = "Breaking Bad";
    show.year = tfm::media::ReleaseYear::create(2008U);
    show.status = "Ended";
    show.genres = {"Crime", "Drama"};
    show.externalIds.push_back({"81189", tfm::media::ExternalProvider::Tvdb, true});

    const std::string showXml{tfm::media::NfoCodec::writeTvShowNfo(show)};
    tfm::media::TvShow parsedShow{};
    ASSERT_EQ(tfm::media::NfoCodec::parseTvShowNfo(showXml, parsedShow), tfm::media::XmlError::Ok);
    EXPECT_EQ(parsedShow.title, "Breaking Bad");
    EXPECT_EQ(parsedShow.status, "Ended");

    tfm::media::Episode ep{};
    ep.title = "Ozymandias";
    ep.seasonNumber = 5U;
    ep.episodeNumber = 14U;
    ep.aired = "2013-09-15";
    ep.rating = tfm::media::RatingScore::create(10.0F);

    const std::string epXml{tfm::media::NfoCodec::writeEpisodeNfo(ep)};
    tfm::media::Episode parsedEp{};
    ASSERT_EQ(tfm::media::NfoCodec::parseEpisodeNfo(epXml, parsedEp), tfm::media::XmlError::Ok);
    EXPECT_EQ(parsedEp.title, "Ozymandias");
    EXPECT_EQ(parsedEp.seasonNumber, 5U);
    EXPECT_EQ(parsedEp.episodeNumber, 14U);
    EXPECT_EQ(parsedEp.aired, "2013-09-15");
}

TEST(NfoCodecTests, RejectsXxeDtdAndExcessiveDepth) {
    const std::string xxe{
        "<?xml version=\"1.0\"?>"
        "<!DOCTYPE foo [<!ENTITY xxe SYSTEM \"file:///etc/passwd\">]>"
        "<movie><title>&xxe;</title></movie>"};
    tfm::media::Movie out{};
    EXPECT_EQ(tfm::media::NfoCodec::parseMovieNfo(xxe, out),
              tfm::media::XmlError::ForbiddenConstruct);

    // Nest 40 elements (> kMaxDepth = 32) to confirm internal depth bound.
    std::string deep{};
    for (std::size_t i{0U}; i < 40U; ++i) {
        deep.append("<a>");
    }
    for (std::size_t i{0U}; i < 40U; ++i) {
        deep.append("</a>");
    }
    tfm::media::XmlNode root{};
    EXPECT_EQ(tfm::media::XmlLite::parse(deep, root),
              tfm::media::XmlError::DepthLimitExceeded);
}

TEST(NfoCodecTests, HandlesBomCdataCommentsSelfClosingEntitiesAndErrors) {
    // UTF-8 BOM + comment + CDATA + self-closing tag + hex numeric entity.
    const std::string xml{
        "\xEF\xBB\xBF<?xml version=\"1.0\"?><!-- lead -->"
        "<movie><title><![CDATA[Matrix <1>]]></title>"
        "<tagline>Caf&#xe9;</tagline><empty/></movie>"};
    tfm::media::Movie m{};
    ASSERT_EQ(tfm::media::NfoCodec::parseMovieNfo(xml, m), tfm::media::XmlError::Ok);
    EXPECT_EQ(m.title, "Matrix <1>");
    EXPECT_EQ(m.tagline, "Caf\xC3\xA9");

    // Wrong root element for parseMovieNfo -> MalformedSyntax.
    EXPECT_EQ(tfm::media::NfoCodec::parseMovieNfo("<tvshow><title>X</title></tvshow>", m),
              tfm::media::XmlError::MalformedSyntax);

    // Mismatched closing tag -> MalformedSyntax.
    tfm::media::XmlNode node{};
    EXPECT_EQ(tfm::media::XmlLite::parse("<a><b></a>", node),
              tfm::media::XmlError::MalformedSyntax);

    // Payload > kMaxPayloadBytes (4 MiB) -> PayloadTooLarge.
    const std::string huge(tfm::media::XmlLite::kMaxPayloadBytes + 1U, ' ');
    EXPECT_EQ(tfm::media::XmlLite::parse(huge, node),
              tfm::media::XmlError::PayloadTooLarge);
}

} // namespace
