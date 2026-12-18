/// @file ScraperRegistry.cpp
/// @brief Implementation of ScraperRegistry.
#include "ScraperRegistry.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AniDbScraper.h"
#include "AniListScraper.h"
#include "BsPlayerScraper.h"
#include "DeezerScraper.h"
#include "DiscogsScraper.h"
#include "FanartScraper.h"
#include "GestdownScraper.h"
#include "HdTrailersScraper.h"
#include "IHttpClient.h"
#include "IScraper.h"
#include "ImdbScraper.h"
#include "ItunesScraper.h"
#include "JimakuScraper.h"
#include "LastFmScraper.h"
#include "MalScraper.h"
#include "MdbListScraper.h"
#include "MpdbScraper.h"
#include "MusicBrainzScraper.h"
#include "NextEpisodeScraper.h"
#include "OfdbScraper.h"
#include "OmdbScraper.h"
#include "OpenSubtitlesScraper.h"
#include "PodnapisiScraper.h"
#include "RottenTomatoesScraper.h"
#include "SubSourceScraper.h"
#include "SubdlScraper.h"
#include "TheAudioDbScraper.h"
#include "TmdbScraper.h"
#include "TraktScraper.h"
#include "TvMazeScraper.h"
#include "TvdbScraper.h"
#include "WikidataScraper.h"
#include "WikipediaScraper.h"
#include "YifySubtitlesScraper.h"

namespace tfm::scraper {

bool ScraperRegistry::registerProvider(std::shared_ptr<IScraperProvider> provider) {
    if (!provider) {
        return false;
    }
    const std::string key{provider->id().str()};
    providers_[key] = std::move(provider);
    return true;
}

std::shared_ptr<IScraperProvider> ScraperRegistry::findById(std::string_view id) const {
    const auto it{providers_.find(id)};
    if (it == providers_.end()) {
        return nullptr;
    }
    return it->second;
}

std::vector<std::shared_ptr<IScraperProvider>> ScraperRegistry::listAll() const {
    std::vector<std::shared_ptr<IScraperProvider>> out{};
    out.reserve(providers_.size());
    for (const auto& kv : providers_) {
        out.push_back(kv.second);
    }
    return out;
}

void ScraperRegistry::registerBuiltins(IHttpClient& http,
                                       RateLimiter* limiter,
                                       ResponseCache* cache) {
    (void)registerProvider(std::make_shared<TmdbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<TvdbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<OmdbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<ImdbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<RottenTomatoesScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<TraktScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<NextEpisodeScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<WikipediaScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<WikidataScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<FanartScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<MusicBrainzScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<DiscogsScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<LastFmScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<TheAudioDbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<OpenSubtitlesScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<OfdbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<AniDbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<MalScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<MdbListScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<MpdbScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<TvMazeScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<AniListScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<ItunesScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<DeezerScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<HdTrailersScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<SubdlScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<YifySubtitlesScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<PodnapisiScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<GestdownScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<BsPlayerScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<SubSourceScraper>(http, limiter, cache));
    (void)registerProvider(std::make_shared<JimakuScraper>(http, limiter, cache));
}

} // namespace tfm::scraper
