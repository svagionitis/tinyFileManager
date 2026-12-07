/// @file ScraperRegistry.h
/// @brief Registry for discovering and looking up scraper providers by ScraperId.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "IScraper.h"

namespace tfm::scraper {

/// @class ScraperRegistry
/// @brief Owns and indexes registered IScraperProvider instances by ScraperId.
class ScraperRegistry final {
public:
    /// @brief Register a provider (replaces any existing provider with the same ID).
    /// @param[in] provider Non-null provider shared pointer.
    /// @return True if registered; false if provider is null.
    [[nodiscard]] bool registerProvider(std::shared_ptr<IScraperProvider> provider);

    /// @brief Look up a provider by its string slug.
    /// @param[in] id Slug (e.g. "tmdb", "imdb").
    /// @return Shared pointer to provider, or nullptr if not registered.
    [[nodiscard]] std::shared_ptr<IScraperProvider> findById(std::string_view id) const;

    /// @brief Return all registered providers sorted by ScraperId.
    [[nodiscard]] std::vector<std::shared_ptr<IScraperProvider>> listAll() const;

private:
    std::map<std::string, std::shared_ptr<IScraperProvider>, std::less<>> providers_{};
};

} // namespace tfm::scraper
