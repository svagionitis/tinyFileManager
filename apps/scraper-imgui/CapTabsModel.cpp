/// @file CapTabsModel.cpp
/// @brief Implementation of headless capability-tab query builders, filters, and guards.
#include "CapTabsModel.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ScraperValueObjects.h"

namespace tfm::scraperui {

namespace {

std::string_view trimAscii(std::string_view s) noexcept {
    while (!s.empty() && ((s.front() == ' ') || (s.front() == '\t') || (s.front() == '\r') ||
                          (s.front() == '\n'))) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && ((s.back() == ' ') || (s.back() == '\t') || (s.back() == '\r') ||
                          (s.back() == '\n'))) {
        s.remove_suffix(1U);
    }
    return s;
}

bool parseOptionalYear(std::string_view raw,
                       std::optional<tfm::media::ReleaseYear>& out,
                       std::string& err) {
    out.reset();
    const std::string_view t{trimAscii(raw)};
    if (t.empty()) {
        return true;
    }
    if (t.size() != 4U) {
        err = "Year must be 4 digits";
        return false;
    }
    std::uint16_t val{0U};
    for (char ch : t) {
        if ((ch < '0') || (ch > '9')) {
            err = "Year must contain digits only";
            return false;
        }
        val = static_cast<std::uint16_t>((val * 10U) + static_cast<std::uint16_t>(ch - '0'));
    }
    const auto parsed{tfm::media::ReleaseYear::create(val)};
    if (!parsed.has_value()) {
        err = "Year out of supported range";
        return false;
    }
    out = parsed;
    return true;
}

bool startsWithIgnoreCase(std::string_view s, std::string_view prefix) noexcept {
    if (s.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i{0U}; i < prefix.size(); ++i) {
        unsigned char a{static_cast<unsigned char>(s[i])};
        unsigned char b{static_cast<unsigned char>(prefix[i])};
        if ((a >= 'A') && (a <= 'Z')) {
            a = static_cast<unsigned char>(a - 'A' + 'a');
        }
        if ((b >= 'A') && (b <= 'Z')) {
            b = static_cast<unsigned char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

bool eqIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    return (a.size() == b.size()) && startsWithIgnoreCase(a, b);
}

bool hasControlChar(std::string_view s) noexcept {
    for (char ch : s) {
        const unsigned char u{static_cast<unsigned char>(ch)};
        if ((u < 0x20U) || (u == 0x7FU)) {
            return true;
        }
    }
    return false;
}

} // namespace

bool buildScraperQuery(const MetaQueryInput& in,
                       tfm::scraper::ScraperQuery& out,
                       std::string& err) {
    err.clear();
    out = tfm::scraper::ScraperQuery{};
    out.mediaKind = in.mediaKind;
    out.title = std::string{trimAscii(in.title)};

    if (!parseOptionalYear(in.year, out.year, err)) {
        return false;
    }

    const std::string_view extTrim{trimAscii(in.externalId)};
    if (!extTrim.empty()) {
        if (hasControlChar(extTrim)) {
            err = "Invalid external ID";
            return false;
        }
        tfm::media::ExternalId ext{};
        ext.id = std::string{extTrim};
        ext.provider = tfm::media::ExternalProvider::Custom;
        out.externalId = ext;
    }

    const std::string_view langTrim{trimAscii(in.language)};
    if (!langTrim.empty()) {
        const auto lang{tfm::scraper::LanguageCode::create(langTrim)};
        if (!lang.has_value()) {
            err = "Language must be a 2-letter ISO-639-1 code";
            return false;
        }
        out.options.language = *lang;
    }

    const std::string_view ccTrim{trimAscii(in.certCountry)};
    if (!ccTrim.empty()) {
        out.options.certificationCountry = std::string{ccTrim};
    }

    if (out.title.empty() && !out.externalId.has_value()) {
        err = "Enter a title or external ID";
        return false;
    }
    return true;
}

bool buildSubtitleQuery(const SubQueryInput& in,
                        tfm::scraper::SubtitleQuery& out,
                        std::string& err) {
    err.clear();
    out = tfm::scraper::SubtitleQuery{};
    out.movieHash = std::string{trimAscii(in.movieHash)};
    out.movieByteSize = in.movieByteSize;
    out.title = std::string{trimAscii(in.title)};
    out.searchMode = in.searchMode;
    out.hiPolicy = in.hiPolicy;

    if (!parseOptionalYear(in.year, out.year, err)) {
        return false;
    }
    if ((in.season < 0) || (in.season > 65535) || (in.episode < 0) || (in.episode > 65535)) {
        err = "Season/episode out of range";
        return false;
    }
    out.seasonNumber = static_cast<std::uint16_t>(in.season);
    out.episodeNumber = static_cast<std::uint16_t>(in.episode);

    const std::string_view extTrim{trimAscii(in.externalId)};
    if (!extTrim.empty()) {
        if (hasControlChar(extTrim)) {
            err = "Invalid external ID";
            return false;
        }
        tfm::media::ExternalId ext{};
        ext.id = std::string{extTrim};
        ext.provider = tfm::media::ExternalProvider::Custom;
        out.externalId = ext;
    }

    out.languages.clear();
    std::string_view rest{in.languages};
    while (!rest.empty()) {
        const std::size_t comma{rest.find(',')};
        const std::string_view token{trimAscii(
            (comma == std::string_view::npos) ? rest : rest.substr(0U, comma))};
        if (!token.empty()) {
            const auto code{tfm::scraper::LanguageCode::create(token)};
            if (!code.has_value()) {
                err = "Invalid language code: " + std::string{token};
                return false;
            }
            out.languages.push_back(*code);
        }
        if (comma == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(comma + 1U);
    }
    if (out.languages.empty()) {
        out.languages.push_back(tfm::scraper::LanguageCode::english());
    }
    return true;
}

std::vector<tfm::scraper::ArtworkCandidate> filterArtwork(
    const std::vector<tfm::scraper::ArtworkCandidate>& items,
    const ArtworkFilter& filter) {
    const std::string_view langFilter{trimAscii(filter.language)};
    std::vector<tfm::scraper::ArtworkCandidate> result{};
    result.reserve(items.size());

    for (const tfm::scraper::ArtworkCandidate& item : items) {
        if (filter.filterByKind && (item.kind != filter.kind)) {
            continue;
        }
        if (filter.textlessOnly && !item.language.empty()) {
            continue;
        }
        if (!langFilter.empty() && !eqIgnoreCaseAscii(item.language, langFilter)) {
            continue;
        }
        if ((filter.minWidth > 0U) && (item.width > 0U) && (item.width < filter.minWidth)) {
            continue;
        }
        if ((filter.minHeight > 0U) && (item.height > 0U) && (item.height < filter.minHeight)) {
            continue;
        }
        result.push_back(item);
    }

    if (filter.preferTextless) {
        std::stable_sort(result.begin(),
                         result.end(),
                         [](const tfm::scraper::ArtworkCandidate& a,
                            const tfm::scraper::ArtworkCandidate& b) -> bool {
                             const bool aNone{a.language.empty()};
                             const bool bNone{b.language.empty()};
                             if (aNone != bNone) {
                                 return aNone;
                             }
                             return a.likes > b.likes;
                         });
    }
    return result;
}

std::string formatStrmContent(std::string_view url) {
    const std::string_view t{trimAscii(url)};
    if (t.empty() || hasControlChar(t)) {
        return {};
    }
    if (!startsWithIgnoreCase(t, "http://") && !startsWithIgnoreCase(t, "https://")) {
        return {};
    }
    std::string out{t};
    out.push_back('\n');
    return out;
}

bool isSafeOutputDir(std::string_view dir) noexcept {
    if (dir.empty()) {
        return false;
    }
    for (char ch : dir) {
        if (ch == '\0') {
            return false;
        }
    }
    // Reject any ".." path segment across both POSIX and Win32 separators.
    std::size_t pos{0U};
    while (pos < dir.size()) {
        while ((pos < dir.size()) && ((dir[pos] == '/') || (dir[pos] == '\\'))) {
            ++pos;
        }
        const std::size_t start{pos};
        while ((pos < dir.size()) && (dir[pos] != '/') && (dir[pos] != '\\')) {
            ++pos;
        }
        if (((pos - start) == 2U) && (dir[start] == '.') && (dir[start + 1U] == '.')) {
            return false;
        }
    }
    return true;
}

std::string_view artworkKindLabel(tfm::media::ArtworkKind kind) noexcept {
    switch (kind) {
        case tfm::media::ArtworkKind::Poster:
            return "Poster";
        case tfm::media::ArtworkKind::Fanart:
            return "Fanart";
        case tfm::media::ArtworkKind::Banner:
            return "Banner";
        case tfm::media::ArtworkKind::ClearLogo:
            return "ClearLogo";
        case tfm::media::ArtworkKind::Thumb:
            return "Thumb";
        case tfm::media::ArtworkKind::DiscArt:
            return "DiscArt";
        case tfm::media::ArtworkKind::ClearArt:
            return "ClearArt";
        case tfm::media::ArtworkKind::KeyArt:
            return "KeyArt";
        case tfm::media::ArtworkKind::CharacterArt:
            return "CharacterArt";
        case tfm::media::ArtworkKind::ExtraFanart:
            return "ExtraFanart";
        case tfm::media::ArtworkKind::ExtraThumbs:
            return "ExtraThumbs";
        case tfm::media::ArtworkKind::SeasonPoster:
            return "SeasonPoster";
        case tfm::media::ArtworkKind::SeasonFanart:
            return "SeasonFanart";
        case tfm::media::ArtworkKind::SeasonBanner:
            return "SeasonBanner";
        case tfm::media::ArtworkKind::SeasonThumb:
            return "SeasonThumb";
        default:
            return "Other";
    }
}

bool matchesActiveProv(const CapTaskPayload& payload,
                       std::string_view activeProviderId) noexcept {
    return !payload.providerId.empty() && (payload.providerId == activeProviderId);
}

std::string formatEpisodeGroups(const std::vector<tfm::media::EpisodeGroup>& groups) {
    if (groups.empty()) {
        return "No episode groups found.";
    }
    std::string out{};
    for (const tfm::media::EpisodeGroup& g : groups) {
        if (!out.empty()) {
            out.push_back('\n');
        }
        out.append(g.name.empty() ? "(unnamed)" : g.name);
        out.append(" [");
        out.append(tfm::media::EpisodeOrdering::orderSlug(g.order));
        out.append("] - ");
        out.append(std::to_string(g.entries.size()));
        out.append(" entries");
        if (g.truncated) {
            out.append(" (truncated)");
        }
    }
    return out;
}

std::string formatMovieSetResult(const tfm::scraper::MovieSetResult& res) {
    std::string out{"Collection: "};
    out.append(res.set.name.empty() ? "(unnamed)" : res.set.name);
    if (!res.set.overview.empty()) {
        out.append("\n");
        out.append(res.set.overview);
    }
    if (!res.movies.empty()) {
        out.append("\n\nMembers (" + std::to_string(res.movies.size()) + "):");
        for (const tfm::media::Movie& m : res.movies) {
            out.append("\n- ");
            out.append(m.title);
            if (m.year.has_value()) {
                out.append(" (" + std::to_string(static_cast<unsigned int>(m.year->value())) + ")");
            }
        }
    }
    return out;
}

std::string formatArtistDetail(const tfm::media::Artist& artist) {
    std::string out{"Artist: "};
    out.append(artist.name.empty() ? "(unnamed)" : artist.name);
    if (!artist.genres.empty()) {
        out.append("\nGenres: ");
        for (std::size_t i{0U}; i < artist.genres.size(); ++i) {
            if (i > 0U) {
                out.append(", ");
            }
            out.append(artist.genres[i]);
        }
    }
    if (!artist.biography.empty()) {
        out.append("\n\n");
        out.append(artist.biography);
    }
    return out;
}

std::string formatAlbumDetail(const tfm::media::Album& album) {
    std::string out{"Album: "};
    out.append(album.title.empty() ? "(unnamed)" : album.title);
    if (!album.artistName.empty()) {
        out.append(" - ");
        out.append(album.artistName);
    }
    if (album.year.has_value()) {
        out.append(" (" + std::to_string(static_cast<unsigned int>(album.year->value())) + ")");
    }
    if (!album.songs.empty()) {
        out.append("\n\nTracks (" + std::to_string(album.songs.size()) + "):");
        for (std::size_t i{0U}; i < album.songs.size(); ++i) {
            const tfm::media::Song& s{album.songs[i]};
            const unsigned int num{s.trackNumber.has_value()
                                       ? static_cast<unsigned int>(s.trackNumber->value())
                                       : static_cast<unsigned int>(i + 1U)};
            out.append("\n" + std::to_string(num) + ". " + s.title);
            if (s.durationSec > 0U) {
                out.append(" (" + std::to_string(s.durationSec) + " s)");
            }
        }
    }
    return out;
}

std::string formatSongDetail(const tfm::media::Song& song) {
    std::string out{"Song: "};
    out.append(song.title.empty() ? "(unnamed)" : song.title);
    if (!song.artistName.empty()) {
        out.append(" - ");
        out.append(song.artistName);
    }
    if (!song.albumTitle.empty()) {
        out.append("\nAlbum: ");
        out.append(song.albumTitle);
    }
    if (song.durationSec > 0U) {
        out.append("\nDuration: " + std::to_string(song.durationSec) + " s");
    }
    return out;
}

tfm::scraper::SubtitleEncoding mapSubEncodingIdx(int idx) noexcept {
    switch (idx) {
        case 1:
            return tfm::scraper::SubtitleEncoding::Utf8;
        case 2:
            return tfm::scraper::SubtitleEncoding::Utf16Le;
        case 3:
            return tfm::scraper::SubtitleEncoding::Windows1253;
        case 4:
            return tfm::scraper::SubtitleEncoding::Windows1251;
        case 5:
            return tfm::scraper::SubtitleEncoding::Windows1250;
        case 6:
            return tfm::scraper::SubtitleEncoding::Windows1256;
        case 7:
            return tfm::scraper::SubtitleEncoding::Windows1252;
        case 0:
        default:
            return tfm::scraper::SubtitleEncoding::Auto;
    }
}

tfm::scraper::ArtworkCollisionPolicy mapArtCollisionIdx(int idx) noexcept {
    if (idx == 1) {
        return tfm::scraper::ArtworkCollisionPolicy::Overwrite;
    }
    if (idx == 2) {
        return tfm::scraper::ArtworkCollisionPolicy::AppendIndex;
    }
    return tfm::scraper::ArtworkCollisionPolicy::SkipExisting;
}

tfm::scraper::SubtitleCollisionPolicy mapSubCollisionIdx(int idx) noexcept {
    if (idx == 1) {
        return tfm::scraper::SubtitleCollisionPolicy::Overwrite;
    }
    if (idx == 2) {
        return tfm::scraper::SubtitleCollisionPolicy::AppendIndex;
    }
    return tfm::scraper::SubtitleCollisionPolicy::SkipExisting;
}

tfm::scraper::RetryDisposition mapRetryError(tfm::scraper::ScraperError err) noexcept {
    switch (err) {
        case tfm::scraper::ScraperError::Ok:
            return tfm::scraper::RetryDisposition::Succeeded;
        case tfm::scraper::ScraperError::Canceled:
            return tfm::scraper::RetryDisposition::Canceled;
        case tfm::scraper::ScraperError::NotSupported:
            return tfm::scraper::RetryDisposition::PermanentFail;
        case tfm::scraper::ScraperError::NetworkError:
        case tfm::scraper::ScraperError::RateLimited:
        case tfm::scraper::ScraperError::Unauthorized:
        case tfm::scraper::ScraperError::NotFound:
        case tfm::scraper::ScraperError::ParseError:
        case tfm::scraper::ScraperError::InvalidConfig:
        default:
            return tfm::scraper::RetryDisposition::RetryableFail;
    }
}

std::string formatActorReport(const tfm::scraper::ActorCacheReport& rep) {
    std::string out{"Actors: downloaded=" + std::to_string(rep.downloaded) +
                    " skipped=" + std::to_string(rep.skippedExisting) +
                    " invalid=" + std::to_string(rep.skippedInvalid) +
                    " failed=" + std::to_string(rep.failed)};
    if (rep.canceled) {
        out.append(" (canceled)");
    }
    return out;
}

} // namespace tfm::scraperui
