/// @file ScrapeMatchSession.cpp
/// @brief Implementation of zero-Qt interactive scrape search and candidate fetch session.
#include "ScrapeMatchSession.h"

#include <cstddef>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "IScraper.h"
#include "MatchPinStore.h"

namespace tfm::scraper {
namespace {

[[nodiscard]] bool isMusicKind(ScraperMediaKind kind) noexcept {
    return kind == ScraperMediaKind::Artist ||
           kind == ScraperMediaKind::Album ||
           kind == ScraperMediaKind::Song;
}

[[nodiscard]] float effectiveScore(const SearchResult& r, const ScraperQuery& query) noexcept {
    float score{r.score.has_value() ? r.score->value() : 0.5F};
    if (query.year.has_value() && r.year.has_value() &&
        query.year->value() == r.year->value()) {
        score += 0.15F;
    }
    return score;
}

[[nodiscard]] bool isDuplicateResult(const std::vector<SearchResult>& list,
                                     const SearchResult& cand) {
    const std::string_view candProv{cand.providerId.has_value() ? cand.providerId->view()
                                                                : std::string_view{}};
    for (const SearchResult& ex : list) {
        const std::string_view exProv{ex.providerId.has_value() ? ex.providerId->view()
                                                                : std::string_view{}};
        if (tfm::file::equalsIgnoreCase(exProv, candProv) &&
            ex.externalId.provider == cand.externalId.provider &&
            ex.externalId.id == cand.externalId.id) {
            return true;
        }
    }
    return false;
}

void appendProviderResults(const ScraperId& provId,
                           std::vector<SearchResult>& batch,
                           std::vector<SearchResult>& merged) {
    for (SearchResult& r : batch) {
        if (!r.providerId.has_value()) {
            r.providerId = provId;
        }
        if (!isDuplicateResult(merged, r)) {
            merged.push_back(std::move(r));
        }
    }
}

[[nodiscard]] std::string_view resolveProviderSlug(const SearchResult& cand) noexcept {
    if (cand.providerId.has_value()) {
        return cand.providerId->view();
    }
    return tfm::media::providerSlug(cand.externalId.provider);
}

} // namespace

ScrapeMatchSession::ScrapeMatchSession(const ScraperRegistry& registry) noexcept
    : registry_{registry} {}

std::vector<std::string> ScrapeMatchSession::listProviders(ScraperMediaKind kind) const {
    const bool wantMusic{isMusicKind(kind)};
    std::vector<std::string> slugs{};
    const std::vector<std::shared_ptr<IScraperProvider>> all{registry_.listAll()};
    for (const std::shared_ptr<IScraperProvider>& prov : all) {
        if (!prov) {
            continue;
        }
        const ScraperCaps caps{prov->capabilities()};
        if ((wantMusic && caps.music) || (!wantMusic && caps.metadata)) {
            slugs.push_back(prov->id().str());
        }
    }
    return slugs;
}

ScraperError ScrapeMatchSession::search(std::string_view providerSlug,
                                        const ScraperQuery& query,
                                        std::vector<SearchResult>& outResults,
                                        const MatchPinStore* pinStore) const {
    outResults.clear();
    if (query.title.empty() && !query.externalId.has_value()) {
        return ScraperError::InvalidConfig;
    }

    const bool fanOut{providerSlug.empty() ||
                      tfm::file::equalsIgnoreCase(providerSlug, "all")};
    std::vector<std::shared_ptr<IScraperProvider>> targets{};
    if (fanOut) {
        const std::vector<std::string> slugs{listProviders(query.mediaKind)};
        for (const std::string& slug : slugs) {
            std::shared_ptr<IScraperProvider> p{registry_.findById(slug)};
            if (p) {
                targets.push_back(std::move(p));
            }
        }
    } else {
        std::shared_ptr<IScraperProvider> p{registry_.findById(providerSlug)};
        if (!p) {
            return ScraperError::NotFound;
        }
        targets.push_back(std::move(p));
    }

    if (targets.empty()) {
        return ScraperError::NotFound;
    }

    const bool wantMusic{isMusicKind(query.mediaKind)};
    bool anySucceeded{false};
    ScraperError lastErr{ScraperError::NotFound};

    for (const std::shared_ptr<IScraperProvider>& prov : targets) {
        std::vector<SearchResult> batch{};
        ScraperError err{ScraperError::InvalidConfig};
        if (wantMusic) {
            const auto musicProv{std::dynamic_pointer_cast<IMusicScraper>(prov)};
            if (!musicProv) {
                lastErr = ScraperError::InvalidConfig;
                continue;
            }
            err = musicProv->searchMusic(query, batch);
        } else {
            const auto metaProv{std::dynamic_pointer_cast<IMetadataScraper>(prov)};
            if (!metaProv) {
                lastErr = ScraperError::InvalidConfig;
                continue;
            }
            err = metaProv->search(query, batch);
        }

        if (err == ScraperError::Ok) {
            anySucceeded = true;
            appendProviderResults(prov->id(), batch, outResults);
        } else {
            lastErr = err;
        }
    }

    if (!anySucceeded) {
        return lastErr;
    }

    if (pinStore != nullptr) {
        const MatchPinKey pinKey{query.mediaKind, query.title, query.year};
        outResults.erase(
            std::remove_if(outResults.begin(), outResults.end(),
                           [pinStore, &pinKey](const SearchResult& r) {
                               return pinStore->isRejected(pinKey, resolveProviderSlug(r),
                                                           r.externalId);
                           }),
            outResults.end());
    }

    std::stable_sort(outResults.begin(), outResults.end(),
                     [&query](const SearchResult& a, const SearchResult& b) {
                         const float sa{effectiveScore(a, query)};
                         const float sb{effectiveScore(b, query)};
                         if (sa != sb) {
                             return sa > sb;
                         }
                         return a.title < b.title;
                     });

    if (pinStore != nullptr) {
        const MatchPinKey pinKey{query.mediaKind, query.title, query.year};
        std::string pinnedProv{};
        const auto pinnedId{pinStore->lookupPin(pinKey, &pinnedProv)};
        if (pinnedId.has_value()) {
            for (std::size_t i{0U}; i < outResults.size(); ++i) {
                const bool provMatches{
                    pinnedProv.empty() ||
                    tfm::file::equalsIgnoreCase(resolveProviderSlug(outResults[i]), pinnedProv)};
                if (provMatches && outResults[i].externalId.provider == pinnedId->provider &&
                    outResults[i].externalId.id == pinnedId->id) {
                    outResults[i].score = MatchScore::create(1.0F);
                    if (i > 0U) {
                        std::rotate(outResults.begin(),
                                    outResults.begin() + static_cast<std::ptrdiff_t>(i),
                                    outResults.begin() + static_cast<std::ptrdiff_t>(i + 1U));
                    }
                    break;
                }
            }
        }
    }

    if (outResults.size() > kMaxSearchResults) {
        outResults.resize(kMaxSearchResults);
    }
    return ScraperError::Ok;
}

ScraperError ScrapeMatchSession::fetchMovie(const SearchResult& candidate,
                                            LanguageCode lang,
                                            tfm::media::Movie& outMovie) const {
    const std::string_view slug{resolveProviderSlug(candidate)};
    if (slug.empty()) {
        return ScraperError::InvalidConfig;
    }
    const std::shared_ptr<IScraperProvider> prov{registry_.findById(slug)};
    if (!prov) {
        return ScraperError::NotFound;
    }
    const auto metaProv{std::dynamic_pointer_cast<IMetadataScraper>(prov)};
    if (!metaProv) {
        return ScraperError::InvalidConfig;
    }
    return metaProv->fetchMovie(candidate.externalId, ScrapeOptions::withLanguage(lang), outMovie);
}

ScraperError ScrapeMatchSession::fetchTvShow(const SearchResult& candidate,
                                             LanguageCode lang,
                                             tfm::media::TvShow& outShow) const {
    const std::string_view slug{resolveProviderSlug(candidate)};
    if (slug.empty()) {
        return ScraperError::InvalidConfig;
    }
    const std::shared_ptr<IScraperProvider> prov{registry_.findById(slug)};
    if (!prov) {
        return ScraperError::NotFound;
    }
    const auto metaProv{std::dynamic_pointer_cast<IMetadataScraper>(prov)};
    if (!metaProv) {
        return ScraperError::InvalidConfig;
    }
    return metaProv->fetchTvShow(candidate.externalId, ScrapeOptions::withLanguage(lang), outShow);
}

ScraperError ScrapeMatchSession::fetchSong(const SearchResult& candidate,
                                           LanguageCode lang,
                                           tfm::media::Song& outSong) const {
    const std::string_view slug{resolveProviderSlug(candidate)};
    if (slug.empty()) {
        return ScraperError::InvalidConfig;
    }
    const std::shared_ptr<IScraperProvider> prov{registry_.findById(slug)};
    if (!prov) {
        return ScraperError::NotFound;
    }
    const auto musicProv{std::dynamic_pointer_cast<IMusicScraper>(prov)};
    if (!musicProv) {
        return ScraperError::InvalidConfig;
    }
    return musicProv->fetchSong(candidate.externalId, ScrapeOptions::withLanguage(lang), outSong);
}

} // namespace tfm::scraper
