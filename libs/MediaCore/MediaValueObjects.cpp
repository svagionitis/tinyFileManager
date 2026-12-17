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
        case ExternalProvider::Ofdb:
            return "ofdb";
        case ExternalProvider::AniDb:
            return "anidb";
        case ExternalProvider::Mal:
            return "mal";
        case ExternalProvider::MdbList:
            return "mdblist";
        case ExternalProvider::Mpdb:
            return "mpdb";
        case ExternalProvider::TvMaze:
            return "tvmaze";
        case ExternalProvider::AniList:
            return "anilist";
        case ExternalProvider::Itunes:
            return "itunes";
        case ExternalProvider::Deezer:
            return "deezer";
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
    if (tfm::file::equalsIgnoreCase(slug, "ofdb")) {
        return ExternalProvider::Ofdb;
    }
    if (tfm::file::equalsIgnoreCase(slug, "anidb")) {
        return ExternalProvider::AniDb;
    }
    if (tfm::file::equalsIgnoreCase(slug, "mal") ||
        tfm::file::equalsIgnoreCase(slug, "myanimelist")) {
        return ExternalProvider::Mal;
    }
    if (tfm::file::equalsIgnoreCase(slug, "mdblist")) {
        return ExternalProvider::MdbList;
    }
    if (tfm::file::equalsIgnoreCase(slug, "mpdb")) {
        return ExternalProvider::Mpdb;
    }
    if (tfm::file::equalsIgnoreCase(slug, "tvmaze")) {
        return ExternalProvider::TvMaze;
    }
    if (tfm::file::equalsIgnoreCase(slug, "anilist")) {
        return ExternalProvider::AniList;
    }
    if (tfm::file::equalsIgnoreCase(slug, "itunes")) {
        return ExternalProvider::Itunes;
    }
    if (tfm::file::equalsIgnoreCase(slug, "deezer")) {
        return ExternalProvider::Deezer;
    }
    return ExternalProvider::Custom;
}

std::string_view hdrFormatSlug(HdrFormat fmt) noexcept {
    switch (fmt) {
        case HdrFormat::Sdr:
            return "sdr";
        case HdrFormat::Hdr10:
            return "hdr10";
        case HdrFormat::Hdr10Plus:
            return "hdr10+";
        case HdrFormat::Hlg:
            return "hlg";
        case HdrFormat::DolbyVision:
            return "dv";
    }
    return "sdr";
}

HdrFormat parseHdrFormat(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "dv") ||
        tfm::file::equalsIgnoreCase(slug, "dolbyvision") ||
        tfm::file::equalsIgnoreCase(slug, "dolby vision")) {
        return HdrFormat::DolbyVision;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hdr10+") ||
        tfm::file::equalsIgnoreCase(slug, "hdr10plus")) {
        return HdrFormat::Hdr10Plus;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hdr10") ||
        tfm::file::equalsIgnoreCase(slug, "hdr")) {
        return HdrFormat::Hdr10;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hlg")) {
        return HdrFormat::Hlg;
    }
    return HdrFormat::Sdr;
}

} // namespace tfm::media
