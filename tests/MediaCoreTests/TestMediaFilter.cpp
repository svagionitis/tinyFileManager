/// @file TestMediaFilter.cpp
/// @brief Zero-heap (CERT ERR55-CPP), MC/DC, and query-DSL tests for MediaFilter.
#include <cstdint>

#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileValueObjects.h"
#include "MediaEntities.h"
#include "MediaFilter.h"
#include "MediaValueObjects.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::ArtworkKind;
using tfm::media::ArtworkRef;
using tfm::media::FacetCounts;
using tfm::media::HdrFilter;
using tfm::media::HdrFormat;
using tfm::media::MediaFile;
using tfm::media::MediaFilter;
using tfm::media::MediaFilterCriteria;
using tfm::media::Movie;
using tfm::media::ReleaseYear;
using tfm::media::ResolutionFilter;
using tfm::media::SubtitleStreamInfo;
using tfm::media::TriFilter;

Movie makeMovie(const char* title,
                std::uint16_t year,
                bool watched,
                bool withNfo,
                bool withArt,
                bool withSidecarSub,
                bool withEmbeddedSub,
                std::uint32_t w,
                std::uint32_t h,
                const char* vCodec,
                HdrFormat hdr) {
    Movie m{};
    m.title = title;
    if (year > 0U) {
        m.year = ReleaseYear::create(year);
    }
    m.watched = watched;
    if (withArt) {
        m.artwork.push_back(ArtworkRef{"poster.jpg", ArtworkKind::Poster});
    }
    MediaFile vf{};
    vf.relativePath = std::string{title} + ".mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    vf.tech.width = w;
    vf.tech.height = h;
    vf.tech.videoCodec = vCodec;
    vf.tech.hdrFormat = hdr;
    vf.tech.audioStreams.push_back({"A_TRUEHD", "eng", "", 48000U, 0U, 8U, true, false, true});
    if (withEmbeddedSub) {
        vf.tech.subtitleStreams.push_back(SubtitleStreamInfo{"S_TEXT/UTF8", "eng", "", true, false, false});
    }
    m.files.push_back(vf);
    if (withNfo) {
        MediaFile nfo{};
        nfo.relativePath = "movie.nfo";
        nfo.kind = tfm::file::MediaFileKind::Nfo;
        m.files.push_back(nfo);
    }
    if (withSidecarSub) {
        MediaFile sub{};
        sub.relativePath = std::string{title} + ".en.srt";
        sub.kind = tfm::file::MediaFileKind::Subtitle;
        m.files.push_back(sub);
    }
    return m;
}

TEST(TestMediaFilter, FacetEvaluationIsZeroHeapAndCoversMissingMetadataAndBounds) {
    const Movie dune{makeMovie("Dune", 2021U, true, true, true, false, true,
                               3840U, 2160U, "V_MPEGH/ISO/HEVC", HdrFormat::Hdr10)};
    const Movie bare{makeMovie("BareMovie", 0U, false, false, false, false, false,
                               1920U, 1080U, "avc1", HdrFormat::Sdr)};

    MediaFilterCriteria cMissingNfo{};
    cMissingNfo.hasNfo = TriFilter::OnlyNo;
    MediaFilterCriteria cMissingSubs{};
    cMissingSubs.hasSubtitles = TriFilter::OnlyNo;
    MediaFilterCriteria c4kHevc{};
    c4kHevc.resolution = ResolutionFilter::Uhd4K;
    c4kHevc.videoCodec = "hevc";
    c4kHevc.hdr = HdrFilter::Hdr10;
    c4kHevc.audioCodec = "Atmos";
    MediaFilterCriteria cYearRange{};
    cYearRange.minYear = 2020U;
    cYearRange.maxYear = 2022U;
    MediaFilterCriteria cInverted{};
    cInverted.minYear = 2025U;
    cInverted.maxYear = 2020U;
    MediaFilterCriteria cDupOnly{};
    cDupOnly.isDuplicate = TriFilter::OnlyYes;

    tfm::test::ZeroHeapGuard guard{};

    // Embedded MKV subtitle counts as having subtitles (no sidecar needed).
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cMissingNfo));
    EXPECT_TRUE(MediaFilter::matchesMovie(bare, cMissingNfo));
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cMissingSubs));
    EXPECT_TRUE(MediaFilter::matchesMovie(bare, cMissingSubs));

    // Normalized codec, HDR, Atmos audio, and 4K resolution match.
    EXPECT_TRUE(MediaFilter::matchesMovie(dune, c4kHevc));
    EXPECT_FALSE(MediaFilter::matchesMovie(bare, c4kHevc));

    // Year range: missing year fails, valid range passes, inverted range fails cleanly.
    EXPECT_TRUE(MediaFilter::matchesMovie(dune, cYearRange));
    EXPECT_FALSE(MediaFilter::matchesMovie(bare, cYearRange));
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cInverted));

    // Duplicate facet.
    EXPECT_TRUE(MediaFilter::matchesMovie(dune, cDupOnly, true));
    EXPECT_FALSE(MediaFilter::matchesMovie(dune, cDupOnly, false));

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(TestMediaFilter, ParsesCompactQueryDslAndComputesFacetCounts) {
    MediaFilterCriteria crit{};
    MediaFilter::parseQueryExpr(
        "missing:nfo missing:subs watched:no year:2010..2024 res:4k hdr:dv codec:hevc dup:yes matrix",
        crit);
    EXPECT_EQ(crit.hasNfo, TriFilter::OnlyNo);
    EXPECT_EQ(crit.hasSubtitles, TriFilter::OnlyNo);
    EXPECT_EQ(crit.watched, TriFilter::OnlyNo);
    EXPECT_EQ(crit.minYear, 2010U);
    EXPECT_EQ(crit.maxYear, 2024U);
    EXPECT_EQ(crit.resolution, ResolutionFilter::Uhd4K);
    EXPECT_EQ(crit.hdr, HdrFilter::DolbyVision);
    EXPECT_EQ(crit.videoCodec, "hevc");
    EXPECT_EQ(crit.isDuplicate, TriFilter::OnlyYes);
    EXPECT_EQ(crit.textQuery, "matrix");

    // Exact single year + open-ended year ranges.
    MediaFilterCriteria exactYr{};
    MediaFilter::parseQueryExpr("year:1999", exactYr);
    EXPECT_EQ(exactYr.minYear, 1999U);
    EXPECT_EQ(exactYr.maxYear, 1999U);

    MediaFilterCriteria openYr{};
    MediaFilter::parseQueryExpr("year:2020..", openYr);
    EXPECT_EQ(openYr.minYear, 2020U);
    EXPECT_EQ(openYr.maxYear, 0U);

    // Aggregate FacetCounts.
    const std::vector<Movie> movies{
        makeMovie("Dune", 2021U, true, true, true, true, false, 3840U, 2160U, "hvc1", HdrFormat::Hdr10),
        makeMovie("Bare", 1999U, false, false, false, false, false, 1920U, 1080U, "avc1", HdrFormat::Sdr)
    };
    const std::set<std::string> dups{"Bare.mkv"};
    const FacetCounts counts{MediaFilter::computeMovieCounts(movies, dups)};
    EXPECT_EQ(counts.total, 2U);
    EXPECT_EQ(counts.missingNfo, 1U);
    EXPECT_EQ(counts.missingArtwork, 1U);
    EXPECT_EQ(counts.missingSubtitles, 1U);
    EXPECT_EQ(counts.unwatched, 1U);
    EXPECT_EQ(counts.uhd4k, 1U);
    EXPECT_EQ(counts.fhd1080p, 1U);
    EXPECT_EQ(counts.duplicates, 1U);
}

} // namespace
