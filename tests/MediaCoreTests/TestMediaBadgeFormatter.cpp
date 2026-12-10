/// @file TestMediaBadgeFormatter.cpp
/// @brief Zero-heap (CERT ERR55-CPP), classification, and renamer-bridge tests for MediaBadgeFormatter.
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "MediaBadgeFormatter.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "RenamerEngine.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::AudioStreamInfo;
using tfm::media::BadgeCategory;
using tfm::media::HdrFormat;
using tfm::media::MediaBadge;
using tfm::media::MediaBadgeFormatter;
using tfm::media::SubtitleStreamInfo;
using tfm::media::TechInfo;

TEST(TestMediaBadgeFormatter, ClassifiersAreZeroHeapAndCoverBoundaries) {
    tfm::test::ZeroHeapGuard guard{};

    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(0U, 0U), "");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(7680U, 4320U), "8K");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(3840U, 1600U), "4K");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(2560U, 1440U), "1440p");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(1920U, 800U), "1080p");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(1280U, 720U), "720p");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(720U, 576U), "576p");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(720U, 480U), "480p");
    EXPECT_EQ(MediaBadgeFormatter::resolutionLabel(640U, 360U), "SD");

    EXPECT_EQ(MediaBadgeFormatter::hdrLabel(HdrFormat::Sdr), "");
    EXPECT_EQ(MediaBadgeFormatter::hdrLabel(HdrFormat::Hdr10), "HDR10");
    EXPECT_EQ(MediaBadgeFormatter::hdrLabel(HdrFormat::Hdr10Plus), "HDR10+");
    EXPECT_EQ(MediaBadgeFormatter::hdrLabel(HdrFormat::Hlg), "HLG");
    EXPECT_EQ(MediaBadgeFormatter::hdrLabel(HdrFormat::DolbyVision), "DV");

    EXPECT_EQ(MediaBadgeFormatter::channelLayoutLabel(0U), "");
    EXPECT_EQ(MediaBadgeFormatter::channelLayoutLabel(1U), "1.0");
    EXPECT_EQ(MediaBadgeFormatter::channelLayoutLabel(2U), "2.0");
    EXPECT_EQ(MediaBadgeFormatter::channelLayoutLabel(6U), "5.1");
    EXPECT_EQ(MediaBadgeFormatter::channelLayoutLabel(8U), "7.1");
    EXPECT_EQ(MediaBadgeFormatter::channelLayoutLabel(12U), "");

    EXPECT_EQ(MediaBadgeFormatter::videoCodecLabel("V_MPEGH/ISO/HEVC"), "HEVC");
    EXPECT_EQ(MediaBadgeFormatter::videoCodecLabel("av01"), "AV1");
    EXPECT_EQ(MediaBadgeFormatter::videoCodecLabel("avc1"), "AVC");
    EXPECT_EQ(MediaBadgeFormatter::videoCodecLabel("vp09"), "VP9");
    EXPECT_EQ(MediaBadgeFormatter::videoCodecLabel(""), "");

    EXPECT_EQ(MediaBadgeFormatter::audioCodecLabel("A_TRUEHD", true), "Atmos");
    EXPECT_EQ(MediaBadgeFormatter::audioCodecLabel("A_TRUEHD", false), "TrueHD");
    EXPECT_EQ(MediaBadgeFormatter::audioCodecLabel("ec-3", false), "EAC3");
    EXPECT_EQ(MediaBadgeFormatter::audioCodecLabel("A_DTS", false), "DTS");
    EXPECT_EQ(MediaBadgeFormatter::audioCodecLabel("mp4a", false), "AAC");
    EXPECT_EQ(MediaBadgeFormatter::audioCodecLabel("flac", false), "FLAC");

    EXPECT_EQ(MediaBadgeFormatter::shortLangLabel("eng"), "EN");
    EXPECT_EQ(MediaBadgeFormatter::shortLangLabel("en-US"), "EN");
    EXPECT_EQ(MediaBadgeFormatter::shortLangLabel("ell"), "EL");
    EXPECT_EQ(MediaBadgeFormatter::shortLangLabel("gre"), "EL");
    EXPECT_EQ(MediaBadgeFormatter::shortLangLabel("jpn"), "JA");
    EXPECT_EQ(MediaBadgeFormatter::shortLangLabel("und"), "");

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(TestMediaBadgeFormatter, BuildsSummaryAndFillsRenameMetadataWithoutOverwriting) {
    TechInfo info{};
    info.width = 3840U;
    info.height = 2160U;
    info.videoCodec = "V_MPEGH/ISO/HEVC";
    info.videoBitDepth = 10U;
    info.hdrFormat = HdrFormat::Hdr10;
    info.audioStreams.push_back(AudioStreamInfo{"A_TRUEHD", "eng", "Atmos", 48000U, 0U, 8U, true, false, true});
    info.audioStreams.push_back(AudioStreamInfo{"A_EAC3", "ell", "", 48000U, 0U, 6U, false, false, false});
    info.audioStreams.push_back(AudioStreamInfo{"A_EAC3", "eng", "Commentary", 48000U, 0U, 2U, false, false, false});
    info.subtitleStreams.push_back(SubtitleStreamInfo{"S_HDMV/PGS", "eng", "SDH", true, false, true});
    info.subtitleStreams.push_back(SubtitleStreamInfo{"S_TEXT/UTF8", "ell", "", false, true, false});

    const std::vector<MediaBadge> badges{MediaBadgeFormatter::buildBadges(info)};
    ASSERT_EQ(badges.size(), 7U);
    EXPECT_EQ(badges[0].category, BadgeCategory::Resolution);
    EXPECT_EQ(badges[0].label, "4K");
    EXPECT_EQ(badges[1].label, "HDR10");
    EXPECT_EQ(badges[2].label, "HEVC");
    EXPECT_EQ(badges[3].label, "Atmos");
    EXPECT_EQ(badges[4].label, "7.1");
    EXPECT_EQ(badges[5].label, "EN/EL");
    EXPECT_EQ(badges[6].label, "SUB:EN,EL");

    EXPECT_EQ(MediaBadgeFormatter::formatBadgeSummary(info),
              "4K | HDR10 | HEVC | Atmos | 7.1 | EN/EL | SUB:EN,EL");

    // Pre-populated resolution must not be overwritten by fillRenameMeta().
    tfm::file::RenameMetadata meta{};
    meta.title = "Dune";
    meta.resolution = "2160p";
    MediaBadgeFormatter::fillRenameMeta(info, meta);
    EXPECT_EQ(meta.resolution, "2160p");
    EXPECT_EQ(meta.codec, "HEVC");
    EXPECT_EQ(meta.hdr, "HDR10");
    EXPECT_EQ(meta.bitDepth, "10bit");
    EXPECT_EQ(meta.audioCodec, "Atmos");
    EXPECT_EQ(meta.audioChannels, "7.1");
    EXPECT_EQ(meta.audioLangs, "en-el");
    EXPECT_EQ(meta.subLangs, "en-el");

    // SDR 10-bit video falls back to "10-bit" badge instead of HDR.
    TechInfo sdr10{};
    sdr10.width = 1920U;
    sdr10.height = 1080U;
    sdr10.videoCodec = "avc1";
    sdr10.videoBitDepth = 10U;
    EXPECT_EQ(MediaBadgeFormatter::formatBadgeSummary(sdr10), "1080p | 10-bit | AVC");
}

} // namespace
