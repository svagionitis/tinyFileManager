/// @file TestMediaDuplicateFinder.cpp
/// @brief Unit, cache, quality-ranking, zero-heap, MC/DC, and fault-injection tests for MediaDuplicateFinder.

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <array>
#include <atomic>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IMediaDecoder.h"
#include "MediaDuplicateFinder.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MemoryCatalogStore.h"
#include "MockFileSystem.h"
#include "PerceptualHash.h"
#include "ZeroHeapGuard.h"

namespace {

constexpr double kTwoPi{6.28318530717958647692};

std::array<std::uint8_t, tfm::media::kVideoHashPixels> makeFrame32(int variant,
                                                                   std::uint64_t tsMs,
                                                                   int brightnessOffset) {
    std::array<std::uint8_t, tfm::media::kVideoHashPixels> frame{};
    const double phase{static_cast<double>(tsMs) * 0.000001};
    for (std::uint32_t y{0U}; y < tfm::media::kVideoHashHeight; ++y) {
        const double ny{static_cast<double>(y) / 32.0};
        for (std::uint32_t x{0U}; x < tfm::media::kVideoHashWidth; ++x) {
            const double nx{static_cast<double>(x) / 32.0};
            double v{0.0};
            if (variant == 0) {
                v = 115.0 + (60.0 * std::sin((nx * 3.1) + phase)) +
                    (45.0 * std::cos((ny * 4.2) + phase)) + (25.0 * std::sin((nx + ny) * 4.5));
            } else {
                v = 128.0 - (68.0 * std::cos((nx * 8.3) + phase)) +
                    (52.0 * std::sin((ny * 7.1) - phase));
            }
            int px{static_cast<int>(std::lround(v)) + brightnessOffset};
            if (px < 0) {
                px = 0;
            }
            if (px > 255) {
                px = 255;
            }
            frame[(static_cast<std::size_t>(y) * 32U) + x] = static_cast<std::uint8_t>(px);
        }
    }
    return frame;
}

std::vector<std::int16_t> makeSongPcm(int songVariant, double gain, std::size_t leadSilence) {
    const std::size_t signalLen{tfm::media::kAudioSampleRateHz * 6U};
    std::vector<std::int16_t> samples(leadSilence + signalLen, 0);
    for (std::size_t i{0U}; i < signalLen; ++i) {
        const double t{static_cast<double>(i) / static_cast<double>(tfm::media::kAudioSampleRateHz)};
        double v{0.0};
        if (songVariant == 0) {
            const double f1{420.0 + (240.0 * std::sin(kTwoPi * 0.7 * t))};
            const double f2{980.0 + (320.0 * std::cos(kTwoPi * 1.1 * t))};
            const double env{0.6 + (0.4 * std::sin(kTwoPi * 2.3 * t))};
            v = env * ((0.55 * std::sin(kTwoPi * f1 * t)) + (0.45 * std::sin(kTwoPi * f2 * t)));
        } else {
            const double f1{620.0 + (180.0 * std::cos(kTwoPi * 1.9 * t))};
            const double f2{1540.0 + (220.0 * std::sin(kTwoPi * 0.4 * t))};
            v = (0.5 * std::cos(kTwoPi * f1 * t)) + (0.5 * std::sin(kTwoPi * f2 * t));
        }
        const double scaled{v * gain * 18000.0};
        samples[leadSilence + i] = static_cast<std::int16_t>(std::lround(scaled));
    }
    return samples;
}

class MockDupDecoder final : public tfm::media::IMediaDecoder {
public:
    struct VideoSpec {
        int variant{0};
        int brightness{0};
        tfm::media::DecodeError err{tfm::media::DecodeError::Ok};
    };
    struct AudioSpec {
        int variant{0};
        double gain{1.0};
        std::size_t leadSilence{0U};
        tfm::media::DecodeError err{tfm::media::DecodeError::Ok};
    };

    std::map<std::string, VideoSpec> videos{};
    std::map<std::string, AudioSpec> audios{};
    mutable std::atomic<std::uint32_t> videoCalls{0U};
    mutable std::atomic<std::uint32_t> audioCalls{0U};
    tfm::file::CancelSource* cancelOnSecondCall{nullptr};

    [[nodiscard]] bool isAvailable() const noexcept override { return true; }
    [[nodiscard]] std::string_view backendName() const noexcept override { return "mock"; }

    [[nodiscard]] tfm::media::DecodeError decodeVideoFrames(
        std::string_view path,
        const std::vector<std::uint64_t>& timestampsMs,
        const tfm::file::CancelToken& cancel,
        std::vector<tfm::media::VideoFrame32>& outFrames) const override {
        outFrames.clear();
        const std::uint32_t callNum{videoCalls.fetch_add(1U) + 1U};
        if (cancelOnSecondCall != nullptr && callNum >= 2U) {
            cancelOnSecondCall->cancel();
        }
        if (cancel.isCanceled()) {
            return tfm::media::DecodeError::Canceled;
        }
        const auto it{videos.find(std::string{path})};
        if (it == videos.end()) {
            return tfm::media::DecodeError::IoError;
        }
        if (it->second.err != tfm::media::DecodeError::Ok) {
            return it->second.err;
        }
        for (std::uint64_t ts : timestampsMs) {
            tfm::media::VideoFrame32 f{};
            f.timestampMs = ts;
            f.gray = makeFrame32(it->second.variant, ts, it->second.brightness);
            outFrames.push_back(f);
        }
        return tfm::media::DecodeError::Ok;
    }

    [[nodiscard]] tfm::media::DecodeError decodeAudioPcm(
        std::string_view path,
        std::uint32_t,
        const tfm::file::CancelToken& cancel,
        tfm::media::AudioPcmBuffer& outPcm) const override {
        outPcm = tfm::media::AudioPcmBuffer{};
        audioCalls.fetch_add(1U);
        if (cancel.isCanceled()) {
            return tfm::media::DecodeError::Canceled;
        }
        const auto it{audios.find(std::string{path})};
        if (it == audios.end()) {
            return tfm::media::DecodeError::IoError;
        }
        if (it->second.err != tfm::media::DecodeError::Ok) {
            return it->second.err;
        }
        outPcm.sampleRateHz = tfm::media::kAudioSampleRateHz;
        outPcm.samples = makeSongPcm(it->second.variant, it->second.gain, it->second.leadSilence);
        outPcm.durationMs = (static_cast<std::uint64_t>(outPcm.samples.size()) * 1000ULL) /
                            tfm::media::kAudioSampleRateHz;
        return tfm::media::DecodeError::Ok;
    }
};

TEST(MediaDuplicateFinderTests, VideoPerceptualMatches720pVs1080pAndRanks1080pKeep) {
    tfm::test::MockFileSystem fs{};
    MockDupDecoder decoder{};
    decoder.videos["/lib/movie_720p.mp4"] = {0, 0, tfm::media::DecodeError::Ok};
    decoder.videos["/lib/movie_1080p.mkv"] = {0, 4, tfm::media::DecodeError::Ok};
    decoder.videos["/lib/other_movie.mkv"] = {1, 0, tfm::media::DecodeError::Ok};

    tfm::media::MediaDupCandidate c720{};
    c720.kind = tfm::media::MediaDupKind::Video;
    c720.sourceId = tfm::media::MediaId{1U};
    c720.relativePath = "movie_720p.mp4";
    c720.fullPath = "/lib/movie_720p.mp4";
    c720.title = "Alpha";
    c720.fileSize = tfm::file::FileSize{1500000000ULL};
    c720.tech.width = 1280U;
    c720.tech.height = 720U;
    c720.tech.videoCodec = "h264";
    c720.tech.audioChannels = 2U;
    c720.tech.durationMs = 6000000U;

    tfm::media::MediaDupCandidate c1080{};
    c1080.kind = tfm::media::MediaDupKind::Video;
    c1080.sourceId = tfm::media::MediaId{1U};
    c1080.relativePath = "movie_1080p.mkv";
    c1080.fullPath = "/lib/movie_1080p.mkv";
    c1080.title = "Beta Completely Different Name";
    c1080.fileSize = tfm::file::FileSize{4200000000ULL};
    c1080.tech.width = 1920U;
    c1080.tech.height = 1080U;
    c1080.tech.videoCodec = "hevc";
    c1080.tech.audioChannels = 6U;
    c1080.tech.durationMs = 6005000U;

    tfm::media::MediaDupCandidate cOther{};
    cOther.kind = tfm::media::MediaDupKind::Video;
    cOther.sourceId = tfm::media::MediaId{1U};
    cOther.relativePath = "other_movie.mkv";
    cOther.fullPath = "/lib/other_movie.mkv";
    cOther.title = "Gamma";
    cOther.fileSize = tfm::file::FileSize{2000000000ULL};
    cOther.tech.width = 1920U;
    cOther.tech.height = 1080U;
    cOther.tech.durationMs = 6000000U;

    tfm::media::MediaDupOptions opts{};
    tfm::file::CancelToken cancel{};
    tfm::media::MediaDupReport report{};

    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, &decoder, nullptr, {c720, c1080, cOther}, opts, cancel, report),
              tfm::file::FileError::Ok);

    ASSERT_EQ(report.groups.size(), 1U);
    const tfm::media::MediaDupGroup& grp{report.groups[0]};
    EXPECT_EQ(grp.kind, tfm::media::MediaDupKind::Video);
    EXPECT_TRUE(tfm::media::hasReason(grp.reasonMask, tfm::media::MatchReason::VideoPerceptual));
    ASSERT_EQ(grp.items.size(), 2U);
    EXPECT_EQ(grp.items[0].candidate.fullPath, "/lib/movie_1080p.mkv");
    EXPECT_TRUE(grp.items[0].recommendedKeep);
    EXPECT_EQ(grp.items[1].candidate.fullPath, "/lib/movie_720p.mp4");
    EXPECT_FALSE(grp.items[1].recommendedKeep);
    EXPECT_EQ(grp.reclaimableBytes(), 1500000000ULL);
    EXPECT_EQ(report.totalReclaimableBytes, 1500000000ULL);
}

TEST(MediaDuplicateFinderTests, AudioPerceptualMatchesMp3VsFlacAndRanksFlacKeep) {
    tfm::test::MockFileSystem fs{};
    MockDupDecoder decoder{};
    decoder.audios["/music/track_128k.mp3"] = {0, 0.70, 500U, tfm::media::DecodeError::Ok};
    decoder.audios["/music/track_lossless.flac"] = {0, 1.00, 0U, tfm::media::DecodeError::Ok};
    decoder.audios["/music/different_song.flac"] = {1, 1.00, 0U, tfm::media::DecodeError::Ok};

    tfm::media::MediaDupCandidate mp3{};
    mp3.kind = tfm::media::MediaDupKind::Audio;
    mp3.sourceId = tfm::media::MediaId{2U};
    mp3.relativePath = "track_128k.mp3";
    mp3.fullPath = "/music/track_128k.mp3";
    mp3.fileSize = tfm::file::FileSize{4000000ULL};
    mp3.tech.audioCodec = "mp3";
    mp3.tech.container = "mp3";
    mp3.tech.bitrateKbps = 128U;
    mp3.tech.sampleRateHz = 44100U;
    mp3.tech.durationMs = 6000U;

    tfm::media::MediaDupCandidate flac{};
    flac.kind = tfm::media::MediaDupKind::Audio;
    flac.sourceId = tfm::media::MediaId{2U};
    flac.relativePath = "track_lossless.flac";
    flac.fullPath = "/music/track_lossless.flac";
    flac.fileSize = tfm::file::FileSize{28000000ULL};
    flac.tech.audioCodec = "flac";
    flac.tech.container = "flac";
    flac.tech.bitrateKbps = 950U;
    flac.tech.sampleRateHz = 48000U;
    flac.tech.durationMs = 6000U;

    tfm::media::MediaDupCandidate other{};
    other.kind = tfm::media::MediaDupKind::Audio;
    other.sourceId = tfm::media::MediaId{2U};
    other.relativePath = "different_song.flac";
    other.fullPath = "/music/different_song.flac";
    other.fileSize = tfm::file::FileSize{25000000ULL};
    other.tech.audioCodec = "flac";
    other.tech.durationMs = 6000U;

    tfm::media::MediaDupOptions opts{};
    tfm::file::CancelToken cancel{};
    tfm::media::MediaDupReport report{};

    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, &decoder, nullptr, {mp3, flac, other}, opts, cancel, report),
              tfm::file::FileError::Ok);

    ASSERT_EQ(report.groups.size(), 1U);
    EXPECT_TRUE(tfm::media::hasReason(report.groups[0].reasonMask,
                                      tfm::media::MatchReason::AudioPerceptual));
    ASSERT_EQ(report.groups[0].items.size(), 2U);
    EXPECT_EQ(report.groups[0].items[0].candidate.fullPath, "/music/track_lossless.flac");
    EXPECT_TRUE(report.groups[0].items[0].recommendedKeep);
    EXPECT_EQ(report.groups[0].reclaimableBytes(), 4000000ULL);
}

TEST(MediaDuplicateFinderTests, MetadataFallbackMatchesExternalIdMovieEpisodeAndSongWithoutDecoder) {
    tfm::test::MockFileSystem fs{};
    tfm::media::MediaDupOptions opts{};
    opts.perceptualMode = tfm::media::PerceptualMode::MetadataOnly;

    // 1. Movie by ExternalId + Movie by cleaned title/year/duration.
    tfm::media::Movie m1{};
    m1.sourceId = tfm::media::MediaId{1U};
    m1.title = "The.Matrix.1999.1080p.BluRay.x264";
    m1.year = tfm::media::ReleaseYear::create(1999U);
    m1.externalIds.push_back(tfm::media::ExternalId{"tt0133093", tfm::media::ExternalProvider::Imdb, true});
    tfm::media::MediaFile f1{};
    f1.relativePath = "Matrix.1080p.mkv";
    f1.kind = tfm::file::MediaFileKind::Video;
    f1.size = tfm::file::FileSize{4000000000ULL};
    f1.tech.width = 1920U;
    f1.tech.height = 1080U;
    f1.tech.durationMs = 8160000U;
    m1.files.push_back(f1);

    tfm::media::Movie m2{};
    m2.sourceId = tfm::media::MediaId{1U};
    m2.title = "The Matrix";
    m2.year = tfm::media::ReleaseYear::create(1999U);
    m2.externalIds.push_back(tfm::media::ExternalId{"TT0133093", tfm::media::ExternalProvider::Imdb, true});
    tfm::media::MediaFile f2{};
    f2.relativePath = "Matrix.720p.mp4";
    f2.kind = tfm::file::MediaFileKind::Video;
    f2.size = tfm::file::FileSize{1500000000ULL};
    f2.tech.width = 1280U;
    f2.tech.height = 720U;
    f2.tech.durationMs = 8165000U;
    m2.files.push_back(f2);

    // 2. TV Episode by Show + Season + Episode.
    tfm::media::TvShow s1{};
    s1.sourceId = tfm::media::MediaId{1U};
    s1.title = "Breaking Bad";
    tfm::media::Episode e1{};
    e1.seasonNumber = 1U;
    e1.episodeNumber = 1U;
    e1.title = "Pilot";
    tfm::media::MediaFile ef1{};
    ef1.relativePath = "BB.S01E01.720p.mkv";
    ef1.kind = tfm::file::MediaFileKind::Video;
    ef1.size = tfm::file::FileSize{800000000ULL};
    ef1.tech.width = 1280U;
    ef1.tech.height = 720U;
    e1.files.push_back(ef1);
    tfm::media::Episode e2{e1};
    e2.files[0].relativePath = "BB.S01E01.1080p.mkv";
    e2.files[0].size = tfm::file::FileSize{1800000000ULL};
    e2.files[0].tech.width = 1920U;
    e2.files[0].tech.height = 1080U;
    tfm::media::Season sea{};
    sea.seasonNumber = 1U;
    sea.episodes = {e1, e2};
    s1.seasons.push_back(sea);

    // 3. Song by Artist + Title + Duration.
    tfm::media::Song songA{};
    songA.sourceId = tfm::media::MediaId{2U};
    songA.artistName = "Daft Punk";
    songA.title = "One More Time";
    songA.durationSec = 320U;
    songA.file.relativePath = "one_more_time.mp3";
    songA.file.size = tfm::file::FileSize{5000000ULL};
    songA.file.tech.audioCodec = "mp3";
    songA.file.tech.bitrateKbps = 128U;

    tfm::media::Song songB{songA};
    songB.file.relativePath = "one_more_time.flac";
    songB.file.size = tfm::file::FileSize{32000000ULL};
    songB.file.tech.audioCodec = "flac";
    songB.file.tech.bitrateKbps = 900U;

    std::vector<tfm::media::MediaDupCandidate> all{};
    const auto mv{tfm::media::MediaDuplicateFinder::fromMovies("/movies", {m1, m2})};
    const auto tv{tfm::media::MediaDuplicateFinder::fromTvShows("/tv", {s1})};
    const auto sg{tfm::media::MediaDuplicateFinder::fromSongs("/music", {songA, songB})};
    all.insert(all.end(), mv.begin(), mv.end());
    all.insert(all.end(), tv.begin(), tv.end());
    all.insert(all.end(), sg.begin(), sg.end());

    tfm::file::CancelToken cancel{};
    tfm::media::MediaDupReport report{};
    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, nullptr, nullptr, all, opts, cancel, report),
              tfm::file::FileError::Ok);

    ASSERT_EQ(report.groups.size(), 3U);
    // Groups sorted by reclaimableBytes desc: Movie (1.5GB) > Episode (800MB) > Song (5MB).
    EXPECT_TRUE(tfm::media::hasReason(report.groups[0].reasonMask, tfm::media::MatchReason::ExternalId));
    EXPECT_TRUE(tfm::media::hasReason(report.groups[1].reasonMask, tfm::media::MatchReason::EpisodeNumber));
    EXPECT_TRUE(tfm::media::hasReason(report.groups[2].reasonMask, tfm::media::MatchReason::TitleAndDuration));
}

TEST(MediaDuplicateFinderTests, CacheHitsAndInvalidatesOnMtimeOrSizeChange) {
    tfm::test::MockFileSystem fs{};
    MockDupDecoder decoder{};
    decoder.videos["/lib/a.mkv"] = {0, 0, tfm::media::DecodeError::Ok};
    decoder.videos["/lib/b.mkv"] = {0, 2, tfm::media::DecodeError::Ok};

    tfm::media::MemoryCatalogStore cache{};
    tfm::media::MediaDupCandidate a{};
    a.kind = tfm::media::MediaDupKind::Video;
    a.sourceId = tfm::media::MediaId{3U};
    a.relativePath = "a.mkv";
    a.fullPath = "/lib/a.mkv";
    a.fileSize = tfm::file::FileSize{1000000ULL};
    a.mtime = tfm::file::FileTimestamp{1700000000000};
    a.tech.durationMs = 120000U;

    tfm::media::MediaDupCandidate b{a};
    b.relativePath = "b.mkv";
    b.fullPath = "/lib/b.mkv";

    tfm::media::MediaDupOptions opts{};
    tfm::file::CancelToken cancel{};
    tfm::media::MediaDupReport rep1{};

    // Pass 1: cold cache -> 2 misses, 2 decoder calls.
    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, &decoder, &cache, {a, b}, opts, cancel, rep1),
              tfm::file::FileError::Ok);
    EXPECT_EQ(rep1.cacheHits, 0U);
    EXPECT_EQ(rep1.cacheMisses, 2U);
    EXPECT_EQ(decoder.videoCalls.load(), 2U);
    ASSERT_EQ(rep1.groups.size(), 1U);

    // Pass 2: warm cache -> 2 hits, 0 new decoder calls.
    tfm::media::MediaDupReport rep2{};
    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, &decoder, &cache, {a, b}, opts, cancel, rep2),
              tfm::file::FileError::Ok);
    EXPECT_EQ(rep2.cacheHits, 2U);
    EXPECT_EQ(rep2.cacheMisses, 0U);
    EXPECT_EQ(decoder.videoCalls.load(), 2U);
    ASSERT_EQ(rep2.groups.size(), 1U);

    // Pass 3: mtime changed on 'a' and size changed on 'b' -> both invalidated and recomputed.
    a.mtime = tfm::file::FileTimestamp{1700000009999};
    b.fileSize = tfm::file::FileSize{2000000ULL};
    tfm::media::MediaDupReport rep3{};
    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, &decoder, &cache, {a, b}, opts, cancel, rep3),
              tfm::file::FileError::Ok);
    EXPECT_EQ(rep3.cacheHits, 0U);
    EXPECT_EQ(rep3.cacheMisses, 2U);
    EXPECT_EQ(decoder.videoCalls.load(), 4U);
}

TEST(MediaDuplicateFinderTests, QualityRankerHierarchyIsDeterministicAndZeroHeap) {
    tfm::media::TechInfo v4k{};
    v4k.width = 3840U;
    v4k.height = 2160U;
    v4k.videoCodec = "av1";
    v4k.audioChannels = 8U;

    tfm::media::TechInfo v1080Hevc{};
    v1080Hevc.width = 1920U;
    v1080Hevc.height = 1080U;
    v1080Hevc.videoCodec = "hevc";
    v1080Hevc.audioChannels = 6U;

    tfm::media::TechInfo v1080H264{};
    v1080H264.width = 1920U;
    v1080H264.height = 1080U;
    v1080H264.videoCodec = "h264";
    v1080H264.audioChannels = 6U;

    tfm::media::TechInfo v720{};
    v720.width = 1280U;
    v720.height = 720U;
    v720.videoCodec = "h264";
    v720.audioChannels = 2U;

    tfm::media::TechInfo aFlac{};
    aFlac.audioCodec = "flac";
    aFlac.container = "flac";
    aFlac.bitrateKbps = 900U;
    aFlac.sampleRateHz = 96000U;

    tfm::media::TechInfo aMp3High{};
    aMp3High.audioCodec = "mp3";
    aMp3High.container = "mp3";
    aMp3High.bitrateKbps = 320U;
    aMp3High.sampleRateHz = 44100U;

    tfm::media::TechInfo aMp3Low{};
    aMp3Low.audioCodec = "mp3";
    aMp3Low.container = "mp3";
    aMp3Low.bitrateKbps = 128U;
    aMp3Low.sampleRateHz = 44100U;

    std::uint64_t s4k{0U};
    std::uint64_t s1080Hevc{0U};
    std::uint64_t s1080H264{0U};
    std::uint64_t s720{0U};
    std::uint64_t sFlac{0U};
    std::uint64_t sMp3High{0U};
    std::uint64_t sMp3Low{0U};

    {
        tfm::test::ZeroHeapGuard guard{};
        s4k = tfm::media::QualityRanker::scoreVideo(v4k, 8000000000ULL);
        s1080Hevc = tfm::media::QualityRanker::scoreVideo(v1080Hevc, 4000000000ULL);
        s1080H264 = tfm::media::QualityRanker::scoreVideo(v1080H264, 4000000000ULL);
        s720 = tfm::media::QualityRanker::scoreVideo(v720, 1500000000ULL);
        sFlac = tfm::media::QualityRanker::scoreAudio(aFlac, 30000000ULL);
        sMp3High = tfm::media::QualityRanker::scoreAudio(aMp3High, 8000000ULL);
        sMp3Low = tfm::media::QualityRanker::scoreAudio(aMp3Low, 3000000ULL);
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    EXPECT_GT(s4k, s1080Hevc);
    EXPECT_GT(s1080Hevc, s1080H264);
    EXPECT_GT(s1080H264, s720);
    EXPECT_GT(sFlac, sMp3High);
    EXPECT_GT(sMp3High, sMp3Low);
}

TEST(MediaDuplicateFinderTests, McdcFaultInjectionUnionFindFilterAndCancellation) {
    tfm::test::MockFileSystem fs{};
    MockDupDecoder decoder{};
    decoder.videos["/v/a.mkv"] = {0, 0, tfm::media::DecodeError::Ok};
    decoder.videos["/v/b.mkv"] = {0, 3, tfm::media::DecodeError::Ok};
    decoder.videos["/v/c.mkv"] = {0, 0, tfm::media::DecodeError::Timeout};

    tfm::media::MediaDupCandidate a{};
    a.kind = tfm::media::MediaDupKind::Video;
    a.fullPath = "/v/a.mkv";
    a.title = "Same Movie";
    a.year = 2020U;
    a.fileSize = tfm::file::FileSize{1000000ULL};
    a.tech.durationMs = 5000000U;

    tfm::media::MediaDupCandidate b{a};
    b.fullPath = "/v/b.mkv";
    b.fileSize = tfm::file::FileSize{2000000ULL};

    // 'c' times out on decode, gets logged in skipped, yet still clusters via TitleAndDuration!
    tfm::media::MediaDupCandidate c{a};
    c.fullPath = "/v/c.mkv";
    c.fileSize = tfm::file::FileSize{3000000ULL};

    tfm::media::MediaDupCandidate audioIgnored{};
    audioIgnored.kind = tfm::media::MediaDupKind::Audio;
    audioIgnored.fullPath = "/a/song.mp3";

    tfm::media::MediaDupOptions opts{};
    opts.filter = tfm::media::MediaDupFilter::VideoOnly;
    tfm::file::CancelToken cancel{};
    tfm::media::MediaDupReport report{};

    std::uint32_t progressEvents{0U};
    ASSERT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs,
                  &decoder,
                  nullptr,
                  {a, b, c, audioIgnored},
                  opts,
                  cancel,
                  report,
                  [&progressEvents](const tfm::media::MediaDupProgress&) { ++progressEvents; }),
              tfm::file::FileError::Ok);

    EXPECT_EQ(report.candidatesEvaluated, 3U);
    EXPECT_GT(progressEvents, 0U);
    ASSERT_EQ(report.skipped.size(), 1U);
    EXPECT_EQ(report.skipped[0].error, tfm::media::DecodeError::Timeout);
    ASSERT_EQ(report.groups.size(), 1U);
    EXPECT_EQ(report.groups[0].items.size(), 3U);

    // Mid-run cancellation must abort cleanly with FileError::IoError.
    tfm::file::CancelSource midCancel{};
    decoder.videoCalls.store(0U);
    decoder.cancelOnSecondCall = &midCancel;
    tfm::media::MediaDupReport canceledRep{};
    EXPECT_EQ(tfm::media::MediaDuplicateFinder::find(
                  fs, &decoder, nullptr, {a, b, c}, opts, midCancel.token(), canceledRep),
              tfm::file::FileError::IoError);
}

} // namespace
