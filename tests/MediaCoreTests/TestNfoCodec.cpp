/// @file TestNfoCodec.cpp
/// @brief Unit and security tests for XmlLite and Kodi-compatible NfoCodec.

#include <cstddef>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "NfoCodec.h"
#include "ZeroHeapGuard.h"
#include "XmlLite.h"

namespace {

TEST(NfoCodecTests, MovieNfoRoundTripWithEscaping) {
    tfm::media::Movie src{};
    src.title = "Tom & Jerry: <Escape>";
    src.originalTitle = "Tom & Jerry";
    src.year = tfm::media::ReleaseYear::create(1999U);
    src.runtime = tfm::media::RuntimeSeconds::fromMinutes(136U);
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
    EXPECT_EQ(dst.runtime->value(), 8160U);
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

    // Round-trip <fileinfo><streamdetails> in Movie NFO.
    tfm::media::Movie withStreams{};
    withStreams.title = "Interstellar";
    tfm::media::MediaFile vf{};
    vf.kind = tfm::file::MediaFileKind::Video;
    vf.tech.videoCodec = "HEVC";
    vf.tech.width = 3840U;
    vf.tech.height = 2160U;
    vf.tech.durationMs = 10140000ULL;
    vf.tech.hdrFormat = tfm::media::HdrFormat::Hdr10;
    vf.tech.videoBitDepth = 10U;
    vf.tech.audioStreams.push_back({"DTS-HD", "eng", "", 48000U, 0U, 6U, true, false, false});
    vf.tech.subtitleStreams.push_back({"SRT", "ell", "", false, false, false});
    withStreams.files.push_back(vf);

    const std::string nfoXml{tfm::media::NfoCodec::writeMovieNfo(withStreams)};
    EXPECT_NE(nfoXml.find("<streamdetails>"), std::string::npos);
    EXPECT_NE(nfoXml.find("<hdrtype>hdr10</hdrtype>"), std::string::npos);

    tfm::media::Movie parsed{};
    ASSERT_EQ(tfm::media::NfoCodec::parseMovieNfo(nfoXml, parsed), tfm::media::XmlError::Ok);
    ASSERT_EQ(parsed.files.size(), 1U);
    EXPECT_EQ(parsed.files[0].tech.width, 3840U);
    EXPECT_EQ(parsed.files[0].tech.hdrFormat, tfm::media::HdrFormat::Hdr10);
    EXPECT_EQ(parsed.files[0].tech.videoBitDepth, 10U);
    ASSERT_EQ(parsed.files[0].tech.audioStreams.size(), 1U);
    EXPECT_EQ(parsed.files[0].tech.audioStreams[0].channels, 6U);
    ASSERT_EQ(parsed.files[0].tech.subtitleStreams.size(), 1U);
    EXPECT_EQ(parsed.files[0].tech.subtitleStreams[0].language, "ell");
}

TEST(NfoCodecTests, RoundTripsAllFiveDialectsAcrossMovieShowEpisodeAndMusic) {
    tfm::media::Movie m{};
    m.title = "Blade Runner 2049";
    m.year = tfm::media::ReleaseYear::create(2017U);
    m.setName = "Blade Runner Collection";
    m.externalIds = {
        {"tt1856101", tfm::media::ExternalProvider::Imdb, true},
        {"335984", tfm::media::ExternalProvider::Tmdb, false}};
    tfm::media::RatingEntry r{};
    r.source = "imdb";
    r.score = tfm::media::RatingScore::create(8.0F);
    r.votes = 650000U;
    r.isDefault = true;
    m.ratings.push_back(r);
    tfm::media::MediaFile vf{};
    vf.kind = tfm::file::MediaFileKind::Video;
    vf.tech.videoCodec = "hevc";
    vf.tech.width = 3840U;
    vf.tech.height = 2160U;
    vf.tech.hdrFormat = tfm::media::HdrFormat::Hdr10;
    vf.tech.videoBitDepth = 10U;
    m.files.push_back(vf);

    const tfm::media::NfoDialect dialects[5]{
        tfm::media::NfoDialect::Kodi,
        tfm::media::NfoDialect::KodiLegacy,
        tfm::media::NfoDialect::Jellyfin,
        tfm::media::NfoDialect::Plex,
        tfm::media::NfoDialect::MediaPortal};

    for (const tfm::media::NfoDialect d : dialects) {
        const tfm::media::NfoWriteOpts opts{d, (d == tfm::media::NfoDialect::Jellyfin), true};
        const std::string xml{tfm::media::NfoCodec::writeMovieNfo(m, opts)};
        EXPECT_EQ(tfm::media::NfoCodec::detectDialect(xml), d);

        if (d == tfm::media::NfoDialect::KodiLegacy) {
            EXPECT_NE(xml.find("<id>tt1856101</id>"), std::string::npos);
            EXPECT_NE(xml.find("<set>Blade Runner Collection</set>"), std::string::npos);
            EXPECT_EQ(xml.find("<uniqueid"), std::string::npos);
            EXPECT_EQ(xml.find("<hdrtype>"), std::string::npos);
        } else if (d == tfm::media::NfoDialect::Jellyfin) {
            EXPECT_NE(xml.find("<lockdata>true</lockdata>"), std::string::npos);
            EXPECT_NE(xml.find("<imdbid>tt1856101</imdbid>"), std::string::npos);
            EXPECT_NE(xml.find("<tmdbid>335984</tmdbid>"), std::string::npos);
        } else if (d == tfm::media::NfoDialect::Plex) {
            EXPECT_NE(xml.find("<id>tt1856101</id>"), std::string::npos);
            EXPECT_NE(xml.find("<uniqueid"), std::string::npos);
            EXPECT_NE(xml.find("<set>Blade Runner Collection</set>"), std::string::npos);
        } else if (d == tfm::media::NfoDialect::MediaPortal) {
            EXPECT_NE(xml.find("<imdb>tt1856101</imdb>"), std::string::npos);
            EXPECT_NE(xml.find("<sets>"), std::string::npos);
            EXPECT_EQ(xml.find("<hdrtype>"), std::string::npos);
        }

        // Universal reader round-trips every dialect with zero duplicate IDs or ratings.
        tfm::media::Movie parsed{};
        ASSERT_EQ(tfm::media::NfoCodec::parseMovieNfo(xml, parsed), tfm::media::XmlError::Ok);
        EXPECT_EQ(parsed.title, "Blade Runner 2049");
        EXPECT_EQ(parsed.setName, "Blade Runner Collection");
        EXPECT_EQ(parsed.externalIds.size(), 2U);
        ASSERT_EQ(parsed.ratings.size(), 1U);
        EXPECT_EQ(parsed.ratings[0].votes, 650000U);
    }

    // TV Show & Episode across Jellyfin and KodiLegacy.
    tfm::media::TvShow show{};
    show.title = "Andor";
    show.externalIds = {{"393189", tfm::media::ExternalProvider::Tvdb, true}};
    const std::string jfShow{tfm::media::NfoCodec::writeTvShowNfo(
        show, tfm::media::NfoWriteOpts{tfm::media::NfoDialect::Jellyfin, true, true})};
    EXPECT_NE(jfShow.find("<tvdbid>393189</tvdbid>"), std::string::npos);
    EXPECT_NE(jfShow.find("<lockdata>true</lockdata>"), std::string::npos);
    tfm::media::TvShow parsedShow{};
    ASSERT_EQ(tfm::media::NfoCodec::parseTvShowNfo(jfShow, parsedShow), tfm::media::XmlError::Ok);
    ASSERT_EQ(parsedShow.externalIds.size(), 1U);
    EXPECT_EQ(parsedShow.externalIds[0].provider, tfm::media::ExternalProvider::Tvdb);

    const std::string legShow{tfm::media::NfoCodec::writeTvShowNfo(
        show, tfm::media::NfoWriteOpts{tfm::media::NfoDialect::KodiLegacy, false, true})};
    tfm::media::TvShow parsedLegShow{};
    ASSERT_EQ(tfm::media::NfoCodec::parseTvShowNfo(legShow, parsedLegShow), tfm::media::XmlError::Ok);
    ASSERT_EQ(parsedLegShow.externalIds.size(), 1U);
    EXPECT_EQ(parsedLegShow.externalIds[0].provider, tfm::media::ExternalProvider::Tvdb);

    // Music Artist & Album lowercase Jellyfin MusicBrainz tags.
    tfm::media::Artist art{};
    art.name = "Hans Zimmer";
    art.externalIds = {{"e6de1f3b-6484-491c-88dd-6d619f142abc",
                        tfm::media::ExternalProvider::MusicBrainz, true}};
    const std::string jfArt{tfm::media::NfoCodec::writeArtistNfo(
        art, tfm::media::NfoWriteOpts{tfm::media::NfoDialect::Jellyfin, false, true})};
    EXPECT_NE(jfArt.find("<musicbrainzartistid>"), std::string::npos);
    EXPECT_EQ(tfm::media::NfoCodec::detectDialect(jfArt), tfm::media::NfoDialect::Jellyfin);
    tfm::media::Artist parsedArt{};
    ASSERT_EQ(tfm::media::NfoCodec::parseArtistNfo(jfArt, parsedArt), tfm::media::XmlError::Ok);
    ASSERT_EQ(parsedArt.externalIds.size(), 1U);

    tfm::media::Album alb{};
    alb.title = "Interstellar";
    alb.externalIds = {{"alb-mbid-1", tfm::media::ExternalProvider::MusicBrainz, true}};
    const std::string jfAlb{tfm::media::NfoCodec::writeAlbumNfo(
        alb, tfm::media::NfoWriteOpts{tfm::media::NfoDialect::Jellyfin, false, true})};
    EXPECT_NE(jfAlb.find("<musicbrainzalbumid>alb-mbid-1</musicbrainzalbumid>"), std::string::npos);
    tfm::media::Album parsedAlb{};
    ASSERT_EQ(tfm::media::NfoCodec::parseAlbumNfo(jfAlb, parsedAlb), tfm::media::XmlError::Ok);
    ASSERT_EQ(parsedAlb.externalIds.size(), 1U);
}

TEST(NfoCodecTests, DialectSlugParserIsZeroHeapAndMcdcBoundarySafe) {
    tfm::media::NfoDialect out{tfm::media::NfoDialect::Kodi};
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(tfm::media::NfoCodec::parseDialect("kodi-v17", out));
        EXPECT_EQ(out, tfm::media::NfoDialect::Kodi);
        EXPECT_TRUE(tfm::media::NfoCodec::parseDialect("XBMC", out));
        EXPECT_EQ(out, tfm::media::NfoDialect::KodiLegacy);
        EXPECT_TRUE(tfm::media::NfoCodec::parseDialect("emby", out));
        EXPECT_EQ(out, tfm::media::NfoDialect::Jellyfin);
        EXPECT_TRUE(tfm::media::NfoCodec::parseDialect("  PLEX  ", out));
        EXPECT_EQ(out, tfm::media::NfoDialect::Plex);
        EXPECT_TRUE(tfm::media::NfoCodec::parseDialect("mp", out));
        EXPECT_EQ(out, tfm::media::NfoDialect::MediaPortal);
        EXPECT_FALSE(tfm::media::NfoCodec::parseDialect("unknown", out));
        EXPECT_EQ(tfm::media::NfoCodec::dialectSlug(tfm::media::NfoDialect::MediaPortal), "mediaportal");
    }

    // MC/DC: <id> inference for numeric movie (Tmdb) vs tt-prefix (Imdb) vs empty, plus deduplication.
    const char* mixedXml{
        "<movie><title>Test</title><id>12345</id><id>tt0001</id><imdbid>tt0001</imdbid>"
        "<id></id><sets><set>My Set</set></sets></movie>"};
    tfm::media::Movie m{};
    ASSERT_EQ(tfm::media::NfoCodec::parseMovieNfo(mixedXml, m), tfm::media::XmlError::Ok);
    ASSERT_EQ(m.externalIds.size(), 2U);
    EXPECT_EQ(m.externalIds[0].provider, tfm::media::ExternalProvider::Tmdb);
    EXPECT_EQ(m.externalIds[1].provider, tfm::media::ExternalProvider::Imdb);
    EXPECT_EQ(m.setName, "My Set");

    // Malformed / DTD input returns safe fallback in detectDialect and rejects in parse.
    const char* dtdXml{"<!DOCTYPE foo><movie><title>Evil</title></movie>"};
    EXPECT_EQ(tfm::media::NfoCodec::detectDialect(dtdXml), tfm::media::NfoDialect::Kodi);
    EXPECT_NE(tfm::media::NfoCodec::parseMovieNfo(dtdXml, m), tfm::media::XmlError::Ok);
}

TEST(TestNfoCodec, MultiEpisodeNfoRoundTripsMultipleBlocksAndRejectsMalformed) {
    tfm::media::Episode e1{};
    e1.seasonNumber = 1U;
    e1.episodeNumber = 1U;
    e1.title = "Part One";
    e1.aired = "2022-09-21";
    tfm::media::Episode e2{};
    e2.seasonNumber = 1U;
    e2.episodeNumber = 2U;
    e2.title = "Part Two";
    e2.aired = "2022-09-21";

    EXPECT_TRUE(tfm::media::NfoCodec::writeMultiEpNfo({}).empty());

    const std::string xml{tfm::media::NfoCodec::writeMultiEpNfo({e1, e2})};
    EXPECT_EQ(xml.find("<?xml", 5U), std::string::npos); // single prolog

    std::vector<tfm::media::Episode> parsed{};
    ASSERT_EQ(tfm::media::NfoCodec::parseMultiEpNfo(xml, parsed), tfm::media::XmlError::Ok);
    ASSERT_EQ(parsed.size(), 2U);
    EXPECT_EQ(parsed[0U].title, "Part One");
    EXPECT_EQ(parsed[0U].episodeNumber, 1U);
    EXPECT_EQ(parsed[1U].title, "Part Two");
    EXPECT_EQ(parsed[1U].episodeNumber, 2U);

    EXPECT_EQ(tfm::media::NfoCodec::parseMultiEpNfo("<episodedetails><title>Cut", parsed),
              tfm::media::XmlError::MalformedSyntax);
    EXPECT_EQ(tfm::media::NfoCodec::parseMultiEpNfo("", parsed),
              tfm::media::XmlError::EmptyInput);
}

} // namespace
