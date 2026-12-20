/// @file TestActorThumbCache.cpp
/// @brief Edge-case, zero-heap, and MC/DC tests for ActorThumbCache.

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "ActorThumbCache.h"
#include "CancelToken.h"
#include "FileTypes.h"
#include "IHttpClient.h"
#include "MediaEntities.h"
#include "MockFileSystem.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::MediaFile;
using tfm::media::Movie;
using tfm::media::Person;
using tfm::scraper::ActorCacheOptions;
using tfm::scraper::ActorCacheReport;
using tfm::scraper::ActorThumbCache;
using tfm::scraper::HttpRequest;
using tfm::scraper::HttpResponse;
using tfm::scraper::IHttpClient;

[[nodiscard]] std::string makeFakeJpeg() {
    return std::string{"\xFF\xD8\xFF\xE0\x00\x10JFIF", 10U};
}

[[nodiscard]] std::string makeFakePng() {
    return std::string{"\x89PNG\r\n\x1A\n\x00\x00\x00\x0DIHDR", 16U};
}

class FakeActorHttp final : public IHttpClient {
public:
    std::map<std::string, HttpResponse> fixtures{};
    std::vector<std::string> requestedUrls{};

    bool get(const HttpRequest& req, HttpResponse& outResp) override {
        requestedUrls.push_back(req.url);
        const auto it{fixtures.find(req.url)};
        if (it == fixtures.end()) {
            outResp = HttpResponse{"", 0U, 404U};
            return true;
        }
        outResp = it->second;
        return outResp.statusCode != 0U;
    }
};

TEST(ActorThumbCacheTest, IsSafeSubdirZeroHeapNoexceptAndSanitizeStemEdges) {
    static_assert(noexcept(ActorThumbCache::isSafeSubdir(".actors")),
                  "isSafeSubdir must be noexcept");
    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(ActorThumbCache::isSafeSubdir(".actors"));
        EXPECT_FALSE(ActorThumbCache::isSafeSubdir(""));
        EXPECT_FALSE(ActorThumbCache::isSafeSubdir("."));
        EXPECT_FALSE(ActorThumbCache::isSafeSubdir(".."));
        EXPECT_FALSE(ActorThumbCache::isSafeSubdir("../evil"));
        EXPECT_FALSE(ActorThumbCache::isSafeSubdir("a/b"));
        EXPECT_FALSE(ActorThumbCache::isSafeSubdir("a\\b"));
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("Denis Villeneuve"), "Denis_Villeneuve");
    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("  A   B  "), "A_B");
    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("../evil:name?*"), "evilname");
    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("CON"), "CON_actor");
    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("nul"), "nul_actor");
    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("COM1"), "COM1_actor");
    EXPECT_EQ(ActorThumbCache::sanitizeActorStem("...___..."), "");
    const std::string longName(200U, 'A');
    EXPECT_LE(ActorThumbCache::sanitizeActorStem(longName).size(), ActorThumbCache::kMaxStemLen);
}

TEST(ActorThumbCacheTest, MagicByteSniffingDeduplicationIdempotencyAndOverwriteMcdc) {
    FakeActorHttp http{};
    http.fixtures["https://img.example/a.bin"] = HttpResponse{makeFakeJpeg(), 0U, 200U};
    http.fixtures["https://img.example/b.bin"] = HttpResponse{makeFakePng(), 0U, 200U};
    http.fixtures["https://img.example/html.jpg"] = HttpResponse{"<html>not an image</html>", 0U, 200U};

    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/Dune (2021)"), tfm::file::FileError::Ok);

    std::vector<Person> cast{
        Person{"Denis Villeneuve", "Director", "https://img.example/a.bin"},
        Person{"denis villeneuve", "Duplicate", "https://img.example/a.bin"},
        Person{"Rebecca Ferguson", "Lady Jessica", "https://img.example/b.bin"},
        Person{"Bad Image", "Role", "https://img.example/html.jpg"},
        Person{"Bad Url", "Role", "file:///etc/passwd"}};

    ActorCacheOptions opts{};
    opts.overwriteExisting = false;
    opts.rewriteThumbPath = true;
    tfm::file::CancelToken cancel{};

    const ActorCacheReport rep1{
        ActorThumbCache::cacheCast(http, fs, "/lib/Dune (2021)", cast, opts, cancel)};
    EXPECT_EQ(rep1.evaluated, 5U);
    EXPECT_EQ(rep1.downloaded, 2U);
    EXPECT_EQ(rep1.skippedExisting, 1U);  // duplicate actor
    EXPECT_EQ(rep1.skippedInvalid, 1U);   // file:// URL
    EXPECT_EQ(rep1.failed, 1U);           // HTML payload failed magic-byte sniff
    EXPECT_TRUE(fs.exists("/lib/Dune (2021)/.actors/Denis_Villeneuve.jpg"));
    EXPECT_TRUE(fs.exists("/lib/Dune (2021)/.actors/Rebecca_Ferguson.png"));
    EXPECT_EQ(cast[0U].thumbUrl, ".actors/Denis_Villeneuve.jpg");
    EXPECT_EQ(cast[2U].thumbUrl, ".actors/Rebecca_Ferguson.png");

    // Second run with overwriteExisting=false performs 0 HTTP requests!
    cast[0U].thumbUrl = "https://img.example/a.bin";
    cast[2U].thumbUrl = "https://img.example/b.bin";
    http.requestedUrls.clear();
    const ActorCacheReport rep2{
        ActorThumbCache::cacheCast(http, fs, "/lib/Dune (2021)", cast, opts, cancel)};
    EXPECT_EQ(rep2.downloaded, 0U);
    EXPECT_EQ(rep2.skippedExisting, 3U);
    EXPECT_EQ(http.requestedUrls.size(), 1U);  // only Bad Image retried

    // Third run with overwriteExisting=true re-downloads existing headshots.
    cast[0U].thumbUrl = "https://img.example/a.bin";
    cast[2U].thumbUrl = "https://img.example/b.bin";
    opts.overwriteExisting = true;
    http.requestedUrls.clear();
    const ActorCacheReport rep3{
        ActorThumbCache::cacheCast(http, fs, "/lib/Dune (2021)", cast, opts, cancel)};
    EXPECT_EQ(rep3.downloaded, 2U);
}

TEST(ActorThumbCacheTest, DiscAwareMovieRootPlacementCapAndCancel) {
    FakeActorHttp http{};
    http.fixtures["https://img.example/sigourney.jpg"] = HttpResponse{makeFakeJpeg(), 0U, 200U};

    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies/Alien (1979)/VIDEO_TS"), tfm::file::FileError::Ok);

    Movie dvd{};
    dvd.title = "Alien";
    MediaFile mf{};
    mf.relativePath = "Alien (1979)/VIDEO_TS/VTS_01_1.VOB";
    mf.kind = tfm::file::MediaFileKind::Video;
    dvd.files.push_back(mf);
    dvd.cast.push_back(Person{"Sigourney Weaver", "Ripley", "https://img.example/sigourney.jpg"});

    ActorCacheOptions opts{};
    tfm::file::CancelToken cancel{};
    const ActorCacheReport rep{
        ActorThumbCache::cacheMovieActors(http, fs, "/movies", dvd, opts, cancel)};
    EXPECT_EQ(rep.downloaded, 1U);
    // Placed in movie root folder, NOT inside VIDEO_TS/!
    EXPECT_TRUE(fs.exists("/movies/Alien (1979)/.actors/Sigourney_Weaver.jpg"));
    EXPECT_FALSE(fs.exists("/movies/Alien (1979)/VIDEO_TS/.actors/Sigourney_Weaver.jpg"));

    // Pre-canceled token aborts cleanly.
    tfm::file::CancelSource cancelSrc{};
    cancelSrc.cancel();
    const ActorCacheReport cancRep{
        ActorThumbCache::cacheMovieActors(http, fs, "/movies", dvd, opts, cancelSrc.token())};
    EXPECT_TRUE(cancRep.canceled);
    EXPECT_EQ(cancRep.downloaded, 0U);
}

} // namespace
