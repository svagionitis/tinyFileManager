/// @file MediaValueObjects.cpp
/// @brief Implementation of validated MediaCore value objects and provider slug helpers.
#include "MediaValueObjects.h"

#include <cmath>
#include <cstdint>

#include <optional>
#include <string_view>

#include "AsciiUtils.h"

namespace tfm::media {

std::optional<ReleaseYear> ReleaseYear::create(std::uint16_t year) noexcept {
    if (year < kMinYear || year > kMaxYear) {
        return std::nullopt;
    }
    return ReleaseYear{year};
}

std::optional<RatingScore> RatingScore::create(float score) noexcept {
    if (!std::isfinite(score)) {
        return std::nullopt;
    }
    if (score < kMinScore || score > kMaxScore) {
        return std::nullopt;
    }
    return RatingScore{score};
}

std::optional<RuntimeMinutes> RuntimeMinutes::create(std::uint16_t minutes) noexcept {
    if (minutes > kMaxMinutes) {
        return std::nullopt;
    }
    return RuntimeMinutes{minutes};
}

std::optional<TrackNumber> TrackNumber::create(std::uint16_t track) noexcept {
    if (track < kMinTrack || track > kMaxTrack) {
        return std::nullopt;
    }
    return TrackNumber{track};
}

std::optional<DiscNumber> DiscNumber::create(std::uint16_t disc) noexcept {
    if (disc < kMinDisc || disc > kMaxDisc) {
        return std::nullopt;
    }
    return DiscNumber{disc};
}

std::string_view providerSlug(ExternalProvider provider) noexcept {
    switch (provider) {
        case ExternalProvider::Tmdb:
            return "tmdb";
        case ExternalProvider::Imdb:
            return "imdb";
        case ExternalProvider::Tvdb:
            return "tvdb";
        case ExternalProvider::Trakt:
            return "trakt";
        case ExternalProvider::MusicBrainz:
            return "musicbrainz";
        case ExternalProvider::Discogs:
            return "discogs";
        case ExternalProvider::Custom:
            return "custom";
    }
    return "custom";
}

ExternalProvider parseProvider(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "tmdb")) {
        return ExternalProvider::Tmdb;
    }
    if (tfm::file::equalsIgnoreCase(slug, "imdb")) {
        return ExternalProvider::Imdb;
    }
    if (tfm::file::equalsIgnoreCase(slug, "tvdb")) {
        return ExternalProvider::Tvdb;
    }
    if (tfm::file::equalsIgnoreCase(slug, "trakt")) {
        return ExternalProvider::Trakt;
    }
    if (tfm::file::equalsIgnoreCase(slug, "musicbrainz")) {
        return ExternalProvider::MusicBrainz;
    }
    if (tfm::file::equalsIgnoreCase(slug, "discogs")) {
        return ExternalProvider::Discogs;
    }
    return ExternalProvider::Custom;
}

} // namespace tfm::media
