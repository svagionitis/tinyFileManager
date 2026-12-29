/// @file SubSourceScraper.h
/// @brief SubSource REST JSON API ISubtitleScraper provider (Subscene successor).
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "IScraper.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

class IHttpClient;
class RateLimiter;
class ResponseCache;

/// @class SubSourceScraper
/// @brief Pure C++17 ISubtitleScraper backed by the SubSource REST JSON API.
class SubSourceScraper final : public ISubtitleScraper {
public:
    /// @brief Construct a SubSourceScraper bound to an IHttpClient seam.
    explicit SubSourceScraper(IHttpClient& http,
                              RateLimiter* limiter = nullptr,
                              ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "SubSource"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://api.subsource.net/api"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configure
    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }

    void configure(const ScraperConfig& config) override;

    /// @copydoc ISubtitleScraper::searchSubtitles
    [[nodiscard]] ScraperError searchSubtitles(const ScraperQuery& query,
                                               std::vector<SubtitleResult>& outSubs) override;

    /// @copydoc ISubtitleScraper::searchByQuery
    [[nodiscard]] ScraperError searchByQuery(const SubtitleQuery& query,
                                             std::vector<SubtitleResult>& outSubs) override;

    /// @copydoc ISubtitleScraper::downloadSubtitle
    [[nodiscard]] ScraperError downloadSubtitle(const SubtitleResult& candidate,
                                                std::string& outPayload,
                                                SubtitleQuotaInfo* outQuota = nullptr) override;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
