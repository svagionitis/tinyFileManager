/// @file TestKodiRpcClient.cpp
/// @brief Unit, security, and fault-injection tests for KodiRpcClient.
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "IHttpClient.h"
#include "KodiRpcClient.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace {

class StubPostHttp final : public tfm::scraper::IHttpClient {
public:
    bool okToReturn{true};
    std::uint16_t statusCode{200U};
    std::string responseBody{R"({"jsonrpc":"2.0","id":1,"result":"OK"})"};
    std::vector<std::string> urls{};
    std::vector<std::string> bodies{};
    std::vector<std::string> authHeaders{};
    std::vector<std::string> queuedBodies{};

    [[nodiscard]] bool get(const tfm::scraper::HttpRequest&,
                           tfm::scraper::HttpResponse&) override {
        return false;
    }

    [[nodiscard]] bool post(const tfm::scraper::HttpRequest& req,
                            std::string_view body,
                            tfm::scraper::HttpResponse& outResp) override {
        urls.push_back(req.url);
        bodies.emplace_back(body);
        std::string auth{};
        for (const auto& h : req.headers) {
            if (h.first == "Authorization") {
                auth = h.second;
            }
        }
        authHeaders.push_back(auth);
        if (!okToReturn) {
            return false;
        }
        outResp.statusCode = statusCode;
        if (!queuedBodies.empty()) {
            outResp.body = queuedBodies.front();
            queuedBodies.erase(queuedBodies.begin());
        } else {
            outResp.body = responseBody;
        }
        return true;
    }
};

TEST(KodiRpcClientTests, PingScanCleanAndBasicAuthRedaction) {
    StubPostHttp http{};
    http.responseBody = R"({"jsonrpc":"2.0","id":1,"result":"pong"})";
    tfm::scraper::KodiRpcConfig cfg{"http://127.0.0.1:8080/", "kodi", "s3cr3t", 5000U};
    tfm::scraper::KodiRpcClient client{http, cfg};

    EXPECT_EQ(client.ping().error, tfm::scraper::KodiRpcError::Ok);
    ASSERT_EQ(http.urls.size(), 1U);
    EXPECT_EQ(http.urls[0U], "http://127.0.0.1:8080/jsonrpc");
    EXPECT_EQ(http.authHeaders[0U].rfind("Basic ", 0U), 0U);

    http.responseBody = R"({"jsonrpc":"2.0","id":1,"result":"OK"})";
    EXPECT_EQ(client.scanVideo("/movies/\"Sci-Fi\"").error, tfm::scraper::KodiRpcError::Ok);
    EXPECT_NE(http.bodies.back().find("VideoLibrary.Scan"), std::string::npos);
    EXPECT_NE(http.bodies.back().find("\\\"Sci-Fi\\\""), std::string::npos);

    EXPECT_EQ(client.scanAudio().error, tfm::scraper::KodiRpcError::Ok);
    EXPECT_NE(http.bodies.back().find("AudioLibrary.Scan"), std::string::npos);
    EXPECT_EQ(client.cleanVideo().error, tfm::scraper::KodiRpcError::Ok);
    EXPECT_NE(http.bodies.back().find("VideoLibrary.Clean"), std::string::npos);
    EXPECT_EQ(client.cleanAudio().error, tfm::scraper::KodiRpcError::Ok);
    EXPECT_NE(http.bodies.back().find("AudioLibrary.Clean"), std::string::npos);

    // HTTP 401 maps to AuthFailed and never leaks credentials.
    http.statusCode = 401U;
    const tfm::scraper::KodiRpcResult authRes{client.ping()};
    EXPECT_EQ(authRes.error, tfm::scraper::KodiRpcError::AuthFailed);
    EXPECT_EQ(authRes.detail.find("s3cr3t"), std::string::npos);
}

TEST(KodiRpcClientTests, RejectsInvalidConfigMapsErrorsAndParsesRpcError) {
    EXPECT_FALSE(tfm::scraper::KodiRpcClient::validateConfig({"file:///etc/passwd", "", "", 1000U}));
    EXPECT_FALSE(tfm::scraper::KodiRpcClient::validateConfig({"ftp://host", "", "", 1000U}));
    EXPECT_FALSE(tfm::scraper::KodiRpcClient::validateConfig({"http://", "", "", 1000U}));
    EXPECT_FALSE(tfm::scraper::KodiRpcClient::validateConfig({"http://h\r\nX:1", "", "", 1000U}));
    EXPECT_TRUE(tfm::scraper::KodiRpcClient::validateConfig({"https://kodi.local:8443", "", "", 1000U}));

    StubPostHttp http{};
    tfm::scraper::KodiRpcClient client{http, {"http://127.0.0.1:8080", "", "", 1000U}};

    http.okToReturn = false;
    EXPECT_EQ(client.ping().error, tfm::scraper::KodiRpcError::TransportError);

    http.okToReturn = true;
    http.statusCode = 500U;
    EXPECT_EQ(client.ping().error, tfm::scraper::KodiRpcError::HttpError);

    http.statusCode = 200U;
    http.responseBody = R"({"jsonrpc":"2.0","id":1,"error":{"code":-32601,"message":"Method not found"}})";
    const tfm::scraper::KodiRpcResult rpcRes{client.cleanVideo()};
    EXPECT_EQ(rpcRes.error, tfm::scraper::KodiRpcError::RpcError);
    EXPECT_EQ(rpcRes.rpcErrorCode, -32601);

    http.responseBody = R"({bad json)";
    EXPECT_EQ(client.ping().error, tfm::scraper::KodiRpcError::ParseError);
}

TEST(KodiRpcClientTests, SyncsMovieWatchedStateTwoWayAndSupportsDryRun) {
    StubPostHttp http{};
    const std::string moviesJson{
        R"({"jsonrpc":"2.0","id":1,"result":{"movies":[)"
        R"({"movieid":10,"title":"Dune","year":2021,"playcount":0,"uniqueid":{"imdb":"tt1160419"}},)"
        R"({"movieid":20,"title":"Alien","year":1979,"playcount":3,"uniqueid":{"tmdb":"348"}})"
        R"(]}})"};

    tfm::media::Movie dune{};
    dune.title = "Dune";
    dune.watched = true;
    dune.playCount = 2U;
    dune.externalIds.push_back({"tt1160419", tfm::media::ExternalProvider::Imdb, true});

    tfm::media::Movie alien{};
    alien.title = "Alien";
    alien.watched = false;
    alien.playCount = 0U;
    alien.externalIds.push_back({"348", tfm::media::ExternalProvider::Tmdb, true});

    tfm::scraper::KodiRpcClient client{http, {"http://127.0.0.1:8080", "", "", 5000U}};
    std::vector<tfm::media::Movie> list{dune, alien};

    // Dry-run does not mutate local movie or POST SetMovieDetails.
    http.queuedBodies = {moviesJson};
    const tfm::scraper::KodiSyncReport dry{
        client.syncMovieWatched(list, tfm::scraper::KodiSyncPolicy::TwoWayMax, true)};
    EXPECT_EQ(dry.error, tfm::scraper::KodiRpcError::Ok);
    EXPECT_EQ(dry.matched, 2U);
    EXPECT_EQ(dry.pushed, 1U);
    EXPECT_EQ(dry.pulled, 1U);
    EXPECT_FALSE(list[1U].watched);
    EXPECT_EQ(http.bodies.size(), 1U);

    // Live TwoWayMax pushes Dune (playcount=2) and pulls Alien (playcount=3).
    http.queuedBodies = {moviesJson, R"({"jsonrpc":"2.0","id":1,"result":"OK"})"};
    const tfm::scraper::KodiSyncReport live{
        client.syncMovieWatched(list, tfm::scraper::KodiSyncPolicy::TwoWayMax, false)};
    EXPECT_EQ(live.error, tfm::scraper::KodiRpcError::Ok);
    EXPECT_EQ(live.pushed, 1U);
    EXPECT_EQ(live.pulled, 1U);
    EXPECT_EQ(live.failed, 0U);
    EXPECT_TRUE(list[1U].watched);
    EXPECT_EQ(list[1U].playCount, 3U);
}

} // namespace
