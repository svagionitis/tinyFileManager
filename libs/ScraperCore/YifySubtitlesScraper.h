/// @file YifySubtitlesScraper.h
/// @brief YIFY Subtitles keyless movie ISubtitleScraper (zero std::regex).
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

/// @class YifySubtitlesScraper
/// @brief Keyless movie subtitle provider using bounded zero-regex HTML table scanning.
class YifySubtitlesScraper final : public ISubtitleScraper {
public:
    /// @brief Construct a YifySubtitlesScraper bound to an IHttpClient seam.
    explicit YifySubtitlesScraper(IHttpClient& http,
                                  RateLimiter* limiter = nullptr,
                                  ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override {
        return "YIFY Subtitles";
    }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://yifysubtitles.ch"; }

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

    /// @brief Map a YIFY language label (e.g. "English", "Greek") to ISO 639-1 (zero-heap).
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view mapLanguageNameToIso(std::string_view name) noexcept;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
