/// @file MetaScraper.h
/// @brief Universal Meta-Scraper merging metadata, ratings, and artwork across providers.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @struct MetaPolicy
/// @brief Ordered provider priority lists per field group for Universal MetaScraper.
struct MetaPolicy final {
    std::vector<std::string> coreOrder{};    ///< Priority order for title, plot, year, genres, cast.
    std::vector<std::string> ratingOrder{};  ///< Providers queried and merged for ratings.
    std::vector<std::string> artworkOrder{}; ///< Providers queried and merged for artwork.
    /// @brief Optional per-field ordered provider overrides keyed by ScrapeFieldMask key.
    std::map<std::string, std::vector<std::string>, std::less<>> fieldOrder{};
};

/// @class MetaScraper
/// @brief tinyMediaManager-style Universal Meta-Scraper with graceful partial degradation.
class MetaScraper final {
public:
    /// @brief Construct a MetaScraper using a ScraperRegistry and field-merge policy.
    /// @param[in] registry Registry containing configured scraper providers.
    /// @param[in] policy Ordered per-field provider priorities.
    MetaScraper(const ScraperRegistry& registry, MetaPolicy policy);

    /// @brief Fetch and merge movie metadata, ratings, and artwork across configured providers.
    /// @param[in] idsByProvider Map from scraper slug (e.g. "tmdb", "imdb") to ExternalId.
    /// @param[in] lang Preferred language.
    /// @param[out] outMovie Merged Movie entity on ScraperError::Ok.
    /// @return ScraperError::Ok if at least one provider succeeded; last error otherwise.
    [[nodiscard]] ScraperError fetchMovie(
        const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
        LanguageCode lang,
        tfm::media::Movie& outMovie) const;

    /// @brief Fetch and merge Album metadata, tracklist, and artwork across music providers.
    [[nodiscard]] ScraperError fetchAlbum(
        const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
        LanguageCode lang,
        tfm::media::Album& outAlbum) const;

    /// @brief Fetch and merge Artist biography, genres, and artwork across music providers.
    [[nodiscard]] ScraperError fetchArtist(
        const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
        LanguageCode lang,
        tfm::media::Artist& outArtist) const;

    /// @brief Fetch and merge Song metadata across music providers.
    [[nodiscard]] ScraperError fetchSong(
        const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
        LanguageCode lang,
        tfm::media::Song& outSong) const;

    /// @brief Fetch and merge TV show metadata, seasons/episodes, ratings, and artwork.
    [[nodiscard]] ScraperError fetchTvShow(
        const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
        LanguageCode lang,
        tfm::media::TvShow& outShow) const;

private:
    const ScraperRegistry& registry_;
    MetaPolicy policy_{};
};

} // namespace tfm::scraper
