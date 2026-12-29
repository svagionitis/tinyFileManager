/// @file TestMatchingQuality.cpp
/// @brief Edge-case, MC/DC, zero-heap, and regression tests for Section 2.5 Matching & Quality.
#include <cstddef>
#include <cstdint>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "ArtworkDownloader.h"
#include "FileTypes.h"
#include "IScraper.h"
#include "MatchPinStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "ScrapeMatchSession.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "SubtitleDownloader.h"
#include "SubtitleEncoding.h"
#include "ZeroHeapGuard.h"

namespace tfm::scraper {
namespace {

class StubMetaScraper final : public IMetadataScraper {
public:
    StubMetaScraper(std::string_view idStr, std::vector<SearchResult> results)
        : id_{*ScraperId::create(idStr)}, results_{std::move(results)} {}

    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return "Stub"; }
    [[nodiscard]] ScraperCaps capabilities() const noexcept override {
        ScraperCaps c{};
        c.metadata = true;
        return c;
    }
    void configure(const ScraperConfig& /*config*/) override {}
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }
    [[nodiscard]] ScraperError search(const ScraperQuery& /*query*/,
                                      std::vector<SearchResult>& out) override {
        out = results_;
        return ScraperError::Ok;
    }
    [[nodiscard]] ScraperError fetchMovie(const tfm::media::ExternalId& /*extId*/,
                                          const ScrapeOptions& /*opts*/,
                                          tfm::media::Movie& /*out*/) override {
        return ScraperError::NotFound;
    }
    [[nodiscard]] ScraperError fetchTvShow(const tfm::media::ExternalId& /*extId*/,
                                           const ScrapeOptions& /*opts*/,
                                           tfm::media::TvShow& /*out*/) override {
        return ScraperError::NotFound;
    }

private:
    ScraperId id_;
    std::vector<SearchResult> results_;
};

// --- SubtitleEncoding edge cases & zero-heap ---

TEST(SubtitleEncodingTest, RejectsEmptyOversizedAndEmbeddedNul) {
    EXPECT_FALSE(normalizeSubtitleUtf8("").ok);

    const std::string oversized(SubtitleDownloader::kMaxPayloadBytes + 1U, 'a');
    EXPECT_FALSE(normalizeSubtitleUtf8(oversized).ok);

    const std::string withNul{"1\n00:00:01,000 --> 00:00:02,000\nHi\0bye", 38U};
    EXPECT_FALSE(normalizeSubtitleUtf8(withNul).ok);
    EXPECT_FALSE(normalizeSubtitleUtf8(withNul, SubtitleEncoding::Windows1252).ok);
}

TEST(SubtitleEncodingTest, StripsUtf8BomAndNormalizesLineEndings) {
    const std::string bomCrlf{"\xEF\xBB\xBFLine1\r\nLine2\rLine3"};
    const EncodingConvertResult res{normalizeSubtitleUtf8(bomCrlf)};
    ASSERT_TRUE(res.ok);
    EXPECT_EQ(res.detected, SubtitleEncoding::Utf8);
    EXPECT_TRUE(res.converted);
    EXPECT_EQ(res.text, "Line1\nLine2\nLine3");

    // BOM-only payload becomes empty body and is rejected.
    EXPECT_FALSE(normalizeSubtitleUtf8("\xEF\xBB\xBF").ok);
}

TEST(SubtitleEncodingTest, ValidatesStrictRfc3629Utf8) {
    EXPECT_TRUE(isValidUtf8("Hello world"));
    EXPECT_TRUE(isValidUtf8("\xCE\x93\xCE\xB5\xCE\xB9\xCE\xB1")); // Greek "Γεια"
    EXPECT_TRUE(isValidUtf8("\xF0\x9F\x98\x80"));                 // U+1F600

    // Truncated multi-byte sequence.
    EXPECT_FALSE(isValidUtf8("\xC3"));
    EXPECT_FALSE(isValidUtf8("\xE0\xA0"));
    EXPECT_FALSE(isValidUtf8("\xF0\x90\x80"));
    // Overlong encodings.
    EXPECT_FALSE(isValidUtf8("\xC0\xAF"));
    EXPECT_FALSE(isValidUtf8("\xE0\x80\xAF"));
    EXPECT_FALSE(isValidUtf8("\xF0\x80\x80\xAF"));
    // UTF-16 surrogate U+D800 in UTF-8.
    EXPECT_FALSE(isValidUtf8("\xED\xA0\x80"));
    // Codepoint > U+10FFFF.
    EXPECT_FALSE(isValidUtf8("\xF4\x90\x80\x80"));
}

TEST(SubtitleEncodingTest, DecodesUtf16LeAndBeIncludingSurrogates) {
    // UTF-16 LE: BOM + "A" + U+1F600 (D83D DE00) + "\r\n" + "B"
    const char leRaw[] = {
        '\xFF', '\xFE', 'A', '\x00',
        '\x3D', '\xD8', '\x00', '\xDE',
        '\x0D', '\x00', '\x0A', '\x00',
        'B', '\x00'};
    const EncodingConvertResult leRes{
        normalizeSubtitleUtf8(std::string_view{leRaw, sizeof(leRaw)})};
    ASSERT_TRUE(leRes.ok);
    EXPECT_EQ(leRes.detected, SubtitleEncoding::Utf16Le);
    EXPECT_TRUE(leRes.converted);
    EXPECT_EQ(leRes.text, "A\xF0\x9F\x98\x80\nB");

    // UTF-16 BE: BOM + "Hi"
    const char beRaw[] = {'\xFE', '\xFF', '\x00', 'H', '\x00', 'i'};
    const EncodingConvertResult beRes{
        normalizeSubtitleUtf8(std::string_view{beRaw, sizeof(beRaw)})};
    ASSERT_TRUE(beRes.ok);
    EXPECT_EQ(beRes.detected, SubtitleEncoding::Utf16Be);
    EXPECT_EQ(beRes.text, "Hi");

    // Odd trailing byte and unpaired surrogates rejected.
    const char oddLe[] = {'\xFF', '\xFE', 'A'};
    EXPECT_FALSE(normalizeSubtitleUtf8(std::string_view{oddLe, sizeof(oddLe)}).ok);
    const char loneHigh[] = {'\xFF', '\xFE', '\x3D', '\xD8'};
    EXPECT_FALSE(normalizeSubtitleUtf8(std::string_view{loneHigh, sizeof(loneHigh)}).ok);
    const char loneLow[] = {'\xFF', '\xFE', '\x00', '\xDE'};
    EXPECT_FALSE(normalizeSubtitleUtf8(std::string_view{loneLow, sizeof(loneLow)}).ok);
}

TEST(SubtitleEncodingTest, TranscodesWindows1253AndWindows1252AndLatin1) {
    // Windows-1253: 0xC1 = 'Α' (U+0391), 0xE1 = 'α' (U+03B1), 0xF9 = 'ω' (U+03C9)
    const char greekRaw[] = {'\xC1', '\xE1', '\xF9'};
    const EncodingConvertResult greekRes{
        normalizeSubtitleUtf8(std::string_view{greekRaw, sizeof(greekRaw)},
                              SubtitleEncoding::Auto,
                              defaultFallbackForLang(*LanguageCode::create("el")))};
    ASSERT_TRUE(greekRes.ok);
    EXPECT_EQ(greekRes.detected, SubtitleEncoding::Windows1253);
    EXPECT_EQ(greekRes.text, "\xCE\x91\xCE\xB1\xCF\x89");

    // Windows-1252: 0x80 = '€' (U+20AC), 0x93 = '“' (U+201C), 0x94 = '”' (U+201D)
    const char win1252Raw[] = {'\x80', '\x93', 'x', '\x94'};
    const EncodingConvertResult wRes{
        normalizeSubtitleUtf8(std::string_view{win1252Raw, sizeof(win1252Raw)},
                              SubtitleEncoding::Auto,
                              SubtitleEncoding::Windows1252)};
    ASSERT_TRUE(wRes.ok);
    EXPECT_EQ(wRes.detected, SubtitleEncoding::Windows1252);
    EXPECT_EQ(wRes.text, "\xE2\x82\xAC\xE2\x80\x9Cx\xE2\x80\x9D");

    // ISO-8859-1: 0xE9 = 'é' (U+00E9)
    const char latin1Raw[] = {'c', 'a', 'f', '\xE9'};
    const EncodingConvertResult lRes{
        normalizeSubtitleUtf8(std::string_view{latin1Raw, sizeof(latin1Raw)},
                              SubtitleEncoding::Iso88591)};
    ASSERT_TRUE(lRes.ok);
    EXPECT_EQ(lRes.text, "caf\xC3\xA9");
}

TEST(SubtitleEncodingTest, ZeroHeapOnFastDetectionAndValidation) {
    const std::string_view sample{"1\n00:00:01,000 --> 00:00:02,000\nHello\n"};
    const LanguageCode el{*LanguageCode::create("el")};
    tfm::test::ZeroHeapGuard guard{};
    const bool valid{isValidUtf8(sample)};
    const SubtitleEncoding enc{detectSubtitleEncoding(sample)};
    const SubtitleEncoding fb{defaultFallbackForLang(el)};
    EXPECT_TRUE(valid);
    EXPECT_EQ(enc, SubtitleEncoding::Utf8);
    EXPECT_EQ(fb, SubtitleEncoding::Windows1253);
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(SubtitleEncodingTest, SaveSidecarNormalizesGreekPayloadWhenRequested) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies"), tfm::file::FileError::Ok);

    SubtitleResult sub{};
    sub.language = *LanguageCode::create("el");
    sub.format = "srt";

    const char greekPayload[] = {'\xC3', '\xE5', '\xE9', '\xE1', '\r', '\n'};
    std::string saved{};
    const tfm::file::FileError err{SubtitleDownloader::saveSidecar(
        fs, "/movies/Dune.mkv", sub,
        std::string_view{greekPayload, sizeof(greekPayload)},
        SubtitleCollisionPolicy::Overwrite,
        HiSuffixPolicy::OmitHi,
        EncodingPolicy::NormalizeToUtf8,
        SubtitleEncoding::Auto,
        saved)};
    ASSERT_EQ(err, tfm::file::FileError::Ok);
    EXPECT_EQ(saved, "/movies/Dune.el.srt");

    std::vector<std::uint8_t> bytes{};
    ASSERT_EQ(fs.readBytes(saved, bytes), tfm::file::FileError::Ok);
    std::string content{};
    content.reserve(bytes.size());
    for (const std::uint8_t b : bytes) {
        content.push_back(static_cast<char>(b));
    }
    EXPECT_EQ(content, "\xCE\x93\xCE\xB5\xCE\xB9\xCE\xB1\n");
}

// --- Smart ranking: Subtitles ---

TEST(SmartRankingTest, SubtitleScoreMatchesGroupSourceCodecAndFps) {
    SubtitleMatchContext ctx{};
    ctx.videoFileName = "Inception.2010.1080p.BluRay.x265-SPARKS.mkv";
    ctx.videoFps = 23.976F;

    SubtitleResult exact{};
    exact.releaseName = "Inception.2010.1080p.BluRay.x265-SPARKS";
    exact.fps = 23.98F;
    const SubtitleMatchScore sExact{SubtitleDownloader::scoreCandidate(exact, ctx)};
    EXPECT_TRUE(sExact.releaseGroupMatch);
    EXPECT_TRUE(sExact.sourceMatch);
    EXPECT_TRUE(sExact.codecMatch);
    EXPECT_TRUE(sExact.fpsAligned);
    EXPECT_FALSE(sExact.fpsMismatch);
    EXPECT_EQ(sExact.total, 100);

    SubtitleResult badFps{};
    badFps.releaseName = "Inception.2010.1080p.WEB-DL.x264-OTHER";
    badFps.fps = 25.0F;
    const SubtitleMatchScore sBad{SubtitleDownloader::scoreCandidate(badFps, ctx)};
    EXPECT_FALSE(sBad.releaseGroupMatch);
    EXPECT_FALSE(sBad.sourceMatch);
    EXPECT_FALSE(sBad.codecMatch);
    EXPECT_FALSE(sBad.fpsAligned);
    EXPECT_TRUE(sBad.fpsMismatch);
    EXPECT_EQ(sBad.total, -30);

    SubtitleResult noFps{};
    noFps.releaseName = "Inception.2010.1080p";
    noFps.fps = 0.0F;
    const SubtitleMatchScore sNoFps{SubtitleDownloader::scoreCandidate(noFps, ctx)};
    EXPECT_FALSE(sNoFps.fpsAligned);
    EXPECT_FALSE(sNoFps.fpsMismatch);
    EXPECT_EQ(sNoFps.total, 0);
}

TEST(SmartRankingTest, SubtitleRankPreservesHashPrecedenceAndUsesSmartTieBreak) {
    SubtitleMatchContext ctx{};
    ctx.videoFileName = "Blade.Runner.1982.1080p.BluRay.x265-GRP.mkv";
    ctx.videoFps = 23.976F;

    SubtitleResult hashWinner{};
    hashWinner.releaseName = "unrelated";
    hashWinner.hashMatched = true;
    hashWinner.downloadCount = 1U;

    SubtitleResult groupMatch{};
    groupMatch.releaseName = "Blade.Runner.1982.1080p.BluRay.x265-GRP";
    groupMatch.fps = 23.976F;
    groupMatch.downloadCount = 10U;

    SubtitleResult highDownloads{};
    highDownloads.releaseName = "Blade.Runner.1982.WEB-DL.x264-OTHER";
    highDownloads.fps = 25.0F;
    highDownloads.downloadCount = 9999U;

    std::vector<SubtitleResult> subs{highDownloads, groupMatch, hashWinner};
    SubtitleDownloader::rankCandidates(subs, ctx);
    ASSERT_EQ(subs.size(), 3U);
    EXPECT_TRUE(subs[0].hashMatched);
    EXPECT_EQ(subs[1].releaseName, groupMatch.releaseName);
    EXPECT_EQ(subs[2].releaseName, highDownloads.releaseName);
}

// --- Smart ranking: Artwork ---

TEST(SmartRankingTest, ArtworkFilterAppliesResolutionAndAspectBounds) {
    ArtworkCandidate goodPoster{};
    goodPoster.url = "https://img/good.jpg";
    goodPoster.width = 1000U;
    goodPoster.height = 1500U;

    ArtworkCandidate tinyPoster{};
    tinyPoster.url = "https://img/tiny.jpg";
    tinyPoster.width = 200U;
    tinyPoster.height = 300U;

    ArtworkCandidate wrongAspect{};
    wrongAspect.url = "https://img/wide.jpg";
    wrongAspect.width = 1920U;
    wrongAspect.height = 1080U;

    ArtworkCandidate unknownDim{};
    unknownDim.url = "https://img/unknown.jpg";
    unknownDim.width = 0U;
    unknownDim.height = 0U;

    ArtworkQualityPolicy policy{};
    policy.minWidth = 500U;
    policy.minHeight = 750U;
    policy.minAspectRatio = 0.5F;
    policy.maxAspectRatio = 0.85F;
    policy.rejectUnknownDimensions = false;

    std::vector<ArtworkCandidate> list{tinyPoster, wrongAspect, goodPoster, unknownDim};
    ArtworkDownloader::filterArtwork(list, policy);
    ASSERT_EQ(list.size(), 2U);
    EXPECT_EQ(list[0].url, goodPoster.url);
    EXPECT_EQ(list[1].url, unknownDim.url);

    policy.rejectUnknownDimensions = true;
    ArtworkDownloader::filterArtwork(list, policy);
    ASSERT_EQ(list.size(), 1U);
    EXPECT_EQ(list[0].url, goodPoster.url);
}

TEST(SmartRankingTest, ArtworkRankPrefersMatchingAspectRatioAndTextlessFanart) {
    ArtworkCandidate mismatchedPoster{};
    mismatchedPoster.url = "https://img/wide.jpg";
    mismatchedPoster.kind = tfm::media::ArtworkKind::Poster;
    mismatchedPoster.language = "en";
    mismatchedPoster.width = 1200U;
    mismatchedPoster.height = 1000U; // 1.2 ratio (far from 2:3)

    ArtworkCandidate goodPoster{};
    goodPoster.url = "https://img/poster.jpg";
    goodPoster.kind = tfm::media::ArtworkKind::Poster;
    goodPoster.language = "en";
    goodPoster.width = 800U;
    goodPoster.height = 1200U; // 0.667 ratio (exact 2:3)

    ArtworkQualityPolicy policy{};
    std::vector<ArtworkCandidate> posters{mismatchedPoster, goodPoster};
    ArtworkDownloader::rankArtwork(posters, LanguageCode::english(), policy);
    ASSERT_EQ(posters.size(), 2U);
    EXPECT_EQ(posters[0].url, goodPoster.url);

    EXPECT_FLOAT_EQ(ArtworkDownloader::defaultAspectTarget(tfm::media::ArtworkKind::Poster), 0.667F);
    EXPECT_FLOAT_EQ(ArtworkDownloader::defaultAspectTarget(tfm::media::ArtworkKind::Fanart), 1.778F);
    EXPECT_FLOAT_EQ(ArtworkDownloader::defaultAspectTarget(tfm::media::ArtworkKind::ClearLogo), 0.0F);
}

// --- MatchPinStore & ScrapeMatchSession integration ---

TEST(MatchPinStoreTest, RoundTripPersistenceAndTraversalRejection) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);

    MatchPinStore store{};
    const MatchPinKey key{ScraperMediaKind::Movie, "The.Matrix",
                          tfm::media::ReleaseYear::create(1999U)};
    const tfm::media::ExternalId pinned{"603", tfm::media::ExternalProvider::Tmdb, false};
    const tfm::media::ExternalId rejected{"9999", tfm::media::ExternalProvider::Tmdb, false};

    ASSERT_TRUE(store.pinMatch(key, "TMDB", pinned, 1700000000000LL));
    ASSERT_TRUE(store.rejectCandidate(key, "tmdb", rejected, 1700000000001LL));
    EXPECT_TRUE(store.isRejected(key, "TMDB", rejected));

    EXPECT_FALSE(store.save(fs, "/data/../escape.json"));
    EXPECT_FALSE(store.load(fs, "/data/../escape.json"));
    ASSERT_TRUE(store.save(fs, "/data/match_pins.json"));

    MatchPinStore reloaded{};
    ASSERT_TRUE(reloaded.load(fs, "/data/match_pins.json"));
    EXPECT_EQ(reloaded.size(), 1U);

    std::string prov{};
    const auto got{reloaded.lookupPin(key, &prov)};
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(prov, "tmdb");
    EXPECT_EQ(got->id, "603");
    EXPECT_TRUE(reloaded.isRejected(key, "tmdb", rejected));

    EXPECT_TRUE(reloaded.unpinMatch(key));
    EXPECT_FALSE(reloaded.lookupPin(key).has_value());
    EXPECT_TRUE(reloaded.isRejected(key, "tmdb", rejected));
    reloaded.clearRejections(key);
    EXPECT_EQ(reloaded.size(), 0U);
}

TEST(MatchPinStoreTest, RejectsCorruptAndOversizedJsonWithoutClobbering) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/data"), tfm::file::FileError::Ok);

    MatchPinStore store{};
    const MatchPinKey key{ScraperMediaKind::Movie, "Alien", tfm::media::ReleaseYear::create(1979U)};
    ASSERT_TRUE(store.pinMatch(key, "tmdb", {"348", tfm::media::ExternalProvider::Tmdb, false}, 1LL));

    // Wrong schema version.
    const std::string badVer{R"({"version": 99, "entries": {}})"};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(badVer.size());
    for (const char ch : badVer) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    ASSERT_EQ(fs.writeAtomic("/data/bad.json", bytes), tfm::file::FileError::Ok);
    EXPECT_FALSE(store.load(fs, "/data/bad.json"));
    EXPECT_EQ(store.size(), 1U);

    // Oversized file.
    const std::vector<std::uint8_t> huge(MatchPinStore::kMaxFileBytes + 1U, static_cast<std::uint8_t>(' '));
    ASSERT_EQ(fs.writeAtomic("/data/huge.json", huge), tfm::file::FileError::Ok);
    EXPECT_FALSE(store.load(fs, "/data/huge.json"));
    EXPECT_EQ(store.size(), 1U);
}

TEST(MatchPinStoreTest, EnforcesRejectionCapPerKey) {
    MatchPinStore store{};
    const MatchPinKey key{ScraperMediaKind::Movie, "Heat", std::nullopt};
    for (std::size_t i{0U}; i < MatchPinStore::kMaxRejectionsPerKey; ++i) {
        ASSERT_TRUE(store.rejectCandidate(
            key, "tmdb", {std::to_string(i), tfm::media::ExternalProvider::Tmdb, false}, 1LL));
    }
    // Duplicate is idempotent (returns true).
    EXPECT_TRUE(store.rejectCandidate(
        key, "tmdb", {"0", tfm::media::ExternalProvider::Tmdb, false}, 1LL));
    // Beyond cap returns false.
    EXPECT_FALSE(store.rejectCandidate(
        key, "tmdb", {"overflow", tfm::media::ExternalProvider::Tmdb, false}, 1LL));
}

TEST(MatchPinStoreTest, ScrapeMatchSessionPromotesPinAndFiltersRejections) {
    SearchResult bad{};
    bad.title = "Dune Wrong";
    bad.externalId = {"100", tfm::media::ExternalProvider::Tmdb, false};
    bad.score = MatchScore::create(0.95F);

    SearchResult pinned{};
    pinned.title = "Dune Right";
    pinned.externalId = {"438631", tfm::media::ExternalProvider::Tmdb, false};
    pinned.score = MatchScore::create(0.40F);

    SearchResult other{};
    other.title = "Dune Other";
    other.externalId = {"200", tfm::media::ExternalProvider::Tmdb, false};
    other.score = MatchScore::create(0.60F);

    ScraperRegistry registry{};
    ASSERT_TRUE(registry.registerProvider(
        std::make_shared<StubMetaScraper>("tmdb", std::vector<SearchResult>{bad, pinned, other})));

    ScrapeMatchSession session{registry};
    ScraperQuery query{};
    query.title = "Dune";
    query.mediaKind = ScraperMediaKind::Movie;
    query.year = tfm::media::ReleaseYear::create(2021U);

    // Without pinStore: legacy score ordering preserved.
    std::vector<SearchResult> legacy{};
    ASSERT_EQ(session.search("tmdb", query, legacy), ScraperError::Ok);
    ASSERT_EQ(legacy.size(), 3U);
    EXPECT_EQ(legacy[0].externalId.id, "100");

    // With pinStore: rejected omitted and pinned promoted to index 0 with score 1.0.
    MatchPinStore store{};
    const MatchPinKey key{query.mediaKind, query.title, query.year};
    ASSERT_TRUE(store.rejectCandidate(key, "tmdb", bad.externalId, 10LL));
    ASSERT_TRUE(store.pinMatch(key, "tmdb", pinned.externalId, 10LL));

    std::vector<SearchResult> filtered{};
    ASSERT_EQ(session.search("tmdb", query, filtered, &store), ScraperError::Ok);
    ASSERT_EQ(filtered.size(), 2U);
    EXPECT_EQ(filtered[0].externalId.id, "438631");
    ASSERT_TRUE(filtered[0].score.has_value());
    EXPECT_FLOAT_EQ(filtered[0].score->value(), 1.0F);
    EXPECT_EQ(filtered[1].externalId.id, "200");
}

} // namespace
} // namespace tfm::scraper
