/// @file OpenSubtitlesScraper.h
/// @brief OpenSubtitles REST API v1 ISubtitleScraper provider with VLsub hash-first fallback.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "IHttpClient.h"
#include "IScraper.h"
#include "RateLimiter.h"
#include "ResponseCache.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @class OpenSubtitlesScraper
/// @brief Zero-Qt OpenSubtitles REST API v1 provider implementing ISubtitleScraper.
class OpenSubtitlesScraper final : public ISubtitleScraper {
public:
    static constexpr std::size_t kMaxSubtitleBytes{4U * 1024U * 1024U};
    static constexpr const char* kDefaultBaseUrl{"https://api.opensubtitles.com/api/v1"};

    /// @brief Construct an OpenSubtitlesScraper bound to an injectable HTTP client seam.
    /// @param[in] http Non-owning reference to IHttpClient (mocked offline in tests).
    /// @param[in] limiter Optional per-provider RateLimiter (may be nullptr).
    /// @param[in] cache Optional ResponseCache for search results (may be nullptr).
    explicit OpenSubtitlesScraper(IHttpClient& http,
                                  RateLimiter* limiter = nullptr,
                                  ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override {
        return "OpenSubtitles";
    }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://api.opensubtitles.com/api/v1"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override;

    /// @copydoc IScraperProvider::configure
    void configure(const ScraperConfig& config) override;

    /// @copydoc ISubtitleScraper::searchSubtitles
    [[nodiscard]] ScraperError searchSubtitles(const ScraperQuery& query,
                                               std::vector<SubtitleResult>& outSubs) override;

    /// @copydoc ISubtitleScraper::searchByQuery
    [[nodiscard]] ScraperError searchByQuery(const SubtitleQuery& query,
                                             std::vector<SubtitleResult>& outSubs) override;

    /// @copydoc ISubtitleScraper::downloadSubtitle
    [[nodiscard]] ScraperError downloadSubtitle(
        const SubtitleResult& candidate,
        std::string& outPayload,
        SubtitleQuotaInfo* outQuota = nullptr) override;

private:
    [[nodiscard]] ScraperError executeSearch(std::string_view queryParams,
                                             std::string_view cacheKey,
                                             std::vector<SubtitleResult>& outSubs);

    [[nodiscard]] std::string activeBaseUrl() const;
    [[nodiscard]] HttpRequest makeRequest(std::string url, bool isJsonPost) const;

    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
