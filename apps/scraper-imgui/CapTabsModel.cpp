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

} // namespace tfm::scraperui
