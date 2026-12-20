/// @file TestTraktSync.cpp
/// @brief Unit, edge-case, zero-heap, and MC/DC tests for TraktAuth and TraktSyncClient.

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "CancelToken.h"
#include "FileTypes.h"
#include "IHttpClient.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "TraktAuth.h"
#include "TraktSyncClient.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::Episode;
using tfm::media::ExternalId;
using tfm::media::ExternalProvider;
using tfm::media::Movie;
using tfm::media::RatingEntry;
using tfm::media::RatingScore;
using tfm::media::Season;
using tfm::media::TvShow;
using tfm::scraper::HttpRequest;
using tfm::scraper::HttpResponse;
using tfm::scraper::IHttpClient;
using tfm::scraper::TraktAuthClient;
using tfm::scraper::TraktAuthStatus;
using tfm::scraper::TraktAuthStore;
using tfm::scraper::TraktConflictPolicy;
using tfm::scraper::TraktCredentials;
using tfm::scraper::TraktDeviceCode;
using tfm::scraper::TraktSyncClient;
using tfm::scraper::TraktSyncDirection;
using tfm::scraper::TraktSyncOptions;
using tfm::scraper::TraktSyncReport;
using tfm::scraper::TraktTokenSet;

class FakeTraktHttp final : public IHttpClient {
public:
    std::map<std::string, HttpResponse> getFixtures{};
    std::map<std::string, std::vector<HttpResponse>> postQueues{};
    std::vector<std::string> getUrls{};
    std::vector<std::pair<std::string, std::string>> postLog{};

    void enqueuePost(const std::string& url, HttpResponse resp) {
        postQueues[url].push_back(std::move(resp));
    }

    bool get(const HttpRequest& req, HttpResponse& outResp) override {
        getUrls.push_back(req.url);
        const auto it{getFixtures.find(req.url)};
        if (it == getFixtures.end()) {
            outResp = HttpResponse{"[]", 0U, 200U};
            return true;
        }
        outResp = it->second;
        return outResp.statusCode != 0U;
    }

    bool post(const HttpRequest& req, std::string_view body, HttpResponse& outResp) override {
        postLog.emplace_back(req.url, std::string{body});
        const auto it{postQueues.find(req.url)};
        if (it == postQueues.end() || it->second.empty()) {
            outResp = HttpResponse{"{}", 0U, 201U};
            return true;
        }
        outResp = it->second.front();
        if (it->second.size() > 1U) {
            it->second.erase(it->second.begin());
        }
        return outResp.statusCode != 0U;
    }
};

[[nodiscard]] Movie makeMovie(std::string title, std::string imdb, bool watched, std::uint32_t plays) {
    Movie m{};
    m.title = std::move(title);
    if (!imdb.empty()) {
        m.externalIds.push_back(ExternalId{std::move(imdb), ExternalProvider::Imdb, true});
    }
    m.watched = watched;
    m.playCount = plays;
    return m;
}

TEST(TraktSyncTest, DeviceFlowStateMachineAndErrorCodes) {
    FakeTraktHttp http{};
    TraktAuthClient auth{http};
    TraktCredentials creds{"cid123", "csec456", "https://api.trakt.tv"};

    // Missing clientId rejected without network call.
    TraktDeviceCode code{};
    EXPECT_EQ(auth.requestDeviceCode(TraktCredentials{}, code), TraktAuthStatus::InvalidCredentials);
    EXPECT_TRUE(http.postLog.empty());

    // Valid device code response.
    http.enqueuePost("https://api.trakt.tv/oauth/device/code",
                     HttpResponse{R"({"device_code":"dev_abc","user_code":"ABCD-1234","verification_url":"https://trakt.tv/activate","expires_in":600,"interval":5})",
                                  0U, 200U});
    EXPECT_EQ(auth.requestDeviceCode(creds, code), TraktAuthStatus::Ok);
    EXPECT_EQ(code.deviceCode, "dev_abc");
    EXPECT_EQ(code.userCode, "ABCD-1234");
    EXPECT_EQ(code.verificationUrl, "https://trakt.tv/activate");

    // Poll transitions: 400 Pending -> 429 SlowDown -> 404 InvalidCode -> 409 AlreadyUsed -> 410 Expired -> 418 Denied -> 200 Ok.
    const std::string pollUrl{"https://api.trakt.tv/oauth/device/token"};
    http.enqueuePost(pollUrl, HttpResponse{"", 0U, 400U});
    http.enqueuePost(pollUrl, HttpResponse{"", 5U, 429U});
    http.enqueuePost(pollUrl, HttpResponse{"", 0U, 404U});
    http.enqueuePost(pollUrl, HttpResponse{"", 0U, 409U});
    http.enqueuePost(pollUrl, HttpResponse{"", 0U, 410U});
    http.enqueuePost(pollUrl, HttpResponse{"", 0U, 418U});
    http.enqueuePost(pollUrl, HttpResponse{R"({"access_token":"tok_secret_9876","refresh_token":"ref_4321","created_at":1700000000,"expires_in":7200})",
                                           0U, 200U});

    TraktTokenSet tokens{};
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::Pending);
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::SlowDown);
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::InvalidCode);
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::AlreadyUsed);
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::Expired);
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::Denied);
    EXPECT_EQ(auth.pollDeviceToken(creds, "dev_abc", tokens), TraktAuthStatus::Ok);
    EXPECT_EQ(tokens.accessToken, "tok_secret_9876");
    EXPECT_EQ(tokens.refreshToken, "ref_4321");

    // Revoke succeeds on HTTP 200.
    http.enqueuePost("https://api.trakt.tv/oauth/revoke", HttpResponse{"", 0U, 200U});
    EXPECT_EQ(auth.revokeToken(creds, tokens.accessToken), TraktAuthStatus::Ok);
}

TEST(TraktSyncTest, TokenExpiryZeroHeapNoexceptAndRedaction) {
    TraktTokenSet tok{};
    tok.accessToken = "abcdef1234";
    tok.refreshToken = "refresh9999";
    tok.createdAtSec = 1000;
    tok.expiresInSec = 600U;

    static_assert(noexcept(tok.isExpired(1500)), "isExpired must be noexcept");
    static_assert(noexcept(tok.needsRefresh(1500, 300U)), "needsRefresh must be noexcept");

    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_FALSE(tok.isExpired(1599));
        EXPECT_TRUE(tok.isExpired(1600));
        EXPECT_FALSE(tok.needsRefresh(1299, 300U));
        EXPECT_TRUE(tok.needsRefresh(1300, 300U));

        TraktSyncDirection dir{TraktSyncDirection::Both};
        EXPECT_TRUE(TraktSyncClient::parseDirection("pull", dir));
        EXPECT_EQ(dir, TraktSyncDirection::PullOnly);
        EXPECT_FALSE(TraktSyncClient::parseDirection("bogus", dir));

        TraktConflictPolicy cp{TraktConflictPolicy::MergePreferWatched};
        EXPECT_TRUE(TraktSyncClient::parseConflict("remote", cp));
        EXPECT_EQ(cp, TraktConflictPolicy::RemoteWins);
        EXPECT_FALSE(TraktSyncClient::parseConflict("bogus", cp));
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    EXPECT_EQ(TraktTokenSet::redactToken("abcdef1234"), "****1234");
    EXPECT_EQ(TraktTokenSet::redactToken("ab"), "****");
    EXPECT_EQ(TraktTokenSet::redactToken(""), "(empty)");
}

TEST(TraktSyncTest, AuthStoreJsonRoundTripAndCorruptRejection) {
    tfm::test::MockFileSystem fs{};
    const std::string path{"/cfg/trakt_auth.json"};

    TraktCredentials creds{};
    TraktTokenSet tokens{};
    EXPECT_EQ(TraktAuthStore::load(fs, path, creds, tokens), tfm::file::FileError::Ok);
    EXPECT_FALSE(tokens.isValid());

    creds.clientId = "cid";
    creds.clientSecret = "csec";
    tokens.accessToken = "acc_1234";
    tokens.refreshToken = "ref_5678";
    tokens.createdAtSec = 1700000000;
    tokens.expiresInSec = 7776000U;
    EXPECT_EQ(TraktAuthStore::save(fs, path, creds, tokens), tfm::file::FileError::Ok);

    TraktCredentials loadedC{};
    TraktTokenSet loadedT{};
    EXPECT_EQ(TraktAuthStore::load(fs, path, loadedC, loadedT), tfm::file::FileError::Ok);
    EXPECT_EQ(loadedC.clientId, "cid");
    EXPECT_EQ(loadedC.clientSecret, "csec");
    EXPECT_EQ(loadedT.accessToken, "acc_1234");
    EXPECT_EQ(loadedT.refreshToken, "ref_5678");
    EXPECT_EQ(loadedT.expiresInSec, 7776000U);

    EXPECT_EQ(TraktAuthStore::clear(fs, path), tfm::file::FileError::Ok);
    EXPECT_FALSE(fs.exists(path));

    // Corrupt and oversized payloads rejected.
    EXPECT_FALSE(TraktAuthStore::fromJson("{bad json", loadedC, loadedT));
    const std::string huge(TraktAuthStore::kMaxAuthBytes + 16U, ' ');
    EXPECT_FALSE(TraktAuthStore::fromJson(huge, loadedC, loadedT));
}

TEST(TraktSyncTest, BidirectionalSyncMoviesEpisodesAndAutoRefresh) {
    FakeTraktHttp http{};
    TraktCredentials creds{"cid", "csec", "https://api.trakt.tv"};
    TraktTokenSet tokens{"old_acc", "old_ref", 1000, 600U};  // Expires at 1600.

    // Auto-refresh response when nowEpochSec = 1500 (within 300s margin).
    http.enqueuePost("https://api.trakt.tv/oauth/token",
                     HttpResponse{R"({"access_token":"new_acc","refresh_token":"new_ref","created_at":1500,"expires_in":7200})",
                                  0U, 200U});

    // Remote state: tt1111111 is collected, watched (2 plays), rated 9; show tt9999999 S01E01 watched.
    http.getFixtures["https://api.trakt.tv/sync/collection/movies"] =
        HttpResponse{R"([{"movie":{"ids":{"imdb":"tt1111111"}}}])", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/collection/shows"] =
        HttpResponse{"[]", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/watched/movies"] =
        HttpResponse{R"([{"plays":2,"movie":{"ids":{"imdb":"tt1111111"}}}])", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/watched/shows"] =
        HttpResponse{R"([{"show":{"ids":{"imdb":"tt9999999"}},"seasons":[{"number":1,"episodes":[{"number":1,"plays":1}]}]}])",
                     0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/ratings/movies"] =
        HttpResponse{R"([{"rating":9,"movie":{"ids":{"imdb":"tt1111111"}}}])", 0U, 200U};

    // Local catalog:
    // - m1 (tt1111111): unwatched, unrated -> should pull watched=true, playCount=2, rating=9.
    // - m2 (tt2222222): watched=true, rating=8 -> should push collection, history, and rating=8.
    // - m3 (no IDs): should be counted as unmatchedLocal and skipped.
    std::vector<Movie> movies{
        makeMovie("Dune", "tt1111111", false, 0U),
        makeMovie("Heat", "tt2222222", true, 1U),
        makeMovie("Home Video", "", true, 1U)};
    RatingEntry localR{};
    localR.source = "trakt";
    localR.score = RatingScore::create(8.0F);
    localR.votes = 1U;
    movies[1U].ratings.push_back(localR);

    TvShow show{};
    show.title = "Andor";
    show.externalIds.push_back(ExternalId{"tt9999999", ExternalProvider::Imdb, true});
    Season s1{};
    s1.seasonNumber = 1U;
    Episode ep1{};
    ep1.seasonNumber = 1U;
    ep1.episodeNumber = 1U;
    ep1.watched = false;
    s1.episodes.push_back(ep1);
    show.seasons.push_back(s1);
    std::vector<TvShow> shows{show};

    TraktSyncOptions opts{};
    opts.nowEpochSec = 1500;
    tfm::file::CancelToken cancel{};
    TraktSyncClient client{http};
    TraktSyncReport rep{};

    ASSERT_TRUE(client.syncLibrary(creds, tokens, movies, shows, opts, cancel, rep));
    EXPECT_TRUE(rep.tokenRefreshed);
    EXPECT_EQ(tokens.accessToken, "new_acc");
    EXPECT_EQ(rep.moviesMatched, 1U);
    EXPECT_EQ(rep.episodesMatched, 1U);
    EXPECT_EQ(rep.unmatchedLocal, 1U);
    EXPECT_EQ(rep.pulledWatched, 2U);   // m1 + S01E01
    EXPECT_EQ(rep.pushedWatched, 1U);   // m2
    EXPECT_EQ(rep.pulledRatings, 1U);   // m1 -> 9
    EXPECT_EQ(rep.pushedRatings, 1U);   // m2 -> 8
    EXPECT_EQ(rep.pushedCollection, 2U); // m2 + S01E01

    // Verify local mutations persisted into entities.
    EXPECT_TRUE(movies[0U].watched);
    EXPECT_EQ(movies[0U].playCount, 2U);
    ASSERT_FALSE(movies[0U].ratings.empty());
    EXPECT_FLOAT_EQ(movies[0U].ratings[0U].score->value(), 9.0F);
    EXPECT_TRUE(shows[0U].seasons[0U].episodes[0U].watched);
}

TEST(TraktSyncTest, DryRunPullOnlyConflictPoliciesAndBatchChunking) {
    FakeTraktHttp http{};
    TraktCredentials creds{"cid", "csec", "https://api.trakt.tv"};
    TraktTokenSet tokens{"acc", "ref", 1000, 7200U};

    http.getFixtures["https://api.trakt.tv/sync/collection/movies"] = HttpResponse{"[]", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/collection/shows"] = HttpResponse{"[]", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/watched/movies"] = HttpResponse{"[]", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/watched/shows"] = HttpResponse{"[]", 0U, 200U};
    http.getFixtures["https://api.trakt.tv/sync/ratings/movies"] = HttpResponse{"[]", 0U, 200U};

    std::vector<Movie> movies{
        makeMovie("M1", "tt0000001", true, 1U),
        makeMovie("M2", "tt0000002", true, 1U)};
    std::vector<TvShow> shows{};

    // 1. Dry-run performs zero POST calls and zero local mutations.
    {
        TraktSyncOptions opts{};
        opts.dryRun = true;
        opts.nowEpochSec = 1100;
        tfm::file::CancelToken cancel{};
        TraktSyncClient client{http};
        TraktSyncReport rep{};
        ASSERT_TRUE(client.syncLibrary(creds, tokens, movies, shows, opts, cancel, rep));
        EXPECT_TRUE(rep.dryRun);
        EXPECT_EQ(rep.pushedCollection, 2U);
        EXPECT_TRUE(http.postLog.empty());
    }

    // 2. maxBatchItems = 1 chunks 2 movies into 2 collection POSTs + 2 history POSTs = 4 POSTs.
    {
        TraktSyncOptions opts{};
        opts.maxBatchItems = 1U;
        opts.syncRatings = false;
        opts.nowEpochSec = 1100;
        tfm::file::CancelToken cancel{};
        TraktSyncClient client{http};
        TraktSyncReport rep{};
        ASSERT_TRUE(client.syncLibrary(creds, tokens, movies, shows, opts, cancel, rep));
        EXPECT_EQ(http.postLog.size(), 4U);
    }

    // 3. RemoteWins overwrites local watched=true with remote watched=false.
    {
        http.postLog.clear();
        TraktSyncOptions opts{};
        opts.direction = TraktSyncDirection::PullOnly;
        opts.conflictPolicy = TraktConflictPolicy::RemoteWins;
        opts.nowEpochSec = 1100;
        tfm::file::CancelToken cancel{};
        TraktSyncClient client{http};
        TraktSyncReport rep{};
        ASSERT_TRUE(client.syncLibrary(creds, tokens, movies, shows, opts, cancel, rep));
        EXPECT_FALSE(movies[0U].watched);
        EXPECT_FALSE(movies[1U].watched);
        EXPECT_TRUE(http.postLog.empty());
    }

    // 4. Pre-canceled token aborts cleanly.
    {
        TraktSyncOptions opts{};
        opts.nowEpochSec = 1100;
        tfm::file::CancelSource cancelSrc{};
        cancelSrc.cancel();
        TraktSyncClient client{http};
        TraktSyncReport rep{};
        EXPECT_FALSE(client.syncLibrary(creds, tokens, movies, shows, opts, cancelSrc.token(), rep));
        EXPECT_TRUE(rep.canceled);
    }
}

} // namespace
