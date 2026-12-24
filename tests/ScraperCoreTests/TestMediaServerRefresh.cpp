/// @file TestMediaServerRefresh.cpp
/// @brief Unit, security, and fault-injection tests for Jellyfin/Emby/Plex MediaServerRefresh.
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "IHttpClient.h"
#include "MediaServerRefresh.h"

namespace {

class StubServerHttp final : public tfm::scraper::IHttpClient {
public:
    bool okToReturn{true};
    std::uint16_t statusCode{204U};
    std::string lastMethod{};
    std::string lastUrl{};
    std::vector<std::pair<std::string, std::string>> lastHeaders{};

    [[nodiscard]] bool get(const tfm::scraper::HttpRequest& req,
                           tfm::scraper::HttpResponse& outResp) override {
        lastMethod = "GET";
        lastUrl = req.url;
        lastHeaders = req.headers;
        if (!okToReturn) {
            return false;
        }
        outResp.statusCode = statusCode;
        return true;
    }

    [[nodiscard]] bool post(const tfm::scraper::HttpRequest& req,
                            std::string_view,
                            tfm::scraper::HttpResponse& outResp) override {
        lastMethod = "POST";
        lastUrl = req.url;
        lastHeaders = req.headers;
        if (!okToReturn) {
            return false;
        }
        outResp.statusCode = statusCode;
        return true;
    }

    [[nodiscard]] std::string headerValue(std::string_view name) const {
        for (const auto& h : lastHeaders) {
            if (h.first == name) {
                return h.second;
            }
        }
        return {};
    }
};

TEST(MediaServerRefreshTests, DispatchesJellyfinEmbyAndPlexWithHeaderAuth) {
    StubServerHttp http{};

    // Jellyfin
    tfm::scraper::MediaServerConfig jf{
        tfm::scraper::MediaServerKind::Jellyfin, "http://127.0.0.1:8096/", "jf_secret", "", 5000U};
    const auto jfRes{tfm::scraper::MediaServerRefresh::refresh(http, jf)};
    EXPECT_EQ(jfRes.error, tfm::scraper::ServerRefreshError::Ok);
    EXPECT_EQ(http.lastMethod, "POST");
    EXPECT_EQ(http.lastUrl, "http://127.0.0.1:8096/Library/Refresh");
    EXPECT_EQ(http.headerValue("X-Emby-Token"), "jf_secret");

    // Emby
    tfm::scraper::MediaServerConfig em{
        tfm::scraper::MediaServerKind::Emby, "https://emby.local", "em_secret", "", 5000U};
    const auto emRes{tfm::scraper::MediaServerRefresh::refresh(http, em)};
    EXPECT_EQ(emRes.error, tfm::scraper::ServerRefreshError::Ok);
    EXPECT_EQ(http.lastMethod, "POST");
    EXPECT_EQ(http.lastUrl, "https://emby.local/emby/Library/Refresh");
    EXPECT_EQ(http.headerValue("X-Emby-Token"), "em_secret");

    // Plex all sections (token must be in header, never query string)
    http.statusCode = 200U;
    tfm::scraper::MediaServerConfig pxAll{
        tfm::scraper::MediaServerKind::Plex, "http://plex.local:32400", "px_secret", "", 5000U};
    const auto pxAllRes{tfm::scraper::MediaServerRefresh::refresh(http, pxAll)};
    EXPECT_EQ(pxAllRes.error, tfm::scraper::ServerRefreshError::Ok);
    EXPECT_EQ(http.lastMethod, "GET");
    EXPECT_EQ(http.lastUrl, "http://plex.local:32400/library/sections/all/refresh");
    EXPECT_EQ(http.lastUrl.find("px_secret"), std::string::npos);
    EXPECT_EQ(http.headerValue("X-Plex-Token"), "px_secret");

    // Plex specific numeric section
    pxAll.plexSectionId = "3";
    ASSERT_EQ(tfm::scraper::MediaServerRefresh::refresh(http, pxAll).error,
              tfm::scraper::ServerRefreshError::Ok);
    EXPECT_EQ(http.lastUrl, "http://plex.local:32400/library/sections/3/refresh");
}

TEST(MediaServerRefreshTests, RejectsUnsafeConfigAndMapsAuthHttpAndTransportErrors) {
    StubServerHttp http{};

    EXPECT_FALSE(tfm::scraper::MediaServerRefresh::validateConfig(
        {tfm::scraper::MediaServerKind::Jellyfin, "file:///etc/passwd", "k", "", 1000U}));
    EXPECT_FALSE(tfm::scraper::MediaServerRefresh::validateConfig(
        {tfm::scraper::MediaServerKind::Emby, "http://", "k", "", 1000U}));
    EXPECT_FALSE(tfm::scraper::MediaServerRefresh::validateConfig(
        {tfm::scraper::MediaServerKind::Jellyfin, "http://h\r\nX:1", "k", "", 1000U}));
    EXPECT_FALSE(tfm::scraper::MediaServerRefresh::validateConfig(
        {tfm::scraper::MediaServerKind::Plex, "http://p:32400", "k", "../admin", 1000U}));

    tfm::scraper::MediaServerConfig cfg{
        tfm::scraper::MediaServerKind::Jellyfin, "http://127.0.0.1:8096", "TOP_SECRET_KEY", "", 1000U};

    http.statusCode = 401U;
    const auto authRes{tfm::scraper::MediaServerRefresh::refresh(http, cfg)};
    EXPECT_EQ(authRes.error, tfm::scraper::ServerRefreshError::AuthFailed);
    EXPECT_EQ(authRes.detail.find("TOP_SECRET_KEY"), std::string::npos);

    http.statusCode = 503U;
    EXPECT_EQ(tfm::scraper::MediaServerRefresh::refresh(http, cfg).error,
              tfm::scraper::ServerRefreshError::HttpError);

    http.okToReturn = false;
    EXPECT_EQ(tfm::scraper::MediaServerRefresh::refresh(http, cfg).error,
              tfm::scraper::ServerRefreshError::TransportError);

    tfm::scraper::MediaServerKind parsed{};
    EXPECT_TRUE(tfm::scraper::MediaServerRefresh::parseKind("JELLYFIN", parsed));
    EXPECT_EQ(parsed, tfm::scraper::MediaServerKind::Jellyfin);
    EXPECT_TRUE(tfm::scraper::MediaServerRefresh::parseKind("emby", parsed));
    EXPECT_EQ(parsed, tfm::scraper::MediaServerKind::Emby);
    EXPECT_TRUE(tfm::scraper::MediaServerRefresh::parseKind("plex", parsed));
    EXPECT_EQ(parsed, tfm::scraper::MediaServerKind::Plex);
    EXPECT_FALSE(tfm::scraper::MediaServerRefresh::parseKind("unknown", parsed));
}

} // namespace
