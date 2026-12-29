/// @file HdTrailersScraper.h
/// @brief HD-Trailers.net direct MP4/MOV trailer scraper (zero std::regex).
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "IScraper.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

class IHttpClient;
class RateLimiter;
class ResponseCache;

/// @class HdTrailersScraper
/// @brief Pure C++17 ITrailerScraper extracting direct MP4/MOV links from HD-Trailers.net.
class HdTrailersScraper final : public ITrailerScraper {
public:
    /// @brief Construct an HdTrailersScraper bound to an IHttpClient seam.
    explicit HdTrailersScraper(IHttpClient& http,
                               RateLimiter* limiter = nullptr,
                               ResponseCache* cache = nullptr);

    /// @copydoc IScraperProvider::id
    [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }

    /// @copydoc IScraperProvider::displayName
    [[nodiscard]] std::string_view displayName() const noexcept override { return "HD-Trailers.net"; }
    [[nodiscard]] std::string_view defaultBaseUrl() const noexcept override { return "https://www.hd-trailers.net"; }

    /// @copydoc IScraperProvider::capabilities
    [[nodiscard]] ScraperCaps capabilities() const noexcept override;

    /// @copydoc IScraperProvider::configure
    /// @copydoc IScraperProvider::configSchema
    [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }

    void configure(const ScraperConfig& config) override;

    /// @copydoc ITrailerScraper::fetchTrailers
    [[nodiscard]] ScraperError fetchTrailers(const tfm::media::ExternalId& extId,
                                             const ScrapeOptions& opts,
                                             std::vector<TrailerResult>& outTrailers) override;

    /// @brief Normalize a movie title into a lowercase hyphenated HD-Trailers URL slug.
    /// @param[in] title Movie title (e.g. "The Matrix (1999)").
    /// @return ASCII lowercase slug (e.g. "the-matrix-1999").
    [[nodiscard]] static std::string toMovieSlug(std::string_view title);

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
    ResponseCache* cache_{nullptr};
    ScraperId id_;
    ScraperConfig config_{};
};

} // namespace tfm::scraper
