/// @file MetaScraper.cpp
/// @brief Implementation of Universal Meta-Scraper field merging and graceful degradation.
#include "MetaScraper.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "IScraper.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "ScraperValueObjects.h"

namespace tfm::scraper {

namespace {

void mergeCoreFields(tfm::media::Movie& dst, const tfm::media::Movie& src) {
    if (dst.title.empty()) {
        dst.title = src.title;
    }
    if (dst.originalTitle.empty()) {
        dst.originalTitle = src.originalTitle;
    }
    if (dst.tagline.empty()) {
        dst.tagline = src.tagline;
    }
    if (dst.plot.empty()) {
        dst.plot = src.plot;
    }
    if (!dst.year.has_value()) {
        dst.year = src.year;
    }
    if (!dst.runtime.has_value()) {
        dst.runtime = src.runtime;
    }
    if (dst.genres.empty()) {
        dst.genres = src.genres;
    }
    if (dst.directors.empty()) {
        dst.directors = src.directors;
    }
    if (dst.cast.empty()) {
        dst.cast = src.cast;
    }
    for (const tfm::media::ExternalId& ext : src.externalIds) {
        bool exists{false};
        for (const tfm::media::ExternalId& cur : dst.externalIds) {
            if (cur.provider == ext.provider && cur.id == ext.id) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            dst.externalIds.push_back(ext);
        }
    }
}

void mergeRatings(tfm::media::Movie& dst,
                  const std::vector<tfm::media::RatingEntry>& incoming,
                  std::set<std::string>& seenSources) {
    for (const tfm::media::RatingEntry& r : incoming) {
        if (r.score.has_value() && seenSources.insert(r.source).second) {
            dst.ratings.push_back(r);
        }
    }
}

void mergeArtwork(tfm::media::Movie& dst,
                  const std::vector<tfm::media::ArtworkRef>& incoming,
                  std::set<std::string>& seenUrls) {
    for (const tfm::media::ArtworkRef& art : incoming) {
        if (!art.urlOrPath.empty() && seenUrls.insert(art.urlOrPath).second) {
            dst.artwork.push_back(art);
        }
    }
}

void mergeShowCoreFields(tfm::media::TvShow& dst, const tfm::media::TvShow& src) {
    if (dst.title.empty()) {
        dst.title = src.title;
    }
    if (dst.originalTitle.empty()) {
        dst.originalTitle = src.originalTitle;
    }
    if (dst.plot.empty()) {
        dst.plot = src.plot;
    }
    if (dst.status.empty()) {
        dst.status = src.status;
    }
    if (!dst.year.has_value()) {
        dst.year = src.year;
    }
    if (dst.genres.empty()) {
        dst.genres = src.genres;
    }
    if (dst.cast.empty()) {
        dst.cast = src.cast;
    }
    if (dst.certification.empty()) {
        dst.certification = src.certification;
    }
    if (dst.studios.empty()) {
        dst.studios = src.studios;
    }
    if (dst.countries.empty()) {
        dst.countries = src.countries;
    }
    if (dst.spokenLanguages.empty()) {
        dst.spokenLanguages = src.spokenLanguages;
    }
    if (dst.premiered.empty()) {
        dst.premiered = src.premiered;
    }
    if (dst.trailerUrl.empty()) {
        dst.trailerUrl = src.trailerUrl;
    }

    for (const tfm::media::ExternalId& ext : src.externalIds) {
        bool exists{false};
        for (const tfm::media::ExternalId& cur : dst.externalIds) {
            if ((cur.provider == ext.provider) && (cur.id == ext.id)) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            dst.externalIds.push_back(ext);
        }
    }

    // Merge seasons and episodes by (seasonNumber, episodeNumber) filling empty fields only.
    for (const tfm::media::Season& srcSeason : src.seasons) {
        tfm::media::Season* dstSeason{nullptr};
        for (tfm::media::Season& cur : dst.seasons) {
            if (cur.seasonNumber == srcSeason.seasonNumber) {
                dstSeason = &cur;
                break;
            }
        }
        if (dstSeason == nullptr) {
            dst.seasons.push_back(srcSeason);
            continue;
        }
        if (dstSeason->name.empty()) {
            dstSeason->name = srcSeason.name;
        }
        for (const tfm::media::Episode& srcEp : srcSeason.episodes) {
            tfm::media::Episode* dstEp{nullptr};
            for (tfm::media::Episode& curEp : dstSeason->episodes) {
                if (curEp.episodeNumber == srcEp.episodeNumber) {
                    dstEp = &curEp;
                    break;
                }
            }
            if (dstEp == nullptr) {
                dstSeason->episodes.push_back(srcEp);
                continue;
            }
            if (dstEp->title.empty()) {
                dstEp->title = srcEp.title;
            }
            if (dstEp->plot.empty()) {
                dstEp->plot = srcEp.plot;
            }
            if (dstEp->aired.empty()) {
                dstEp->aired = srcEp.aired;
            }
            if (!dstEp->rating.has_value()) {
                dstEp->rating = srcEp.rating;
            }
        }
    }
}

} // namespace

MetaScraper::MetaScraper(const ScraperRegistry& registry, MetaPolicy policy)
    : registry_{registry}
    , policy_{std::move(policy)} {}

ScraperError MetaScraper::fetchMovie(
    const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
    LanguageCode lang,
    tfm::media::Movie& outMovie) const {
    outMovie = tfm::media::Movie{};

    bool anySuccess{false};
    ScraperError lastError{ScraperError::NotFound};
    std::map<std::string, tfm::media::Movie, std::less<>> fetchedCache{};
    std::map<std::string, ScraperError, std::less<>> failedCache{};

    auto fetchFromProvider = [&](const std::string& slug, tfm::media::Movie& out) -> ScraperError {
        const auto cached{fetchedCache.find(slug)};
        if (cached != fetchedCache.end()) {
            out = cached->second;
            return ScraperError::Ok;
        }
        const auto failed{failedCache.find(slug)};
        if (failed != failedCache.end()) {
            return failed->second;
        }
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            return ScraperError::NotFound;
        }
        const std::shared_ptr<IScraperProvider> base{registry_.findById(slug)};
        const auto metaScraper{std::dynamic_pointer_cast<IMetadataScraper>(base)};
        if (!metaScraper) {
            return ScraperError::NotFound;
        }
        const ScraperError err{
            metaScraper->fetchMovie(idIt->second, ScrapeOptions::withLanguage(lang), out)};
        if (err == ScraperError::Ok) {
            fetchedCache[slug] = out;
        } else {
            failedCache[slug] = err;
        }
        return err;
    };

    // 0. Per-field provider overrides (first non-empty wins; empty falls back to coreOrder).
    auto applyMovieField = [&](const std::string& key, const tfm::media::Movie& src) {
        if (key == "title" && outMovie.title.empty()) { outMovie.title = src.title; }
        else if (key == "originalTitle" && outMovie.originalTitle.empty()) { outMovie.originalTitle = src.originalTitle; }
        else if (key == "sortTitle" && outMovie.sortTitle.empty()) { outMovie.sortTitle = src.sortTitle; }
        else if (key == "tagline" && outMovie.tagline.empty()) { outMovie.tagline = src.tagline; }
        else if (key == "plot" && outMovie.plot.empty()) { outMovie.plot = src.plot; }
        else if (key == "year" && !outMovie.year.has_value()) { outMovie.year = src.year; }
        else if (key == "runtime" && !outMovie.runtime.has_value()) { outMovie.runtime = src.runtime; }
        else if (key == "genres" && outMovie.genres.empty()) { outMovie.genres = src.genres; }
        else if (key == "tags" && outMovie.tags.empty()) { outMovie.tags = src.tags; }
        else if (key == "directors" && outMovie.directors.empty()) { outMovie.directors = src.directors; }
        else if (key == "cast" && outMovie.cast.empty()) { outMovie.cast = src.cast; }
        else if (key == "certification" && outMovie.certification.empty()) { outMovie.certification = src.certification; }
        else if (key == "studios" && outMovie.studios.empty()) { outMovie.studios = src.studios; }
        else if (key == "countries" && outMovie.countries.empty()) { outMovie.countries = src.countries; }
        else if (key == "spokenLanguages" && outMovie.spokenLanguages.empty()) { outMovie.spokenLanguages = src.spokenLanguages; }
        else if (key == "premiered" && outMovie.premiered.empty()) { outMovie.premiered = src.premiered; }
        else if (key == "writers" && outMovie.writers.empty()) { outMovie.writers = src.writers; }
        else if (key == "producers" && outMovie.producers.empty()) { outMovie.producers = src.producers; }
        else if (key == "trailerUrl" && outMovie.trailerUrl.empty()) { outMovie.trailerUrl = src.trailerUrl; }
        else if (key == "top250" && outMovie.top250 == 0U) { outMovie.top250 = src.top250; }
        else if (key == "setName" && outMovie.setName.empty()) { outMovie.setName = src.setName; }
    };
    for (const auto& [fieldKey, order] : policy_.fieldOrder) {
        for (const std::string& slug : order) {
            tfm::media::Movie partial{};
            const ScraperError err{fetchFromProvider(slug, partial)};
            if (err == ScraperError::Ok) {
                anySuccess = true;
                applyMovieField(fieldKey, partial);
                for (const tfm::media::ExternalId& ext : partial.externalIds) {
                    bool exists{false};
                    for (const tfm::media::ExternalId& cur : outMovie.externalIds) {
                        if (cur.provider == ext.provider && cur.id == ext.id) {
                            exists = true;
                            break;
                        }
                    }
                    if (!exists) {
                        outMovie.externalIds.push_back(ext);
                    }
                }
            } else {
                lastError = err;
            }
        }
    }

    // 1. Core metadata in configured priority order.
    for (const std::string& slug : policy_.coreOrder) {
        tfm::media::Movie partial{};
        const ScraperError err{fetchFromProvider(slug, partial)};
        if (err == ScraperError::Ok) {
            anySuccess = true;
            mergeCoreFields(outMovie, partial);
        } else {
            lastError = err;
        }
    }

    // 2. Ratings merged across configured rating providers (deduplicated by source).
    std::set<std::string> seenRatings{};
    for (const std::string& slug : policy_.ratingOrder) {
        tfm::media::Movie partial{};
        const ScraperError err{fetchFromProvider(slug, partial)};
        if (err == ScraperError::Ok) {
            anySuccess = true;
            mergeRatings(outMovie, partial.ratings, seenRatings);
        } else {
            lastError = err;
        }
    }

    // 3. Artwork merged across configured artwork providers (deduplicated by URL).
    std::set<std::string> seenUrls{};
    for (const std::string& slug : policy_.artworkOrder) {
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            continue;
        }
        const std::shared_ptr<IScraperProvider> base{registry_.findById(slug)};
        const auto artScraper{std::dynamic_pointer_cast<IArtworkScraper>(base)};
        if (!artScraper) {
            continue;
        }
        std::vector<tfm::media::ArtworkRef> arts{};
        const ScraperError err{
            artScraper->fetchArtwork(idIt->second, ScraperMediaKind::Movie,
                                     ScrapeOptions::withLanguage(lang), arts)};
        if (err == ScraperError::Ok) {
            anySuccess = true;
            mergeArtwork(outMovie, arts, seenUrls);
        } else {
            lastError = err;
        }
    }

    return anySuccess ? ScraperError::Ok : lastError;
}

ScraperError MetaScraper::fetchAlbum(
    const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
    LanguageCode lang,
    tfm::media::Album& outAlbum) const {
    outAlbum = tfm::media::Album{};
    bool anySuccess{false};
    ScraperError lastError{ScraperError::NotFound};
    std::set<std::string> seenUrls{};

    for (const std::string& slug : policy_.coreOrder) {
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            continue;
        }
        const auto musicScraper{std::dynamic_pointer_cast<IMusicScraper>(registry_.findById(slug))};
        if (!musicScraper) {
            continue;
        }
        tfm::media::Album partial{};
        const ScraperError err{
            musicScraper->fetchAlbum(idIt->second, ScrapeOptions::withLanguage(lang), partial)};
        if (err != ScraperError::Ok) {
            lastError = err;
            continue;
        }
        anySuccess = true;
        if (outAlbum.title.empty()) {
            outAlbum.title = partial.title;
        }
        if (outAlbum.artistName.empty()) {
            outAlbum.artistName = partial.artistName;
        }
        if (outAlbum.review.empty()) {
            outAlbum.review = partial.review;
        }
        if (!outAlbum.year.has_value()) {
            outAlbum.year = partial.year;
        }
        if (outAlbum.genres.empty()) {
            outAlbum.genres = partial.genres;
        }
        if (outAlbum.songs.empty()) {
            outAlbum.songs = partial.songs;
        }
        for (const tfm::media::ArtworkRef& art : partial.artwork) {
            if (!art.urlOrPath.empty() && seenUrls.insert(art.urlOrPath).second) {
                outAlbum.artwork.push_back(art);
            }
        }
    }
    return anySuccess ? ScraperError::Ok : lastError;
}

ScraperError MetaScraper::fetchArtist(
    const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
    LanguageCode lang,
    tfm::media::Artist& outArtist) const {
    outArtist = tfm::media::Artist{};
    bool anySuccess{false};
    ScraperError lastError{ScraperError::NotFound};
    std::set<std::string> seenUrls{};

    for (const std::string& slug : policy_.coreOrder) {
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            continue;
        }
        const auto musicScraper{std::dynamic_pointer_cast<IMusicScraper>(registry_.findById(slug))};
        if (!musicScraper) {
            continue;
        }
        tfm::media::Artist partial{};
        const ScraperError err{
            musicScraper->fetchArtist(idIt->second, ScrapeOptions::withLanguage(lang), partial)};
        if (err != ScraperError::Ok) {
            lastError = err;
            continue;
        }
        anySuccess = true;
        if (outArtist.name.empty()) {
            outArtist.name = partial.name;
        }
        if (outArtist.sortName.empty()) {
            outArtist.sortName = partial.sortName;
        }
        if (outArtist.biography.empty()) {
            outArtist.biography = partial.biography;
        }
        if (outArtist.genres.empty()) {
            outArtist.genres = partial.genres;
        }
        for (const tfm::media::ArtworkRef& art : partial.artwork) {
            if (!art.urlOrPath.empty() && seenUrls.insert(art.urlOrPath).second) {
                outArtist.artwork.push_back(art);
            }
        }
    }
    return anySuccess ? ScraperError::Ok : lastError;
}

ScraperError MetaScraper::fetchSong(
    const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
    LanguageCode lang,
    tfm::media::Song& outSong) const {
    outSong = tfm::media::Song{};
    bool anySuccess{false};
    ScraperError lastError{ScraperError::NotFound};

    for (const std::string& slug : policy_.coreOrder) {
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            continue;
        }
        const auto musicScraper{std::dynamic_pointer_cast<IMusicScraper>(registry_.findById(slug))};
        if (!musicScraper) {
            continue;
        }
        tfm::media::Song partial{};
        const ScraperError err{
            musicScraper->fetchSong(idIt->second, ScrapeOptions::withLanguage(lang), partial)};
        if (err != ScraperError::Ok) {
            lastError = err;
            continue;
        }
        anySuccess = true;
        if (outSong.title.empty()) {
            outSong.title = partial.title;
        }
        if (outSong.artistName.empty()) {
            outSong.artistName = partial.artistName;
        }
        if (outSong.albumTitle.empty()) {
            outSong.albumTitle = partial.albumTitle;
        }
        if (!outSong.year.has_value()) {
            outSong.year = partial.year;
        }
        if (outSong.durationSec == 0U) {
            outSong.durationSec = partial.durationSec;
        }
    }
    return anySuccess ? ScraperError::Ok : lastError;
}

ScraperError MetaScraper::fetchTvShow(
    const std::map<std::string, tfm::media::ExternalId, std::less<>>& idsByProvider,
    LanguageCode lang,
    tfm::media::TvShow& outShow) const {
    outShow = tfm::media::TvShow{};

    bool anySuccess{false};
    ScraperError lastError{ScraperError::NotFound};
    std::map<std::string, tfm::media::TvShow, std::less<>> fetchedCache{};
    std::map<std::string, ScraperError, std::less<>> failedCache{};

    auto fetchFromProvider = [&](const std::string& slug, tfm::media::TvShow& out) -> ScraperError {
        const auto cached{fetchedCache.find(slug)};
        if (cached != fetchedCache.end()) {
            out = cached->second;
            return ScraperError::Ok;
        }
        const auto failed{failedCache.find(slug)};
        if (failed != failedCache.end()) {
            return failed->second;
        }
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            return ScraperError::NotFound;
        }
        const auto metaScraper{std::dynamic_pointer_cast<IMetadataScraper>(registry_.findById(slug))};
        if (!metaScraper) {
            return ScraperError::NotFound;
        }
        const ScraperError err{
            metaScraper->fetchTvShow(idIt->second, ScrapeOptions::withLanguage(lang), out)};
        if (err == ScraperError::Ok) {
            fetchedCache[slug] = out;
        } else {
            failedCache[slug] = err;
        }
        return err;
    };

    // 0. Per-field provider overrides (first non-empty wins; empty falls back to coreOrder).
    auto applyShowField = [&](const std::string& key, const tfm::media::TvShow& src) {
        if (key == "title" && outShow.title.empty()) { outShow.title = src.title; }
        else if (key == "originalTitle" && outShow.originalTitle.empty()) { outShow.originalTitle = src.originalTitle; }
        else if (key == "plot" && outShow.plot.empty()) { outShow.plot = src.plot; }
        else if (key == "status" && outShow.status.empty()) { outShow.status = src.status; }
        else if (key == "year" && !outShow.year.has_value()) { outShow.year = src.year; }
        else if (key == "genres" && outShow.genres.empty()) { outShow.genres = src.genres; }
        else if (key == "cast" && outShow.cast.empty()) { outShow.cast = src.cast; }
        else if (key == "certification" && outShow.certification.empty()) { outShow.certification = src.certification; }
        else if (key == "studios" && outShow.studios.empty()) { outShow.studios = src.studios; }
        else if (key == "countries" && outShow.countries.empty()) { outShow.countries = src.countries; }
        else if (key == "spokenLanguages" && outShow.spokenLanguages.empty()) { outShow.spokenLanguages = src.spokenLanguages; }
        else if (key == "premiered" && outShow.premiered.empty()) { outShow.premiered = src.premiered; }
    };
    for (const auto& [fieldKey, order] : policy_.fieldOrder) {
        for (const std::string& slug : order) {
            tfm::media::TvShow partial{};
            const ScraperError err{fetchFromProvider(slug, partial)};
            if (err == ScraperError::Ok) {
                anySuccess = true;
                applyShowField(fieldKey, partial);
            } else {
                lastError = err;
            }
        }
    }

    // 1. Core metadata and episodes merged in priority order.
    for (const std::string& slug : policy_.coreOrder) {
        tfm::media::TvShow partial{};
        const ScraperError err{fetchFromProvider(slug, partial)};
        if (err == ScraperError::Ok) {
            anySuccess = true;
            mergeShowCoreFields(outShow, partial);
        } else {
            lastError = err;
        }
    }

    // 2. Ratings merged and deduplicated by source.
    std::set<std::string> seenRatings{};
    for (const std::string& slug : policy_.ratingOrder) {
        tfm::media::TvShow partial{};
        const ScraperError err{fetchFromProvider(slug, partial)};
        if (err == ScraperError::Ok) {
            anySuccess = true;
            for (const tfm::media::RatingEntry& r : partial.ratings) {
                if (r.score.has_value() && seenRatings.insert(r.source).second) {
                    outShow.ratings.push_back(r);
                }
            }
        } else {
            lastError = err;
        }
    }

    // 3. TV show artwork merged and deduplicated by URL/path.
    std::set<std::string> seenUrls{};
    for (const std::string& slug : policy_.artworkOrder) {
        const auto idIt{idsByProvider.find(slug)};
        if (idIt == idsByProvider.end()) {
            continue;
        }
        const auto artScraper{std::dynamic_pointer_cast<IArtworkScraper>(registry_.findById(slug))};
        if (!artScraper) {
            continue;
        }
        std::vector<tfm::media::ArtworkRef> arts{};
        const ScraperError err{
            artScraper->fetchArtwork(idIt->second, ScraperMediaKind::TvShow,
                                     ScrapeOptions::withLanguage(lang), arts)};
        if (err == ScraperError::Ok) {
            anySuccess = true;
            for (const tfm::media::ArtworkRef& art : arts) {
                if (!art.urlOrPath.empty() && seenUrls.insert(art.urlOrPath).second) {
                    outShow.artwork.push_back(art);
                }
            }
        } else {
            lastError = err;
        }
    }

    return anySuccess ? ScraperError::Ok : lastError;
}

} // namespace tfm::scraper
