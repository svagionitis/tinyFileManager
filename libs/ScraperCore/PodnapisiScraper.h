/// @file PodnapisiScraper.h
/// @brief Podnapisi.net keyless XML API ISubtitleScraper for Movies and TV Shows.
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

/// @class PodnapisiScraper
/// @brief Keyless ISubtitleScraper backed by the Podnapisi.net XML search endpoint.
class PodnapisiScraper final : public ISubtitleScraper {
public:
    /// @brief Construct a PodnapisiScraper bound to an IHttpClient seam.
    explicit PodnapisiScraper(IHttpClient& http,
                              RateLimiter* limiter = nullptr,
                              ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "Podnapisi"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://www.podnapisi.net"; }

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
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
