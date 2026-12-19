/// @file TestRichEntityFields.cpp
/// @brief Unit, zero-heap, boundary, and round-trip tests for all 16 rich entity fields.
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "CatalogSnapshotCodec.h"
#include "FileClassifier.h"
#include "FileScanner.h"
#include "MediaEntities.h"
#include "MediaFilter.h"
#include "MediaInfoFormatter.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "NfoCodec.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::CatalogSnapshotCodec;
using tfm::media::DataSourceKind;
using tfm::media::Episode;
using tfm::media::MediaEdition;
using tfm::media::MediaFilter;
using tfm::media::MediaFilterCriteria;
using tfm::media::MediaId;
using tfm::media::MediaInfoFormatter;
using tfm::media::MediaLibraryIndexer;
using tfm::media::MediaScanSettings;
using tfm::media::MediaSource;
using tfm::media::Movie;
using tfm::media::NfoCodec;
using tfm::media::NfoDialect;
using tfm::media::NfoWriteOpts;
using tfm::media::ReleaseYear;
using tfm::media::SourceCatalogSnapshot;
using tfm::media::TvShow;
using tfm::media::XmlError;

TEST(TestRichEntityFields, ValueObjectsZeroHeapAndDateBoundaries) {
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_EQ(tfm::media::parseMediaSource("UHD-BluRay"), MediaSource::UhdBluRay);
        EXPECT_EQ(tfm::media::parseMediaSource("Blu-ray"), MediaSource::BluRay);
        EXPECT_EQ(tfm::media::parseMediaSource("WEB-DL"), MediaSource::WebDl);
        EXPECT_EQ(tfm::media::parseMediaSource("disc-stub"), MediaSource::DiscStub);
        EXPECT_EQ(tfm::media::parseMediaSource("bogus"), MediaSource::Unknown);
        EXPECT_EQ(tfm::media::mediaSourceSlug(MediaSource::UhdBluRay), "uhd-bluray");
        EXPECT_EQ(tfm::media::mediaSourceSlug(MediaSource::DiscStub), "disc-stub");

        EXPECT_EQ(tfm::media::parseMediaEdition("Director's Cut"), MediaEdition::DirectorsCut);
        EXPECT_EQ(tfm::media::parseMediaEdition("IMAX"), MediaEdition::Imax);
        EXPECT_EQ(tfm::media::parseMediaEdition("Extended"), MediaEdition::Extended);
        EXPECT_EQ(tfm::media::parseMediaEdition("Criterion"), MediaEdition::Custom);
        EXPECT_EQ(tfm::media::parseMediaEdition(""), MediaEdition::None);
        EXPECT_EQ(tfm::media::mediaEditionSlug(MediaEdition::DirectorsCut), "directors-cut");

        EXPECT_TRUE(tfm::media::isValidIsoDate("1888-01-01"));
        EXPECT_TRUE(tfm::media::isValidIsoDate("2025-12-31"));
        EXPECT_TRUE(tfm::media::isValidIsoDate("2150-06-15"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("1887-12-31"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("2151-01-01"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("2025-00-10"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("2025-13-10"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("2025-05-00"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("2025-05-32"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("2025/05/10"));
        EXPECT_FALSE(tfm::media::isValidIsoDate("short"));
    }
}

TEST(TestRichEntityFields, NfoRoundTripsAll16RichFieldsAcrossAll5Dialects) {
    Movie orig{};
    orig.title = "Blade Runner";
    orig.year = ReleaseYear::create(1982U);
    orig.certification = "R";
    orig.studios = {"Warner Bros.", "Ladd Company"};
    orig.countries = {"United States", "Hong Kong"};
    orig.spokenLanguages = {"English", "Japanese"};
    orig.premiered = "1982-06-25";
    orig.dateAdded = "2026-01-15 10:00:00";
    orig.edition = MediaEdition::DirectorsCut;
    orig.mediaSource = MediaSource::UhdBluRay;
    orig.writers = {"Hampton Fancher", "David Peoples"};
    orig.producers = {"Michael Deeley"};
    orig.trailerUrl = "https://youtube.com/watch?v=eogpIG53Cis";
    orig.top250 = 180U;
    orig.note = "Personal favorite transfer.";
    orig.lockData = true;
    orig.is3D = true;
    orig.isOffline = true;

    const NfoDialect dialects[5]{NfoDialect::Kodi, NfoDialect::KodiLegacy,
                                 NfoDialect::Jellyfin, NfoDialect::Plex,
                                 NfoDialect::MediaPortal};
    for (const NfoDialect d : dialects) {
        NfoWriteOpts opts{};
        opts.dialect = d;
        const std::string xml{NfoCodec::writeMovieNfo(orig, opts)};
        Movie parsed{};
        ASSERT_EQ(NfoCodec::parseMovieNfo(xml, parsed), XmlError::Ok);
        EXPECT_EQ(parsed.certification, "R");
        EXPECT_EQ(parsed.studios.size(), 2U);
        EXPECT_EQ(parsed.countries.size(), 2U);
        EXPECT_EQ(parsed.spokenLanguages.size(), 2U);
        EXPECT_EQ(parsed.premiered, "1982-06-25");
        EXPECT_EQ(parsed.dateAdded, "2026-01-15 10:00:00");
        EXPECT_EQ(parsed.edition, MediaEdition::DirectorsCut);
        EXPECT_EQ(parsed.mediaSource, MediaSource::UhdBluRay);
        EXPECT_EQ(parsed.writers.size(), 2U);
        EXPECT_EQ(parsed.producers.size(), 1U);
        EXPECT_EQ(parsed.trailerUrl, orig.trailerUrl);
        EXPECT_EQ(parsed.top250, 180U);
        EXPECT_EQ(parsed.note, orig.note);
        EXPECT_TRUE(parsed.lockData);
        EXPECT_TRUE(parsed.is3D);
        EXPECT_TRUE(parsed.isOffline);
    }

    // Out-of-range top250 (> 250) must be ignored cleanly.
    const std::string badRankXml{"<movie><title>T</title><top250>999</top250>"
                                 "<certification>PG-13</certification></movie>"};
    Movie clamped{};
    ASSERT_EQ(NfoCodec::parseMovieNfo(badRankXml, clamped), XmlError::Ok);
    EXPECT_EQ(clamped.top250, 0U);
    EXPECT_EQ(clamped.certification, "PG-13");

    // TvShow + Episode rich fields round-trip.
    TvShow show{};
    show.title = "Dark";
    show.certification = "TV-MA";
    show.studios = {"Netflix"};
    show.countries = {"Germany"};
    show.spokenLanguages = {"German"};
    show.premiered = "2017-12-01";
    show.note = "Watch in German.";
    show.lockData = true;
    const std::string showXml{NfoCodec::writeTvShowNfo(show)};
    TvShow parsedShow{};
    ASSERT_EQ(NfoCodec::parseTvShowNfo(showXml, parsedShow), XmlError::Ok);
    EXPECT_EQ(parsedShow.certification, "TV-MA");
    EXPECT_EQ(parsedShow.studios.size(), 1U);
    EXPECT_EQ(parsedShow.premiered, "2017-12-01");
    EXPECT_TRUE(parsedShow.lockData);

    Episode ep{};
    ep.title = "Secrets";
    ep.seasonNumber = 1U;
    ep.episodeNumber = 1U;
    ep.directors = {"Baran bo Odar"};
    ep.writers = {"Jantje Friese"};
    ep.mediaSource = MediaSource::WebDl;
    ep.lockData = true;
    const std::string epXml{NfoCodec::writeEpisodeNfo(ep)};
    Episode parsedEp{};
    ASSERT_EQ(NfoCodec::parseEpisodeNfo(epXml, parsedEp), XmlError::Ok);
    EXPECT_EQ(parsedEp.directors.size(), 1U);
    EXPECT_EQ(parsedEp.writers.size(), 1U);
    EXPECT_EQ(parsedEp.mediaSource, MediaSource::WebDl);
    EXPECT_TRUE(parsedEp.lockData);
}

TEST(TestRichEntityFields, IndexerDetectsDiscStubsSourceEdition3DAndSnapshotV3) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/mov/Avatar"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/mov/Dune"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mov/Avatar/Avatar (2009) 3D.disc", {'s', 't', 'u', 'b'}),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/mov/Dune/Dune.2021.2160p.UHD.BluRay.IMAX.mkv", {1U, 2U, 3U}),
              tfm::file::FileError::Ok);

    EXPECT_EQ(tfm::file::FileClassifier::classify("Avatar (2009).disc"),
              tfm::file::MediaFileKind::Video);

    std::vector<tfm::file::ScannedEntry> entries{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/mov", {}, {}, entries),
              tfm::file::FileError::Ok);

    MediaScanSettings settings{};
    settings.probeMediaOnScan = false;
    std::vector<Movie> movies{
        MediaLibraryIndexer::indexMovies(fs, MediaId{1U}, "/mov", entries, settings)};
    ASSERT_EQ(movies.size(), 2U);

    // Avatar (sorted first): offline *.disc stub + 3D flag.
    EXPECT_TRUE(movies[0U].isOffline);
    EXPECT_EQ(movies[0U].mediaSource, MediaSource::DiscStub);
    EXPECT_TRUE(movies[0U].is3D);

    // Dune: UHD BluRay + IMAX edition + not offline.
    EXPECT_FALSE(movies[1U].isOffline);
    EXPECT_EQ(movies[1U].mediaSource, MediaSource::UhdBluRay);
    EXPECT_EQ(movies[1U].edition, MediaEdition::Imax);
    movies[1U].certification = "PG-13";
    movies[1U].studios = {"Warner Bros."};
    movies[1U].top250 = 55U;
    movies[1U].lockData = true;
    movies[1U].note = "Reference disc.";

    // Snapshot v3 round-trip preserves all rich fields.
    SourceCatalogSnapshot snap{};
    snap.sourceId = MediaId{1U};
    snap.kind = DataSourceKind::Movies;
    snap.movies = movies;
    std::vector<std::uint8_t> encoded{};
    ASSERT_TRUE(CatalogSnapshotCodec::encode(snap, encoded));
    SourceCatalogSnapshot decoded{};
    ASSERT_TRUE(CatalogSnapshotCodec::decode(encoded, decoded));
    ASSERT_EQ(decoded.movies.size(), 2U);
    EXPECT_TRUE(decoded.movies[0U].isOffline);
    EXPECT_EQ(decoded.movies[1U].mediaSource, MediaSource::UhdBluRay);
    EXPECT_EQ(decoded.movies[1U].edition, MediaEdition::Imax);
    EXPECT_EQ(decoded.movies[1U].certification, "PG-13");
    EXPECT_EQ(decoded.movies[1U].top250, 55U);
    EXPECT_TRUE(decoded.movies[1U].lockData);
    EXPECT_EQ(decoded.movies[1U].note, "Reference disc.");

    // MediaFilter DSL & MediaInfoFormatter integration.
    MediaFilterCriteria crit{};
    MediaFilter::parseQueryExpr("locked:yes source:uhd-bluray edition:imax cert:pg-13 studio:warner", crit);
    EXPECT_FALSE(MediaFilter::matchesMovie(decoded.movies[0U], crit));
    EXPECT_TRUE(MediaFilter::matchesMovie(decoded.movies[1U], crit));

    MediaFilterCriteria offCrit{};
    MediaFilter::parseQueryExpr("offline:yes 3d:yes", offCrit);
    EXPECT_TRUE(MediaFilter::matchesMovie(decoded.movies[0U], offCrit));
    EXPECT_FALSE(MediaFilter::matchesMovie(decoded.movies[1U], offCrit));

    const std::string details{MediaInfoFormatter::formatMovieDetails(decoded.movies[1U])};
    EXPECT_NE(details.find("Certification: PG-13"), std::string::npos);
    EXPECT_NE(details.find("Edition: imax"), std::string::npos);
    EXPECT_NE(details.find("Top 250: #55"), std::string::npos);
    EXPECT_NE(details.find("Locked: Yes"), std::string::npos);
}

} // namespace
