/// @file TestMediaInfoFormatter.cpp
/// @brief Unit and edge-case tests for MediaInfoFormatter, audio badges, snapshot TechInfo, and music probing.
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "CatalogSnapshotCodec.h"
#include "ContentHasher.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IMediaProbe.h"
#include "MediaBadgeFormatter.h"
#include "MediaEntities.h"
#include "MediaInfoFormatter.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"

namespace tfm::media {

namespace {

class StubMediaProbe final : public IMediaProbe {
public:
    mutable std::size_t calls{0U};
    TechInfo videoInfo{};
    TechInfo audioInfo{};
    ProbeError errorToReturn{ProbeError::Ok};

    [[nodiscard]] ProbeError probe(const tfm::file::IFileSystem& /*fs*/,
                                   std::string_view path,
                                   TechInfo& outInfo) const override {
        ++calls;
        if (errorToReturn != ProbeError::Ok) {
            return errorToReturn;
        }
        if (path.find(".flac") != std::string_view::npos ||
            path.find(".mp3") != std::string_view::npos) {
            outInfo = audioInfo;
        } else {
            outInfo = videoInfo;
        }
        return ProbeError::Ok;
    }
};

void recomputeSnapshotSha256(std::vector<std::uint8_t>& bytes) {
    ASSERT_GE(bytes.size(), 32U);
    tfm::file::ContentHasher hasher{};
    hasher.update(bytes.data(), bytes.size() - 32U);
    const auto digest{hasher.finalize().bytes()};
    for (std::size_t i{0U}; i < 32U; ++i) {
        bytes[bytes.size() - 32U + i] = digest[i];
    }
}

} // namespace

TEST(MediaInfoFormatterTests, FormatsUnprobedAndRichMovieDetails) {
    // Unprobed movie with no files.
    Movie emptyMovie{};
    emptyMovie.title = "Unknown Film";
    const std::string emptyText{MediaInfoFormatter::formatMovieDetails(emptyMovie)};
    EXPECT_NE(emptyText.find("Movie: Unknown Film"), std::string::npos);
    EXPECT_NE(emptyText.find("File: (None)"), std::string::npos);
    EXPECT_NE(emptyText.find("(Not probed)"), std::string::npos);

    // Rich 4K HDR10+ 3D BDMV movie with multiple audio & subtitle streams.
    Movie m{};
    m.title = "Blade Runner 2049";
    m.year = ReleaseYear::create(2017U);
    m.runtime = RuntimeSeconds::fromMinutes(164U);
    m.watched = true;
    m.genres = {"Sci-Fi", "Drama"};
    m.tags = {"4K-HDR"};
    m.plot = "A young blade runner discovers a long-buried secret.";

    MediaFile mf{};
    mf.relativePath = "Blade Runner 2049 (2017)/BDMV/STREAM/00001.m2ts";
    mf.size = tfm::file::FileSize{4294967296ULL};
    mf.kind = tfm::file::MediaFileKind::Video;
    mf.tech.container = "m2ts";
    mf.tech.durationMs = 9840000ULL;
    mf.tech.overallBitrateKbps = 58420U;
    mf.tech.videoCodec = "V_MPEGH/ISO/HEVC";
    mf.tech.width = 3840U;
    mf.tech.height = 2160U;
    mf.tech.aspectRatio = 2.39;
    mf.tech.frameRateFps = 23.976;
    mf.tech.videoBitDepth = 10U;
    mf.tech.hdrFormat = HdrFormat::DolbyVision;
    mf.tech.stereo3D = Stereo3DFormat::Mvc;
    mf.tech.discFormat = DiscFormat::Bdmv;
    mf.tech.discMainStream = "BDMV/STREAM/00001.m2ts";

    AudioStreamInfo a1{};
    a1.codec = "A_TRUEHD";
    a1.channels = 8U;
    a1.sampleRateHz = 48000U;
    a1.bitrateKbps = 4500U;
    a1.language = "eng";
    a1.title = "Main Atmos";
    a1.isDefault = true;
    a1.hasAtmos = true;

    AudioStreamInfo a2{};
    a2.codec = "A_AC3";
    a2.channels = 2U;
    a2.sampleRateHz = 48000U;
    a2.bitrateKbps = 192U;
    a2.language = "ell";
    a2.isForced = true;
    mf.tech.audioStreams = {a1, a2};

    SubtitleStreamInfo s1{};
    s1.codec = "S_HDMV/PGS";
    s1.language = "eng";
    s1.title = "SDH";
    s1.isDefault = true;
    s1.isHearingImpaired = true;
    mf.tech.subtitleStreams = {s1};

    m.files.push_back(mf);

    const std::string details{MediaInfoFormatter::formatMovieDetails(m)};
    EXPECT_NE(details.find("Blade Runner 2049 (2017)"), std::string::npos);
    EXPECT_NE(details.find("Container: m2ts | 2:44:00 | 58.42 Mbps"), std::string::npos);
    EXPECT_NE(details.find("Disc: BDMV (BDMV/STREAM/00001.m2ts)"), std::string::npos);
    EXPECT_NE(details.find("Video: HEVC | 3840x2160 (4K) | 2.39:1 | 23.976 fps | 10-bit | DV | 3D MVC"),
              std::string::npos);
    EXPECT_NE(details.find("Audio #1: Atmos 7.1 | 48 kHz | 4500 kbps | EN \"Main Atmos\" [Default]"),
              std::string::npos);
    EXPECT_NE(details.find("Audio #2: AC3 2.0 | 48 kHz | 192 kbps | EL [Forced]"),
              std::string::npos);
    EXPECT_NE(details.find("Subtitle #1: EN | S_HDMV/PGS \"SDH\" [Default] [SDH]"),
              std::string::npos);
}

TEST(MediaInfoFormatterTests, FormatsSongDetailsAndAudioOnlyBadges) {
    Song s{};
    s.title = "Time";
    s.artistName = "Pink Floyd";
    s.albumTitle = "The Dark Side of the Moon";
    s.year = ReleaseYear::create(1973U);
    s.trackNumber = TrackNumber::create(4U);
    s.discNumber = DiscNumber::create(1U);
    s.durationSec = 413U;
    s.genres = {"Progressive Rock"};
    s.file.relativePath = "Pink Floyd/DSOTM/04 - Time.flac";
    s.file.size = tfm::file::FileSize{48000000ULL};
    s.file.kind = tfm::file::MediaFileKind::Audio;
    s.file.tech.container = "flac";
    s.file.tech.durationMs = 413000ULL;
    s.file.tech.audioCodec = "flac";
    s.file.tech.audioChannels = 2U;
    s.file.tech.sampleRateHz = 44100U;
    s.file.tech.bitrateKbps = 928U;

    const std::string details{MediaInfoFormatter::formatSongDetails(s)};
    EXPECT_NE(details.find("Song: Time"), std::string::npos);
    EXPECT_NE(details.find("Artist: Pink Floyd"), std::string::npos);
    EXPECT_NE(details.find("Track: 4 (Disc 1)"), std::string::npos);
    EXPECT_NE(details.find("Container: flac | 06:53"), std::string::npos);
    EXPECT_NE(details.find("Audio: FLAC 2.0 | 44.1 kHz | 928 kbps"), std::string::npos);

    const std::string summary{MediaBadgeFormatter::formatBadgeSummary(s.file.tech)};
    EXPECT_EQ(summary, "FLAC | 2.0 | 44.1 kHz | 928 kbps");

    // Non-finite and negative float edge cases must not produce NaN/inf text.
    TechInfo edge{};
    edge.videoCodec = "avc1";
    edge.width = 1920U;
    edge.height = 1080U;
    edge.frameRateFps = std::numeric_limits<double>::quiet_NaN();
    edge.aspectRatio = -1.5;
    const auto edgeLines{MediaInfoFormatter::formatTechInfo(edge)};
    ASSERT_FALSE(edgeLines.empty());
    EXPECT_EQ(edgeLines.front().find("nan"), std::string::npos);
    EXPECT_EQ(edgeLines.front().find("inf"), std::string::npos);
}

TEST(MediaInfoFormatterTests, SnapshotRoundTripsFullTechInfoAndRejectsBounds) {
    SourceCatalogSnapshot snap{};
    snap.sourceId = MediaId{7U};
    snap.kind = DataSourceKind::Movies;

    Movie m{};
    m.id = MediaId{1U};
    m.sourceId = MediaId{7U};
    m.title = "Dune";
    MediaFile mf{};
    mf.relativePath = "Dune.mkv";
    mf.kind = tfm::file::MediaFileKind::Video;
    mf.tech.container = "mkv";
    mf.tech.videoCodec = "V_MPEGH/ISO/HEVC";
    mf.tech.width = 3840U;
    mf.tech.height = 2160U;
    mf.tech.sampleRateHz = 48000U;
    mf.tech.bitrateKbps = 4500U;
    mf.tech.overallBitrateKbps = 60000U;
    mf.tech.frameRateFps = 23.976;
    mf.tech.aspectRatio = 2.39;
    mf.tech.stereo3D = Stereo3DFormat::Sbs;
    mf.tech.discFormat = DiscFormat::Bdmv;
    mf.tech.discMainStream = "BDMV/STREAM/00002.m2ts";
    mf.tech.audioStreams.push_back(AudioStreamInfo{"A_TRUEHD", "eng", "Atmos", 48000U, 4500U, 8U, true, false, true});
    mf.tech.subtitleStreams.push_back(SubtitleStreamInfo{"S_TEXT/UTF8", "ell", "Greek", false, true, true});
    m.files.push_back(mf);
    snap.movies.push_back(m);

    Song sg{};
    sg.id = MediaId{2U};
    sg.sourceId = MediaId{7U};
    sg.title = "Song";
    sg.file.relativePath = "song.flac";
    sg.file.kind = tfm::file::MediaFileKind::Audio;
    sg.file.tech.audioCodec = "flac";
    sg.file.tech.sampleRateHz = 96000U;
    sg.file.tech.bitrateKbps = 2400U;
    sg.file.tech.audioChannels = 2U;
    snap.songs.push_back(sg);

    std::vector<std::uint8_t> bytes{};
    ASSERT_TRUE(CatalogSnapshotCodec::encode(snap, bytes));

    SourceCatalogSnapshot decoded{};
    ASSERT_TRUE(CatalogSnapshotCodec::decode(bytes, decoded));
    ASSERT_EQ(decoded.movies.size(), 1U);
    ASSERT_EQ(decoded.movies[0].files.size(), 1U);
    const TechInfo& mt{decoded.movies[0].files[0].tech};
    EXPECT_EQ(mt.overallBitrateKbps, 60000U);
    EXPECT_DOUBLE_EQ(mt.frameRateFps, 23.976);
    EXPECT_DOUBLE_EQ(mt.aspectRatio, 2.39);
    EXPECT_EQ(mt.stereo3D, Stereo3DFormat::Sbs);
    EXPECT_EQ(mt.discFormat, DiscFormat::Bdmv);
    EXPECT_EQ(mt.discMainStream, "BDMV/STREAM/00002.m2ts");
    ASSERT_EQ(mt.audioStreams.size(), 1U);
    EXPECT_TRUE(mt.audioStreams[0].hasAtmos);
    EXPECT_EQ(mt.audioStreams[0].language, "eng");
    ASSERT_EQ(mt.subtitleStreams.size(), 1U);
    EXPECT_TRUE(mt.subtitleStreams[0].isHearingImpaired);
    EXPECT_TRUE(mt.subtitleStreams[0].isForced);

    ASSERT_EQ(decoded.songs.size(), 1U);
    EXPECT_EQ(decoded.songs[0].file.tech.sampleRateHz, 96000U);
    EXPECT_EQ(decoded.songs[0].file.tech.bitrateKbps, 2400U);

    // Stale version (1) must be rejected cleanly even with valid SHA-256.
    std::vector<std::uint8_t> stale{bytes};
    stale[8] = 1U;
    stale[9] = 0U;
    stale[10] = 0U;
    stale[11] = 0U;
    recomputeSnapshotSha256(stale);
    SourceCatalogSnapshot dummy{};
    EXPECT_FALSE(CatalogSnapshotCodec::decode(stale, dummy));

    // Encoding more than kMaxStreamsPerKind must fail cleanly.
    SourceCatalogSnapshot overSnap{snap};
    overSnap.movies[0].files[0].tech.audioStreams.resize(CatalogSnapshotCodec::kMaxStreamsPerKind + 1U);
    std::vector<std::uint8_t> overBytes{};
    EXPECT_FALSE(CatalogSnapshotCodec::encode(overSnap, overBytes));
}

TEST(MediaInfoFormatterTests, IndexerProbesSongsAndMoviesAndBackfillsDurations) {
    tfm::test::MockFileSystem fs{};
    MediaScanSettings cfg{};
    EXPECT_TRUE(cfg.probeMediaOnScan);
    cfg.parseNfoOnScan = false;

    StubMediaProbe stub{};
    stub.videoInfo.container = "mkv";
    stub.videoInfo.videoCodec = "V_MPEGH/ISO/HEVC";
    stub.videoInfo.width = 1920U;
    stub.videoInfo.height = 1080U;
    stub.videoInfo.durationMs = 7200000ULL; // 120 min

    stub.audioInfo.container = "flac";
    stub.audioInfo.audioCodec = "flac";
    stub.audioInfo.sampleRateHz = 44100U;
    stub.audioInfo.bitrateKbps = 1024U;
    stub.audioInfo.audioChannels = 2U;
    stub.audioInfo.durationMs = 245900ULL; // 245s

    const std::vector<tfm::file::ScannedEntry> entries{
        tfm::file::ScannedEntry{*tfm::file::RelativePath::create("Movies/Inception (2010)/Inception.mkv"),
                                tfm::file::FileStat{1000U, 100, false},
                                tfm::file::MediaFileKind::Video},
        tfm::file::ScannedEntry{*tfm::file::RelativePath::create("Artist/Album/01 - Track One.flac"),
                                tfm::file::FileStat{500U, 100, false},
                                tfm::file::MediaFileKind::Audio}};

    std::vector<IndexProgress> progressLog{};
    IndexProbeOptions opts{};
    opts.probe = &stub;
    opts.onProgress = [&progressLog](const IndexProgress& p) { progressLog.push_back(p); };

    const AutoIndexResult res{MediaLibraryIndexer::indexAuto(fs, MediaId{1U}, "/lib", entries, cfg, opts)};
    EXPECT_EQ(stub.calls, 2U);
    ASSERT_EQ(progressLog.size(), 2U);
    EXPECT_EQ(progressLog[0].completed, 1U);
    EXPECT_EQ(progressLog[0].total, 2U);
    EXPECT_EQ(progressLog[1].completed, 2U);
    EXPECT_EQ(progressLog[1].total, 2U);
    EXPECT_FALSE(progressLog[1].currentFile.empty());

    ASSERT_EQ(res.movies.size(), 1U);
    ASSERT_TRUE(res.movies[0].runtime.has_value());
    EXPECT_EQ(res.movies[0].runtime->value(), 7200U);
    EXPECT_EQ(res.movies[0].files[0].tech.width, 1920U);

    ASSERT_EQ(res.songs.size(), 1U);
    EXPECT_EQ(res.songs[0].durationSec, 245U);
    EXPECT_EQ(res.songs[0].file.tech.sampleRateHz, 44100U);
    EXPECT_EQ(res.songs[0].file.tech.bitrateKbps, 1024U);

    // Unchanged files reuse priorFiles TechInfo with 0 probe calls.
    PriorMediaFileMap prior{};
    prior[res.movies[0].files[0].relativePath] = res.movies[0].files[0];
    prior[res.songs[0].file.relativePath] = res.songs[0].file;
    stub.calls = 0U;
    progressLog.clear();
    opts.priorFiles = &prior;
    const AutoIndexResult cached{MediaLibraryIndexer::indexAuto(fs, MediaId{1U}, "/lib", entries, cfg, opts)};
    EXPECT_EQ(stub.calls, 0U);
    EXPECT_TRUE(progressLog.empty());
    ASSERT_EQ(cached.songs.size(), 1U);
    EXPECT_EQ(cached.songs[0].file.tech.sampleRateHz, 44100U);
    EXPECT_EQ(cached.songs[0].durationSec, 245U);

    // Changed mtime invalidates cache and triggers re-probe for that file only.
    std::vector<tfm::file::ScannedEntry> modified{entries};
    modified[1].stat.mtimeMs = 200;
    stub.calls = 0U;
    progressLog.clear();
    const AutoIndexResult reprobed{MediaLibraryIndexer::indexAuto(fs, MediaId{1U}, "/lib", modified, cfg, opts)};
    EXPECT_EQ(stub.calls, 1U);
    ASSERT_EQ(progressLog.size(), 1U);
    EXPECT_EQ(progressLog[0].completed, 1U);
    EXPECT_EQ(progressLog[0].total, 1U);

    // Cooperative cancellation mid-probing stops remaining probes immediately.
    tfm::file::CancelSource cancelSrc{};
    const tfm::file::CancelToken cancel{cancelSrc.token()};
    stub.calls = 0U;
    opts.priorFiles = nullptr;
    opts.cancel = &cancel;
    opts.onProgress = [&cancelSrc](const IndexProgress&) { cancelSrc.cancel(); };
    static_cast<void>(MediaLibraryIndexer::indexAuto(fs, MediaId{1U}, "/lib", entries, cfg, opts));
    EXPECT_EQ(stub.calls, 1U);

    // When probeMediaOnScan is false, probe must never be invoked.
    cfg.probeMediaOnScan = false;
    stub.calls = 0U;
    IndexProbeOptions offOpts{};
    offOpts.probe = &stub;
    const AutoIndexResult skipped{MediaLibraryIndexer::indexAuto(fs, MediaId{1U}, "/lib", entries, cfg, offOpts)};
    EXPECT_EQ(stub.calls, 0U);
    ASSERT_EQ(skipped.songs.size(), 1U);
    EXPECT_EQ(skipped.songs[0].durationSec, 0U);
}

} // namespace tfm::media
