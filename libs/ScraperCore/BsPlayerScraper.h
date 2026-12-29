/// @file BsPlayerScraper.h
/// @brief BSPlayer keyless XML/SOAP 64-bit moviehash ISubtitleScraper provider.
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

/// @class BsPlayerScraper
/// @brief Keyless ISubtitleScraper using BSPlayer's SOAP/XML 64-bit hash lookup API.
class BsPlayerScraper final : public ISubtitleScraper {
public:
    /// @brief Construct a BsPlayerScraper bound to an IHttpClient seam.
    explicit BsPlayerScraper(IHttpClient& http,
                             RateLimiter* limiter = nullptr,
                             ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "BSPlayer"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "http://api.bsplayer-subtitles.com/v1.php"; }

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
