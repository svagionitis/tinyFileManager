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

std::string_view mediaSourceSlug(MediaSource src) noexcept {
    switch (src) {
        case MediaSource::Unknown:
            return "unknown";
        case MediaSource::BluRay:
            return "bluray";
        case MediaSource::UhdBluRay:
            return "uhd-bluray";
        case MediaSource::Dvd:
            return "dvd";
        case MediaSource::WebDl:
            return "web-dl";
        case MediaSource::WebRip:
            return "webrip";
        case MediaSource::Hdtv:
            return "hdtv";
        case MediaSource::Vhs:
            return "vhs";
        case MediaSource::LaserDisc:
            return "laserdisc";
        case MediaSource::Cam:
            return "cam";
        case MediaSource::DiscStub:
            return "disc-stub";
    }
    return "unknown";
}

MediaSource parseMediaSource(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "uhd-bluray") ||
        tfm::file::equalsIgnoreCase(slug, "uhd bluray") ||
        tfm::file::equalsIgnoreCase(slug, "4k bluray") ||
        tfm::file::equalsIgnoreCase(slug, "uhd")) {
        return MediaSource::UhdBluRay;
    }
    if (tfm::file::equalsIgnoreCase(slug, "bluray") ||
        tfm::file::equalsIgnoreCase(slug, "blu-ray") ||
        tfm::file::equalsIgnoreCase(slug, "bdrip") ||
        tfm::file::equalsIgnoreCase(slug, "bdremux")) {
        return MediaSource::BluRay;
    }
    if (tfm::file::equalsIgnoreCase(slug, "web-dl") ||
        tfm::file::equalsIgnoreCase(slug, "webdl")) {
        return MediaSource::WebDl;
    }
    if (tfm::file::equalsIgnoreCase(slug, "webrip") ||
        tfm::file::equalsIgnoreCase(slug, "web-rip")) {
        return MediaSource::WebRip;
    }
    if (tfm::file::equalsIgnoreCase(slug, "dvd") ||
        tfm::file::equalsIgnoreCase(slug, "dvdrip")) {
        return MediaSource::Dvd;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hdtv")) {
        return MediaSource::Hdtv;
    }
    if (tfm::file::equalsIgnoreCase(slug, "vhs")) {
        return MediaSource::Vhs;
    }
    if (tfm::file::equalsIgnoreCase(slug, "laserdisc")) {
        return MediaSource::LaserDisc;
    }
    if (tfm::file::equalsIgnoreCase(slug, "cam")) {
        return MediaSource::Cam;
    }
    if (tfm::file::equalsIgnoreCase(slug, "disc-stub") ||
        tfm::file::equalsIgnoreCase(slug, "disc") ||
        tfm::file::equalsIgnoreCase(slug, "offline")) {
        return MediaSource::DiscStub;
    }
    return MediaSource::Unknown;
}

std::string_view mediaEditionSlug(MediaEdition ed) noexcept {
    switch (ed) {
        case MediaEdition::None:
            return "";
        case MediaEdition::DirectorsCut:
            return "directors-cut";
        case MediaEdition::Extended:
            return "extended";
        case MediaEdition::Unrated:
            return "unrated";
        case MediaEdition::Theatrical:
            return "theatrical";
        case MediaEdition::Imax:
            return "imax";
        case MediaEdition::Remastered:
            return "remastered";
        case MediaEdition::SpecialEdition:
            return "special-edition";
        case MediaEdition::UltimateEdition:
            return "ultimate-edition";
        case MediaEdition::CollectorsEdition:
            return "collectors-edition";
        case MediaEdition::Custom:
            return "custom";
    }
    return "";
}

MediaEdition parseMediaEdition(std::string_view slug) noexcept {
    if (slug.empty() || tfm::file::equalsIgnoreCase(slug, "none")) {
        return MediaEdition::None;
    }
    if (tfm::file::equalsIgnoreCase(slug, "directors-cut") ||
        tfm::file::equalsIgnoreCase(slug, "director's cut") ||
        tfm::file::equalsIgnoreCase(slug, "directors cut")) {
        return MediaEdition::DirectorsCut;
    }
    if (tfm::file::equalsIgnoreCase(slug, "extended") ||
        tfm::file::equalsIgnoreCase(slug, "extended cut") ||
        tfm::file::equalsIgnoreCase(slug, "extended edition")) {
        return MediaEdition::Extended;
    }
    if (tfm::file::equalsIgnoreCase(slug, "unrated")) {
        return MediaEdition::Unrated;
    }
    if (tfm::file::equalsIgnoreCase(slug, "theatrical") ||
        tfm::file::equalsIgnoreCase(slug, "theatrical cut")) {
        return MediaEdition::Theatrical;
    }
    if (tfm::file::equalsIgnoreCase(slug, "imax")) {
        return MediaEdition::Imax;
    }
    if (tfm::file::equalsIgnoreCase(slug, "remastered")) {
        return MediaEdition::Remastered;
    }
    if (tfm::file::equalsIgnoreCase(slug, "special-edition") ||
        tfm::file::equalsIgnoreCase(slug, "special edition")) {
        return MediaEdition::SpecialEdition;
    }
    if (tfm::file::equalsIgnoreCase(slug, "ultimate-edition") ||
        tfm::file::equalsIgnoreCase(slug, "ultimate edition")) {
        return MediaEdition::UltimateEdition;
    }
    if (tfm::file::equalsIgnoreCase(slug, "collectors-edition") ||
        tfm::file::equalsIgnoreCase(slug, "collector's edition") ||
        tfm::file::equalsIgnoreCase(slug, "collectors edition")) {
        return MediaEdition::CollectorsEdition;
    }
    return MediaEdition::Custom;
}

bool isValidIsoDate(std::string_view text) noexcept {
    if (text.size() != 10U || text[4U] != '-' || text[7U] != '-') {
        return false;
    }
    auto parseDigits = [&](std::size_t off, std::size_t len, std::uint16_t& out) -> bool {
        std::uint16_t val{0U};
        for (std::size_t i{0U}; i < len; ++i) {
            const char ch{text[off + i]};
            if (!tfm::file::isAsciiDigit(ch)) {
                return false;
            }
            val = static_cast<std::uint16_t>(val * 10U + static_cast<std::uint16_t>(ch - '0'));
        }
        out = val;
        return true;
    };
    std::uint16_t year{0U};
    std::uint16_t month{0U};
    std::uint16_t day{0U};
    if (!parseDigits(0U, 4U, year) || !parseDigits(5U, 2U, month) || !parseDigits(8U, 2U, day)) {
        return false;
    }
    if ((year < ReleaseYear::kMinYear) || (year > ReleaseYear::kMaxYear)) {
        return false;
    }
    if ((month < 1U) || (month > 12U) || (day < 1U) || (day > 31U)) {
        return false;
    }
    return true;
}

} // namespace tfm::media
