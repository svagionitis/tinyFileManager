/// @file ScrapeMatchSession.h
/// @brief Zero-Qt interactive search, ranking, and candidate fetch session over ScraperRegistry.
#pragma once

#include <cstddef>

#include <string>
#include <string_view>
#include <vector>

#include "MatchPinStore.h"
#include "MediaEntities.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

/// @class ScrapeMatchSession
/// @brief Orchestrates provider discovery, search fan-out, deduplication, and candidate fetching.
class ScrapeMatchSession final {
public:
    static constexpr std::size_t kMaxSearchResults{50U};

    /// @brief Construct a session bound to an existing ScraperRegistry.
    /// @param[in] registry Non-owning reference to configured ScraperRegistry.
    explicit ScrapeMatchSession(const ScraperRegistry& registry) noexcept;

    /// @brief List sorted provider slugs supporting the requested ScraperMediaKind.
    /// @param[in] kind Movie, TvShow, Episode, Artist, Album, or Song.
    /// @return Sorted provider slug strings.
    [[nodiscard]] std::vector<std::string> listProviders(ScraperMediaKind kind) const;

    /// @brief Search one provider (or all matching providers when providerSlug is "" or "all").
    /// @param[in] providerSlug Specific scraper slug, or "" / "all" for fan-out.
    /// @param[in] query Search title, optional year, language, and media kind.
    /// @param[out] outResults Deduplicated, deterministically ranked candidates (<= kMaxSearchResults).
    /// @param[in] pinStore Optional pin/rejection store (nullptr preserves legacy behavior).
    /// @return ScraperError::Ok if at least one provider succeeded; last error otherwise.
    [[nodiscard]] ScraperError search(std::string_view providerSlug,
                                      const ScraperQuery& query,
                                      std::vector<SearchResult>& outResults,
                                      const MatchPinStore* pinStore = nullptr) const;

    /// @brief Fetch full Movie metadata for a selected SearchResult candidate.
    /// @param[in] candidate Candidate returned by search().
    /// @param[in] lang Preferred metadata language.
    /// @param[out] outMovie Populated Movie entity on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] ScraperError fetchMovie(const SearchResult& candidate,
                                          LanguageCode lang,
                                          tfm::media::Movie& outMovie) const;

    /// @brief Fetch full TvShow metadata for a selected SearchResult candidate.
    /// @param[in] candidate Candidate returned by search().
    /// @param[in] lang Preferred metadata language.
    /// @param[out] outShow Populated TvShow entity on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] ScraperError fetchTvShow(const SearchResult& candidate,
                                           LanguageCode lang,
                                           tfm::media::TvShow& outShow) const;

    /// @brief Fetch full Song metadata for a selected SearchResult candidate.
    /// @param[in] candidate Candidate returned by search().
    /// @param[in] lang Preferred metadata language.
    /// @param[out] outSong Populated Song entity on ScraperError::Ok.
    /// @return ScraperError::Ok on success.
    [[nodiscard]] ScraperError fetchSong(const SearchResult& candidate,
                                         LanguageCode lang,
                                         tfm::media::Song& outSong) const;

private:
    const ScraperRegistry& registry_;
};

} // namespace tfm::scraper
