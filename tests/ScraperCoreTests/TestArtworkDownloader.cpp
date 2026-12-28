/// @file TestArtworkDownloader.cpp
/// @brief Offline unit, zero-heap, security boundary, and fault-injection tests for Artwork & Trailer Chooser.
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "ArtworkDownloader.h"
#include "CancelToken.h"
#include "FanartScraper.h"
#include "HdTrailersScraper.h"
#include "IHttpClient.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "TheAudioDbScraper.h"
#include "TmdbScraper.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::scraper::ScrapeOptions;

class StubHttpClient final : public tfm::scraper::IHttpClient {
public:
    void stub(std::string urlSubstr, std::uint16_t status, std::string body, bool ok = true) {
        entries_.push_back({std::move(urlSubstr), status, std::move(body), ok});
    }

    bool get(const tfm::scraper::HttpRequest& req,
             tfm::scraper::HttpResponse& outResp) override {
        for (const Entry& e : entries_) {
            if (req.url.find(e.substr) != std::string::npos) {
                outResp.statusCode = e.status;
                outResp.body = e.body;
                return e.ok;
            }
        }
        outResp.statusCode = 404U;
        outResp.body.clear();
        return true;
    }

private:
    struct Entry final {
        std::string substr{};
        std::uint16_t status{200U};
        std::string body{};
        bool ok{true};
    };

    std::vector<Entry> entries_{};
};

using tfm::media::ArtworkKind;
using tfm::media::ExternalId;
using tfm::media::ExternalProvider;
using tfm::scraper::ApiKey;
using tfm::scraper::ArtworkCandidate;
using tfm::scraper::ArtworkCollisionPolicy;
using tfm::scraper::ArtworkDownloader;
using tfm::scraper::ArtworkError;
using tfm::scraper::ArtworkNamingConfig;
using tfm::scraper::FanartScraper;
using tfm::scraper::LanguageCode;
using tfm::scraper::ScraperConfig;
using tfm::scraper::ScraperError;
using tfm::scraper::ScraperId;
using tfm::scraper::ScraperMediaKind;
using tfm::scraper::TheAudioDbScraper;
using tfm::scraper::TmdbScraper;
using tfm::scraper::TrailerResult;
using tfm::test::MockFileSystem;

TEST(TestArtworkDownloader, UrlAndMagicSniffersAreZeroHeapAndSafe) {
    tfm::test::ZeroHeapGuard guard{};

    EXPECT_TRUE(ArtworkDownloader::isSafeHttpUrl("https://image.tmdb.org/t/p/original/a.jpg"));
    EXPECT_TRUE(ArtworkDownloader::isSafeHttpUrl("http://example.org/p.png"));
    EXPECT_FALSE(ArtworkDownloader::isSafeHttpUrl("file:///etc/passwd"));
    EXPECT_FALSE(ArtworkDownloader::isSafeHttpUrl("-o /tmp/evil"));
    EXPECT_FALSE(ArtworkDownloader::isSafeHttpUrl("https://example.org/has space.jpg"));
    EXPECT_FALSE(ArtworkDownloader::isSafeHttpUrl("https://example.org/crlf\r\n"));
    EXPECT_FALSE(ArtworkDownloader::isSafeHttpUrl("short"));

    const std::uint8_t jpgBytes[4]{0xFFU, 0xD8U, 0xFFU, 0xE0U};
    const std::uint8_t pngBytes[8]{0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU};
    const std::uint8_t webpBytes[12]{'R', 'I', 'F', 'F', 0U, 0U, 0U, 0U, 'W', 'E', 'B', 'P'};
    const std::uint8_t htmlBytes[12]{'<', 'h', 't', 'm', 'l', '>', '4', '0', '4', '<', '/', 'h'};

    EXPECT_EQ(ArtworkDownloader::sniffImageExt(jpgBytes, sizeof(jpgBytes)), "jpg");
    EXPECT_EQ(ArtworkDownloader::sniffImageExt(pngBytes, sizeof(pngBytes)), "png");
    EXPECT_EQ(ArtworkDownloader::sniffImageExt(webpBytes, sizeof(webpBytes)), "webp");
    EXPECT_EQ(ArtworkDownloader::sniffImageExt(htmlBytes, sizeof(htmlBytes)), "");
    EXPECT_EQ(ArtworkDownloader::sniffImageExt(nullptr, 8U), "");

    ArtworkKind parsed{};
    EXPECT_TRUE(ArtworkDownloader::parseArtworkKind("clearlogo", parsed));
    EXPECT_EQ(parsed, ArtworkKind::ClearLogo);
    EXPECT_TRUE(ArtworkDownloader::parseArtworkKind("cdart", parsed));
    EXPECT_EQ(parsed, ArtworkKind::DiscArt);
    EXPECT_FALSE(ArtworkDownloader::parseArtworkKind("bogus", parsed));

    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(TestArtworkDownloader, RendersTemplatesAndRejectsTraversalOrUnknownTokens) {
    std::string out{};
    EXPECT_EQ(ArtworkDownloader::renderName(
                  "${stem}-${kind}.${ext}", "Dune (2021)", ArtworkKind::Poster, "en", "jpg", 0U, out),
              ArtworkError::Ok);
    EXPECT_EQ(out, "Dune (2021)-poster.jpg");

    EXPECT_EQ(ArtworkDownloader::renderName(
                  "artwork/${kind}-${lang}.${ext}", "Movie", ArtworkKind::ClearLogo, "el", "png", 0U, out),
              ArtworkError::Ok);
    EXPECT_EQ(out, "artwork/clearlogo-el.png");

    // Reject traversal, backslash, unknown token, unclosed token, and empty extension.
    EXPECT_EQ(ArtworkDownloader::renderName("../evil.${ext}", "a", ArtworkKind::Poster, "", "jpg", 0U, out),
              ArtworkError::InvalidTemplate);
    EXPECT_EQ(ArtworkDownloader::renderName("a\\b.${ext}", "a", ArtworkKind::Poster, "", "jpg", 0U, out),
              ArtworkError::InvalidTemplate);
    EXPECT_EQ(ArtworkDownloader::renderName("${unknown}.${ext}", "a", ArtworkKind::Poster, "", "jpg", 0U, out),
              ArtworkError::InvalidTemplate);
    EXPECT_EQ(ArtworkDownloader::renderName("${stem.${ext}", "a", ArtworkKind::Poster, "", "jpg", 0U, out),
              ArtworkError::InvalidTemplate);
    EXPECT_EQ(ArtworkDownloader::renderName("poster.${ext}", "a", ArtworkKind::Poster, "", "", 0U, out),
              ArtworkError::InvalidTemplate);

    ArtworkNamingConfig cfg{};
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::Poster, ScraperMediaKind::Album),
              "folder.${ext}");
    cfg.useStemPrefix = true;
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::Fanart, ScraperMediaKind::Movie),
              "${stem}-${kind}.${ext}");
}

TEST(TestArtworkDownloader, FetchesTmdbFanartAudioDbCandidatesTrailersAndAggregates) {
    StubHttpClient http{};
    http.stub(
        "https://api.themoviedb.org/3/movie/603/images",
        200U,
        R"({"posters":[{"file_path":"/p1.jpg","width":2000,"height":3000,"iso_639_1":"en","vote_count":50,"vote_average":8.5},
                        {"file_path":"/p2.jpg","width":1000,"height":1500,"iso_639_1":"","vote_count":10,"vote_average":7.0}],
            "backdrops":[{"file_path":"/b1.jpg","width":3840,"height":2160,"iso_639_1":"","vote_count":40}],
            "logos":[{"file_path":"/l1.png","width":800,"height":300,"iso_639_1":"en","vote_count":5}]})");
    http.stub(
        "https://api.themoviedb.org/3/movie/603/videos",
        200U,
        R"({"results":[{"name":"Official Trailer","key":"vKQi3bBA1y8","site":"YouTube","size":1080,"type":"Trailer","official":true,"iso_639_1":"en"},
                        {"name":"Fan Teaser","key":"123456","site":"Vimeo","size":720,"type":"Teaser","official":false,"iso_639_1":"fr"},
                        {"name":"Behind Scenes","key":"ignored","site":"YouTube","size":1080,"type":"Featurette","official":true,"iso_639_1":"en"}]})");
    http.stub(
        "https://webservice.fanart.tv/v3/movies/603",
        200U,
        R"({"movieposter":[{"url":"https://assets.fanart.tv/fanart/movies/603/movieposter/a.jpg","lang":"en","likes":"25"}],
            "hdmovielogo":[{"url":"https://assets.fanart.tv/fanart/movies/603/hdmovielogo/logo.png","lang":"en","likes":"99"}]})");
    http.stub(
        "https://webservice.fanart.tv/v3/music/albums/alb-1",
        200U,
        R"({"albums":{"alb-1":{"albumcover":[{"url":"https://assets.fanart.tv/fanart/music/a/albumcover/c.jpg","likes":"12"}],
                               "cdart":[{"url":"https://assets.fanart.tv/fanart/music/a/cdart/d.png","likes":"8"}]}}})");
    http.stub(
        "https://www.theaudiodb.com/api/v1/json/2/album.php?m=alb-1",
        200U,
        R"({"album":[{"strAlbum":"Discovery","strArtist":"Daft Punk","strAlbumThumb":"https://r2.theaudiodb.com/images/cover.jpg","strAlbumCDart":"https://r2.theaudiodb.com/images/cd.png"}]})");

    TmdbScraper tmdb{http};
    ScraperConfig tmdbCfg{};
    tmdbCfg.apiKey = ApiKey{"tmdb-key"};
    tmdb.configure(tmdbCfg);
    EXPECT_TRUE(tmdb.capabilities().trailers);

    FanartScraper fanart{http};
    ScraperConfig fanartCfg{};
    fanartCfg.apiKey = ApiKey{"fanart-key"};
    fanart.configure(fanartCfg);

    TheAudioDbScraper tadb{http};

    // Aggregate Movie artwork across TMDb + Fanart.tv.
    std::vector<ArtworkCandidate> combined{};
    ASSERT_EQ(ArtworkDownloader::aggregateArtwork(
                  {&tmdb, &fanart}, ExternalId{"603", ExternalProvider::Tmdb, true},
                  ScraperMediaKind::Movie, LanguageCode::english(), combined),
              ScraperError::Ok);
    ASSERT_EQ(combined.size(), 6U);
    // Highest-ranked English 2000x3000 TMDb poster must be first.
    EXPECT_EQ(combined[0].url, "https://image.tmdb.org/t/p/original/p1.jpg");
    EXPECT_EQ(combined[0].previewUrl, "https://image.tmdb.org/t/p/w342/p1.jpg");
    EXPECT_EQ(combined[0].width, 2000U);

    // TMDb trailers: Featurette filtered out, official 1080p YouTube ranked first.
    std::vector<TrailerResult> trailers{};
    ASSERT_EQ(tmdb.fetchTrailers(ExternalId{"603", ExternalProvider::Tmdb, true},
                                 ScrapeOptions::withLanguage(LanguageCode::english()), trailers),
              ScraperError::Ok);
    ASSERT_EQ(trailers.size(), 2U);
    ArtworkDownloader::rankTrailers(trailers, LanguageCode::english());
    EXPECT_EQ(trailers[0].name, "Official Trailer");
    EXPECT_EQ(trailers[0].url, "https://www.youtube.com/watch?v=vKQi3bBA1y8");
    EXPECT_EQ(trailers[0].quality, "1080p");
    EXPECT_TRUE(trailers[0].official);

    // Fanart.tv Album + TheAudioDB Album cover candidates.
    std::vector<ArtworkCandidate> albumArt{};
    ASSERT_EQ(ArtworkDownloader::aggregateArtwork(
                  {&fanart, &tadb}, ExternalId{"alb-1", ExternalProvider::MusicBrainz, true},
                  ScraperMediaKind::Album, LanguageCode::english(), albumArt),
              ScraperError::Ok);
    EXPECT_GE(albumArt.size(), 3U);
}

TEST(TestArtworkDownloader, DownloadsAtomicallyHandlesCollisionsAndRejectsFaults) {
    StubHttpClient http{};
    const std::string pngData{"\x89PNG\r\n\x1A\nFAKEPNGDATA", 19U};
    const std::string jpgData{"\xFF\xD8\xFF\xE0" "FAKEJPGDATA", 15U};
    http.stub("https://img.example/logo.png", 200U, pngData);
    http.stub("https://img.example/poster.jpg", 200U, jpgData);
    http.stub("https://img.example/html.jpg", 200U, "<html>Not an image</html>");
    http.stub("https://img.example/404.jpg", 404U, "");
    http.stub("https://cdn.example/trailer.mp4", 200U, "MP4BYTES");

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies/Dune"), tfm::file::FileError::Ok);
    ArtworkNamingConfig cfg{};

    ArtworkCandidate logo{};
    logo.url = "https://img.example/logo.png";
    logo.kind = ArtworkKind::ClearLogo;
    std::string saved{};
    ASSERT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune (2021)", logo, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::SkipExisting, saved),
              ArtworkError::Ok);
    EXPECT_EQ(saved, "/movies/Dune/clearlogo.png");
    EXPECT_TRUE(fs.exists("/movies/Dune/clearlogo.png"));

    // SkipExisting rejects duplicate; AppendIndex writes clearlogo-1.png; Overwrite replaces.
    EXPECT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune (2021)", logo, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::SkipExisting, saved),
              ArtworkError::AlreadyExists);
    ASSERT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune (2021)", logo, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::AppendIndex, saved),
              ArtworkError::Ok);
    EXPECT_EQ(saved, "/movies/Dune/clearlogo-1.png");
    ASSERT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune (2021)", logo, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::Overwrite, saved),
              ArtworkError::Ok);

    // HTML error body -> InvalidImage; HTTP 404 -> NetworkError; file:// -> InvalidUrl.
    ArtworkCandidate badImg{logo};
    badImg.url = "https://img.example/html.jpg";
    EXPECT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune", badImg, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::Overwrite, saved),
              ArtworkError::InvalidImage);
    badImg.url = "https://img.example/404.jpg";
    EXPECT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune", badImg, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::Overwrite, saved),
              ArtworkError::NetworkError);
    badImg.url = "file:///etc/passwd";
    EXPECT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune", badImg, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::Overwrite, saved),
              ArtworkError::InvalidUrl);

    // Kodi .strm trailer save + direct MP4 trailer download + I/O fault injection.
    TrailerResult ytTrailer{};
    ytTrailer.name = "Official Trailer";
    ytTrailer.url = "https://www.youtube.com/watch?v=vKQi3bBA1y8";
    ASSERT_EQ(ArtworkDownloader::saveTrailerStrm(
                  fs, "/movies/Dune", "Dune (2021)", ytTrailer, cfg,
                  ArtworkCollisionPolicy::SkipExisting, saved),
              ArtworkError::Ok);
    EXPECT_EQ(saved, "/movies/Dune/Dune (2021)-trailer.strm");

    TrailerResult directTrailer{};
    directTrailer.url = "https://cdn.example/trailer.mp4";
    ASSERT_EQ(ArtworkDownloader::downloadTrailerDirect(
                  http, fs, "/movies/Dune", "Dune (2021)", directTrailer, cfg,
                  ArtworkCollisionPolicy::SkipExisting, saved),
              ArtworkError::Ok);
    EXPECT_EQ(saved, "/movies/Dune/Dune (2021)-trailer.mp4");

    // Fault-injected write failure returns IoError cleanly.
    fs.setNextError(tfm::file::FileError::IoError);
    ArtworkCandidate poster{};
    poster.url = "https://img.example/poster.jpg";
    poster.kind = ArtworkKind::Poster;
    EXPECT_EQ(ArtworkDownloader::downloadArtwork(
                  http, fs, "/movies/Dune", "Dune", poster, ScraperMediaKind::Movie,
                  cfg, ArtworkCollisionPolicy::Overwrite, saved),
              ArtworkError::IoError);
}

TEST(TestArtworkDownloader, HdTrailersAggregationAndYtDlpSafetyGuards) {
    EXPECT_EQ(tfm::scraper::HdTrailersScraper::toMovieSlug("The Matrix (1999)"),
              "the-matrix-1999");
    EXPECT_EQ(tfm::scraper::HdTrailersScraper::toMovieSlug("  Dune: Part Two!  "),
              "dune-part-two");

    StubHttpClient http{};
    http.stub("https://www.hd-trailers.net/movie/dune/", 200U,
              "<html><body><table>"
              "<tr><td><a href=\"https://movietrailers.apple.com/dune-tlr1_h1080p.mov\" "
              "title=\"Official Trailer 1\">1080p</a></td></tr>"
              "<tr><td><a href=\"https://movietrailers.apple.com/dune-tlr1_h720p.mov\" "
              "title=\"Official Trailer 1\">720p</a></td></tr>"
              "<tr><td><a href=\"javascript:alert(1)\">Bad</a></td></tr>"
              "</table></body></html>");
    http.stub("https://api.themoviedb.org/3/movie/438631/videos?api_key=k&language=en", 200U,
              "{\"results\":[{\"name\":\"Official Trailer\",\"site\":\"YouTube\","
              "\"key\":\"8g18jFHCLXk\",\"size\":1080,\"official\":true,\"iso_639_1\":\"en\"}]}");

    tfm::scraper::HdTrailersScraper hd{http};
    std::vector<TrailerResult> hdList{};
    ASSERT_EQ(hd.fetchTrailers(ExternalId{"Dune", ExternalProvider::Custom, true},
                               ScrapeOptions::withLanguage(LanguageCode::english()), hdList),
              ScraperError::Ok);
    ASSERT_EQ(hdList.size(), 2U);
    EXPECT_EQ(hdList[0].quality, "1080p");
    EXPECT_EQ(hdList[0].site, "HD-Trailers");
    EXPECT_TRUE(hdList[0].official);

    // Aggregate across multiple ITrailerScraper providers and deduplicate.
    std::vector<TrailerResult> merged{};
    ASSERT_EQ(ArtworkDownloader::aggregateTrailers(
                  {&hd, &hd}, ExternalId{"Dune", ExternalProvider::Custom, true},
                  ScraperMediaKind::Movie, LanguageCode::english(), merged),
              ScraperError::Ok);
    EXPECT_EQ(merged.size(), 2U);

    // Verify shell-free yt-dlp argv includes --no-playlist, --no-exec, height cap, and `--`.
    tfm::scraper::YtDlpOptions ytOpts{};
    ytOpts.binaryPath = "tfm_missing_ytdlp_bin";
    ytOpts.maxHeight = 720U;
    const std::vector<std::string> argv{ArtworkDownloader::buildYtDlpArgv(
        "/usr/bin/yt-dlp", "https://www.youtube.com/watch?v=8g18jFHCLXk",
        "/movies/Dune/Dune-trailer.mp4.tfm.part.mp4", ytOpts)};
    ASSERT_GE(argv.size(), 12U);
    EXPECT_EQ(argv[0], "/usr/bin/yt-dlp");
    EXPECT_EQ(argv[1], "--no-playlist");
    EXPECT_EQ(argv[2], "--no-exec");
    EXPECT_EQ(argv[argv.size() - 2U], "--");
    EXPECT_EQ(argv.back(), "https://www.youtube.com/watch?v=8g18jFHCLXk");

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies/Dune"), tfm::file::FileError::Ok);
    ArtworkNamingConfig cfg{};
    tfm::file::CancelToken cancel{};
    std::string saved{};

    // Unsafe URL -> InvalidUrl.
    TrailerResult badTr{};
    badTr.url = "-evil-flag";
    EXPECT_EQ(ArtworkDownloader::downloadTrailerYtDlp(
                  fs, "/movies/Dune", "Dune", badTr, cfg,
                  ArtworkCollisionPolicy::SkipExisting, ytOpts, cancel, saved),
              ArtworkError::InvalidUrl);

    // Pre-canceled token -> Canceled.
    tfm::file::CancelSource cSrc{};
    cSrc.cancel();
    TrailerResult okTr{};
    okTr.url = "https://www.youtube.com/watch?v=8g18jFHCLXk";
    EXPECT_EQ(ArtworkDownloader::downloadTrailerYtDlp(
                  fs, "/movies/Dune", "Dune", okTr, cfg,
                  ArtworkCollisionPolicy::SkipExisting, ytOpts, cSrc.token(), saved),
              ArtworkError::Canceled);

    // Missing explicit binary -> ToolUnavailable.
    EXPECT_EQ(ArtworkDownloader::downloadTrailerYtDlp(
                  fs, "/movies/Dune", "Dune", okTr, cfg,
                  ArtworkCollisionPolicy::SkipExisting, ytOpts, cancel, saved),
              ArtworkError::ToolUnavailable);

    // SkipExisting short-circuits with AlreadyExists before invoking yt-dlp.
    ASSERT_EQ(fs.writeAtomic("/movies/Dune/Dune-trailer.mp4", {0x00U, 0x00U}),
              tfm::file::FileError::Ok);
    EXPECT_EQ(ArtworkDownloader::downloadTrailerYtDlp(
                  fs, "/movies/Dune", "Dune", okTr, cfg,
                  ArtworkCollisionPolicy::SkipExisting, ytOpts, cancel, saved),
              ArtworkError::AlreadyExists);
}

TEST(TestArtworkDownloader, ExtendedArtworkCategoriesSlugsAliasesTemplatesAndFanartMapping) {
    // 1. Round-trip canonical slug <-> parseArtworkKind for all 15 ArtworkKind values.
    const ArtworkKind kAllKinds[]{
        ArtworkKind::Poster, ArtworkKind::Fanart, ArtworkKind::Banner,
        ArtworkKind::ClearLogo, ArtworkKind::Thumb, ArtworkKind::DiscArt,
        ArtworkKind::ClearArt, ArtworkKind::KeyArt, ArtworkKind::CharacterArt,
        ArtworkKind::ExtraFanart, ArtworkKind::ExtraThumbs,
        ArtworkKind::SeasonPoster, ArtworkKind::SeasonFanart,
        ArtworkKind::SeasonBanner, ArtworkKind::SeasonThumb};
    for (const ArtworkKind kind : kAllKinds) {
        const std::string_view slug{ArtworkDownloader::artworkKindSlug(kind)};
        ASSERT_FALSE(slug.empty());
        ArtworkKind parsed{};
        ASSERT_TRUE(ArtworkDownloader::parseArtworkKind(slug, parsed)) << slug;
        EXPECT_EQ(parsed, kind) << slug;
    }

    // 2. Aliases (case-insensitive) and unknown rejection.
    ArtworkKind outKind{};
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("LANDSCAPE", outKind));
    EXPECT_EQ(outKind, ArtworkKind::Thumb);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("hdclearart", outKind));
    EXPECT_EQ(outKind, ArtworkKind::ClearArt);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("art", outKind));
    EXPECT_EQ(outKind, ArtworkKind::ClearArt);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("Character", outKind));
    EXPECT_EQ(outKind, ArtworkKind::CharacterArt);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("season-poster", outKind));
    EXPECT_EQ(outKind, ArtworkKind::SeasonPoster);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("season-fanart", outKind));
    EXPECT_EQ(outKind, ArtworkKind::SeasonFanart);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("season-banner", outKind));
    EXPECT_EQ(outKind, ArtworkKind::SeasonBanner);
    ASSERT_TRUE(ArtworkDownloader::parseArtworkKind("season-thumb", outKind));
    EXPECT_EQ(outKind, ArtworkKind::SeasonThumb);
    EXPECT_FALSE(ArtworkDownloader::parseArtworkKind("unknown-art-kind", outKind));

    // 3. selectTemplate() preserves subfolder & season layouts even when useStemPrefix = true.
    ArtworkNamingConfig cfg{};
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::ClearArt, ScraperMediaKind::Movie),
              "clearart.${ext}");
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::KeyArt, ScraperMediaKind::Movie),
              "keyart.${ext}");
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::CharacterArt, ScraperMediaKind::TvShow),
              "characterart.${ext}");
    cfg.useStemPrefix = true;
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::ClearArt, ScraperMediaKind::Movie),
              "${stem}-${kind}.${ext}");
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::ExtraFanart, ScraperMediaKind::Movie),
              "extrafanart/fanart${index}.${ext}");
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::ExtraThumbs, ScraperMediaKind::Movie),
              "extrathumbs/thumb${index}.${ext}");
    EXPECT_EQ(ArtworkDownloader::selectTemplate(cfg, ArtworkKind::SeasonPoster, ScraperMediaKind::TvShow),
              "season${index}-poster.${ext}");

    std::string rendered{};
    ASSERT_EQ(ArtworkDownloader::renderName(
                  "extrafanart/fanart${index}.${ext}", "Dune", ArtworkKind::ExtraFanart,
                  "en", "jpg", 3U, rendered),
              ArtworkError::Ok);
    EXPECT_EQ(rendered, "extrafanart/fanart3.jpg");

    ASSERT_EQ(ArtworkDownloader::renderName(
                  "season${index}-poster.${ext}", "Andor", ArtworkKind::SeasonPoster,
                  "en", "jpg", 1U, rendered),
              ArtworkError::Ok);
    EXPECT_EQ(rendered, "season1-poster.jpg");

    // 4. FanartScraper parses extended Movie & TV categories.
    StubHttpClient http{};
    const std::string movieJson{
        "{\"hdmovieclearart\":[{\"url\":\"https://f.test/mclear.png\",\"lang\":\"en\",\"likes\":\"5\"}],"
        "\"moviethumb\":[{\"url\":\"https://f.test/mthumb.jpg\",\"lang\":\"en\",\"likes\":\"2\"}]}"};
    const std::string tvJson{
        "{\"hdclearart\":[{\"url\":\"https://f.test/tclear.png\",\"lang\":\"en\",\"likes\":\"4\"}],"
        "\"characterart\":[{\"url\":\"https://f.test/char.png\",\"lang\":\"en\",\"likes\":\"3\"}],"
        "\"tvthumb\":[{\"url\":\"https://f.test/tthumb.jpg\",\"lang\":\"en\",\"likes\":\"2\"}],"
        "\"seasonposter\":[{\"url\":\"https://f.test/sp.jpg\",\"lang\":\"en\",\"likes\":\"1\"}],"
        "\"seasonbanner\":[{\"url\":\"https://f.test/sb.jpg\",\"lang\":\"en\",\"likes\":\"1\"}],"
        "\"seasonthumb\":[{\"url\":\"https://f.test/st.jpg\",\"lang\":\"en\",\"likes\":\"1\"}]}"};
    http.stub("https://webservice.fanart.tv/v3/movies/438631", 200U, movieJson);
    http.stub("https://webservice.fanart.tv/v3/tv/83867", 200U, tvJson);

    FanartScraper fanart{http};
    ScraperConfig fCfg{};
    fCfg.apiKey = ApiKey{"k"};
    fanart.configure(fCfg);

    std::vector<ArtworkCandidate> mCands{};
    ASSERT_EQ(fanart.fetchArtworkCandidates(
                  ExternalId{"438631", ExternalProvider::Tmdb, true},
                  ScraperMediaKind::Movie, ScrapeOptions::withLanguage(LanguageCode::english()), mCands),
              ScraperError::Ok);
    ASSERT_EQ(mCands.size(), 2U);
    EXPECT_EQ(mCands[0U].kind, ArtworkKind::ClearArt);
    EXPECT_EQ(mCands[1U].kind, ArtworkKind::Thumb);

    std::vector<ArtworkCandidate> tvCands{};
    ASSERT_EQ(fanart.fetchArtworkCandidates(
                  ExternalId{"83867", ExternalProvider::Tvdb, true},
                  ScraperMediaKind::TvShow, ScrapeOptions::withLanguage(LanguageCode::english()), tvCands),
              ScraperError::Ok);
    ASSERT_EQ(tvCands.size(), 6U);
    EXPECT_EQ(tvCands[0U].kind, ArtworkKind::ClearArt);
    EXPECT_EQ(tvCands[1U].kind, ArtworkKind::CharacterArt);
    EXPECT_EQ(tvCands[2U].kind, ArtworkKind::Thumb);
    EXPECT_EQ(tvCands[3U].kind, ArtworkKind::SeasonPoster);
    EXPECT_EQ(tvCands[4U].kind, ArtworkKind::SeasonBanner);
    EXPECT_EQ(tvCands[5U].kind, ArtworkKind::SeasonThumb);
}

TEST(TestArtworkDownloader, DownloadSetArtworkSavesAtomicallyAndGuardsPaths) {
    const std::string kPng{
        "\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR", 16U};
    StubHttpClient http{};
    http.stub("https://img.test/set-poster.png", 200U, kPng);
    http.stub("https://img.test/bad.txt", 200U, "not-an-image");

    tfm::test::MockFileSystem fs{};
    tfm::media::MovieSet set{};
    set.name = "The Matrix Collection";
    set.externalIds.push_back({"2344", ExternalProvider::Tmdb, true});

    tfm::media::SetArtworkPolicy pol{};
    pol.idSuffix = tfm::media::SetIdSuffix::TmdbCurly;

    ArtworkCandidate cand{};
    cand.url = "https://img.test/set-poster.png";
    cand.kind = ArtworkKind::Poster;

    ASSERT_EQ(ArtworkDownloader::downloadSetArtwork(http, fs, "/lib", pol, set, cand),
              ArtworkError::Ok);
    EXPECT_TRUE(fs.exists("/lib/movieset-artwork/The Matrix Collection {tmdb-2344}/poster.png"));

    // SkipExisting blocks overwrite.
    EXPECT_EQ(ArtworkDownloader::downloadSetArtwork(
                  http, fs, "/lib", pol, set, cand, ArtworkCollisionPolicy::SkipExisting),
              ArtworkError::AlreadyExists);

    // Invalid URL, non-image payload, and traversal artworkFolder are rejected.
    ArtworkCandidate badUrl{cand};
    badUrl.url = "file:///etc/passwd";
    EXPECT_EQ(ArtworkDownloader::downloadSetArtwork(http, fs, "/lib", pol, set, badUrl),
              ArtworkError::InvalidUrl);

    ArtworkCandidate badImg{cand};
    badImg.url = "https://img.test/bad.txt";
    EXPECT_EQ(ArtworkDownloader::downloadSetArtwork(http, fs, "/lib", pol, set, badImg),
              ArtworkError::InvalidImage);

    tfm::media::SetArtworkPolicy badPol{pol};
    badPol.artworkFolder = "../escape";
    EXPECT_EQ(ArtworkDownloader::downloadSetArtwork(
                  http, fs, "/lib", badPol, set, cand, ArtworkCollisionPolicy::Overwrite),
              ArtworkError::InvalidTemplate);
}

} // namespace
