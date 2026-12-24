/// @file MediaFilter.cpp
/// @brief Implementation of pure C++17 zero-heap MediaFilter engine and query DSL parser.
#include "MediaFilter.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileValueObjects.h"
#include "MediaBadgeFormatter.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

bool containsAsciiCI(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t i{0U}; i + needle.size() <= haystack.size(); ++i) {
        bool ok{true};
        for (std::size_t j{0U}; j < needle.size(); ++j) {
            if (tfm::file::toLowerAscii(haystack[i + j]) !=
                tfm::file::toLowerAscii(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

bool anyContainsAsciiCI(const std::vector<std::string>& items, std::string_view needle) noexcept {
    for (const std::string& item : items) {
        if (containsAsciiCI(item, needle)) {
            return true;
        }
    }
    return false;
}

bool lessAsciiCI(std::string_view a, std::string_view b) noexcept {
    const std::size_t n{(a.size() < b.size()) ? a.size() : b.size()};
    for (std::size_t i{0U}; i < n; ++i) {
        const char ca{tfm::file::toLowerAscii(a[i])};
        const char cb{tfm::file::toLowerAscii(b[i])};
        if (ca != cb) {
            return static_cast<unsigned char>(ca) < static_cast<unsigned char>(cb);
        }
    }
    return a.size() < b.size();
}

std::string_view trimAsciiView(std::string_view sv) noexcept {
    std::size_t lo{0U};
    while ((lo < sv.size()) && (sv[lo] == ' ' || sv[lo] == '\t' || sv[lo] == '\r' || sv[lo] == '\n')) {
        ++lo;
    }
    std::size_t hi{sv.size()};
    while ((hi > lo) &&
           (sv[hi - 1U] == ' ' || sv[hi - 1U] == '\t' || sv[hi - 1U] == '\r' || sv[hi - 1U] == '\n')) {
        --hi;
    }
    return sv.substr(lo, hi - lo);
}

void addUniqueFacet(std::vector<std::string>& dest, std::string_view raw) {
    if (dest.size() >= MediaFacetOptions::kMaxValuesPerFacet) {
        return;
    }
    const std::string_view trimmed{trimAsciiView(raw)};
    if (trimmed.empty()) {
        return;
    }
    for (const std::string& existing : dest) {
        if (tfm::file::equalsIgnoreCase(existing, trimmed)) {
            return;
        }
    }
    dest.emplace_back(trimmed);
}

void sortFacetList(std::vector<std::string>& list) {
    std::sort(list.begin(), list.end(),
              [](const std::string& a, const std::string& b) { return lessAsciiCI(a, b); });
}

bool matchTri(TriFilter filter, bool actual) noexcept {
    if (filter == TriFilter::OnlyYes) {
        return actual;
    }
    if (filter == TriFilter::OnlyNo) {
        return !actual;
    }
    return true;
}

bool matchResolution(ResolutionFilter filter, std::uint32_t w, std::uint32_t h) noexcept {
    if (filter == ResolutionFilter::Any) {
        return true;
    }
    const std::string_view label{MediaBadgeFormatter::resolutionLabel(w, h)};
    if (label.empty()) {
        return false;
    }
    switch (filter) {
        case ResolutionFilter::Any:
            return true;
        case ResolutionFilter::Uhd4K:
            return (label == "4K" || label == "8K");
        case ResolutionFilter::Qhd1440p:
            return (label == "1440p");
        case ResolutionFilter::Fhd1080p:
            return (label == "1080p");
        case ResolutionFilter::Hd720p:
            return (label == "720p");
        case ResolutionFilter::Sd:
            return (label == "576p" || label == "480p" || label == "SD");
    }
    return false;
}

bool matchHdr(HdrFilter filter, HdrFormat fmt) noexcept {
    switch (filter) {
        case HdrFilter::Any:
            return true;
        case HdrFilter::AnyHdr:
            return fmt != HdrFormat::Sdr;
        case HdrFilter::SdrOnly:
            return fmt == HdrFormat::Sdr;
        case HdrFilter::Hdr10:
            return (fmt == HdrFormat::Hdr10 || fmt == HdrFormat::Hdr10Plus);
        case HdrFilter::Hlg:
            return fmt == HdrFormat::Hlg;
        case HdrFilter::DolbyVision:
            return fmt == HdrFormat::DolbyVision;
    }
    return false;
}

bool parseU16(std::string_view sv, std::uint16_t& out) noexcept {
    if (sv.empty() || sv.size() > 5U) {
        return false;
    }
    std::uint32_t acc{0U};
    for (char ch : sv) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        acc = (acc * 10U) + static_cast<std::uint32_t>(ch - '0');
        if (acc > 65535U) {
            return false;
        }
    }
    out = static_cast<std::uint16_t>(acc);
    return true;
}

bool parseU64(std::string_view sv, std::uint64_t& out) noexcept {
    if (sv.empty() || sv.size() > 20U) {
        return false;
    }
    std::uint64_t acc{0U};
    constexpr std::uint64_t kMaxU64{std::numeric_limits<std::uint64_t>::max()};
    for (const char ch : sv) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        const std::uint64_t digit{static_cast<std::uint64_t>(ch - '0')};
        if (acc > ((kMaxU64 - digit) / 10U)) {
            return false;
        }
        acc = (acc * 10U) + digit;
    }
    out = acc;
    return true;
}

bool parseRatingVal(std::string_view sv, float& out) noexcept {
    if (sv.empty() || (sv.size() > 6U)) {
        return false;
    }
    std::uint32_t intPart{0U};
    std::uint32_t fracPart{0U};
    std::uint32_t fracScale{1U};
    bool inFrac{false};
    bool sawDigit{false};
    for (const char ch : sv) {
        if (ch == '.') {
            if (inFrac) {
                return false;
            }
            inFrac = true;
            continue;
        }
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        sawDigit = true;
        const std::uint32_t d{static_cast<std::uint32_t>(ch - '0')};
        if (!inFrac) {
            intPart = (intPart * 10U) + d;
            if (intPart > 100U) {
                return false;
            }
        } else if (fracScale < 1000U) {
            fracPart = (fracPart * 10U) + d;
            fracScale *= 10U;
        }
    }
    if (!sawDigit) {
        return false;
    }
    const float val{static_cast<float>(intPart) +
                    (static_cast<float>(fracPart) / static_cast<float>(fracScale))};
    if (val > 10.0F) {
        return false;
    }
    out = val;
    return true;
}

float primaryRating(const std::vector<RatingEntry>& ratings) noexcept {
    for (const RatingEntry& r : ratings) {
        if (r.isDefault && r.score.has_value()) {
            return r.score->value();
        }
    }
    for (const RatingEntry& r : ratings) {
        if (r.score.has_value()) {
            return r.score->value();
        }
    }
    return 0.0F;
}

bool matchRatingRange(float actual, float minR, float maxR) noexcept {
    if ((minR <= 0.0F) && (maxR <= 0.0F)) {
        return true;
    }
    if (actual <= 0.0F) {
        return false;
    }
    if ((minR > 0.0F) && (actual < minR)) {
        return false;
    }
    if ((maxR > 0.0F) && (actual > maxR)) {
        return false;
    }
    return true;
}

bool matchRuntimeRange(std::uint16_t actual, std::uint16_t minRt, std::uint16_t maxRt) noexcept {
    if ((minRt == 0U) && (maxRt == 0U)) {
        return true;
    }
    if (actual == 0U) {
        return false;
    }
    if ((minRt > 0U) && (actual < minRt)) {
        return false;
    }
    if ((maxRt > 0U) && (actual > maxRt)) {
        return false;
    }
    return true;
}

bool filesMatchLanguage(const std::vector<MediaFile>& files, std::string_view lang) noexcept {
    for (const MediaFile& mf : files) {
        for (const AudioStreamInfo& a : mf.tech.audioStreams) {
            if (containsAsciiCI(a.language, lang)) {
                return true;
            }
        }
        for (const SubtitleStreamInfo& sub : mf.tech.subtitleStreams) {
            if (containsAsciiCI(sub.language, lang)) {
                return true;
            }
        }
    }
    return false;
}

bool castMatchesPerson(const std::vector<Person>& cast, std::string_view needle) noexcept {
    for (const Person& p : cast) {
        if (containsAsciiCI(p.name, needle)) {
            return true;
        }
    }
    return false;
}

bool isZeroFloat(float v) noexcept {
    return (v >= -0.0001F) && (v <= 0.0001F);
}

void inspectMediaFiles(const std::vector<MediaFile>& files, MediaFacetSummary& s) noexcept {
    for (const MediaFile& mf : files) {
        if (mf.kind == tfm::file::MediaFileKind::Nfo) {
            s.hasNfo = true;
        } else if (mf.kind == tfm::file::MediaFileKind::Artwork) {
            s.hasArtwork = true;
        } else if (mf.kind == tfm::file::MediaFileKind::Subtitle) {
            s.hasSubtitles = true;
        } else if (mf.kind == tfm::file::MediaFileKind::Trailer) {
            s.hasTrailer = true;
        }
        if (!mf.tech.subtitleStreams.empty()) {
            s.hasSubtitles = true;
        }
        if (s.width == 0U && mf.tech.width > 0U) {
            s.width = mf.tech.width;
            s.height = mf.tech.height;
        }
        if (s.hdrFormat == HdrFormat::Sdr && mf.tech.hdrFormat != HdrFormat::Sdr) {
            s.hdrFormat = mf.tech.hdrFormat;
        }
        if (s.videoCodec.empty() && !mf.tech.videoCodec.empty()) {
            s.videoCodec = mf.tech.videoCodec;
        }
        if (s.audioCodec.empty()) {
            if (!mf.tech.audioStreams.empty()) {
                s.audioCodec = mf.tech.audioStreams.front().codec;
                s.hasAtmos = mf.tech.audioStreams.front().hasAtmos;
            } else if (!mf.tech.audioCodec.empty()) {
                s.audioCodec = mf.tech.audioCodec;
            }
        }
    }
}

} // namespace

bool MediaFilterCriteria::isDefault() const noexcept {
    return textQuery.empty() &&
           watched == TriFilter::Any &&
           hasNfo == TriFilter::Any &&
           hasArtwork == TriFilter::Any &&
           hasSubtitles == TriFilter::Any &&
           isDuplicate == TriFilter::Any &&
           minYear == 0U &&
           maxYear == 0U &&
           resolution == ResolutionFilter::Any &&
           hdr == HdrFilter::Any &&
           videoCodec.empty() &&
           audioCodec.empty() &&
           isLocked == TriFilter::Any &&
           is3D == TriFilter::Any &&
           isOffline == TriFilter::Any &&
           certification.empty() &&
           studio.empty() &&
           mediaSource == MediaSource::Unknown &&
           edition == MediaEdition::None &&
           genre.empty() &&
           tag.empty() &&
           dataSourceId == 0U &&
           hasTrailer == TriFilter::Any &&
           hasMovieSet == TriFilter::Any &&
           movieSet.empty() &&
           excludeGenre.empty() &&
           excludeTag.empty() &&
           isZeroFloat(minRating) &&
           isZeroFloat(maxRating) &&
           minRuntime == 0U &&
           maxRuntime == 0U &&
           person.empty() &&
           language.empty() &&
           country.empty();
}

bool MediaFilter::parseResFilter(std::string_view slug, ResolutionFilter& outFilter) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "any") || tfm::file::equalsIgnoreCase(slug, "all")) {
        outFilter = ResolutionFilter::Any;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "4k") || tfm::file::equalsIgnoreCase(slug, "2160p") ||
        tfm::file::equalsIgnoreCase(slug, "uhd")) {
        outFilter = ResolutionFilter::Uhd4K;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "1440p") || tfm::file::equalsIgnoreCase(slug, "qhd")) {
        outFilter = ResolutionFilter::Qhd1440p;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "1080p") || tfm::file::equalsIgnoreCase(slug, "fhd")) {
        outFilter = ResolutionFilter::Fhd1080p;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "720p") || tfm::file::equalsIgnoreCase(slug, "hd")) {
        outFilter = ResolutionFilter::Hd720p;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "sd") || tfm::file::equalsIgnoreCase(slug, "480p") ||
        tfm::file::equalsIgnoreCase(slug, "576p")) {
        outFilter = ResolutionFilter::Sd;
        return true;
    }
    return false;
}

bool MediaFilter::parseHdrFilter(std::string_view slug, HdrFilter& outFilter) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "any") || tfm::file::equalsIgnoreCase(slug, "all")) {
        outFilter = HdrFilter::Any;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hdr")) {
        outFilter = HdrFilter::AnyHdr;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "sdr")) {
        outFilter = HdrFilter::SdrOnly;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hdr10") || tfm::file::equalsIgnoreCase(slug, "hdr10+")) {
        outFilter = HdrFilter::Hdr10;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "hlg")) {
        outFilter = HdrFilter::Hlg;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "dv") || tfm::file::equalsIgnoreCase(slug, "dolbyvision")) {
        outFilter = HdrFilter::DolbyVision;
        return true;
    }
    return false;
}

MediaFacetSummary MediaFilter::summarizeMovie(const Movie& movie, bool isDuplicate) noexcept {
    MediaFacetSummary s{};
    s.isDuplicate = isDuplicate;
    s.hasArtwork = !movie.artwork.empty();
    s.hasTrailer = !movie.trailerUrl.empty();
    inspectMediaFiles(movie.files, s);
    return s;
}

MediaFacetSummary MediaFilter::summarizeShow(const TvShow& show, bool isDuplicate) noexcept {
    MediaFacetSummary s{};
    s.isDuplicate = isDuplicate;
    s.hasArtwork = !show.artwork.empty();
    s.hasTrailer = !show.trailerUrl.empty();
    for (const Season& season : show.seasons) {
        if (!season.artwork.empty()) {
            s.hasArtwork = true;
        }
        for (const Episode& ep : season.episodes) {
            inspectMediaFiles(ep.files, s);
        }
    }
    return s;
}

bool MediaFilter::matchesSummary(const MediaFacetSummary& summary,
                                 std::string_view title,
                                 std::string_view originalTitle,
                                 std::uint16_t year,
                                 bool watched,
                                 const MediaFilterCriteria& criteria) noexcept {
    if (!criteria.textQuery.empty()) {
        const bool hitTitle{containsAsciiCI(title, criteria.textQuery)};
        const bool hitOrig{containsAsciiCI(originalTitle, criteria.textQuery)};
        if (!hitTitle && !hitOrig) {
            return false;
        }
    }
    if (!matchTri(criteria.watched, watched)) {
        return false;
    }
    if (!matchTri(criteria.hasNfo, summary.hasNfo)) {
        return false;
    }
    if (!matchTri(criteria.hasArtwork, summary.hasArtwork)) {
        return false;
    }
    if (!matchTri(criteria.hasSubtitles, summary.hasSubtitles)) {
        return false;
    }
    if (!matchTri(criteria.hasTrailer, summary.hasTrailer)) {
        return false;
    }
    if (!matchTri(criteria.isDuplicate, summary.isDuplicate)) {
        return false;
    }
    if (criteria.minYear > 0U || criteria.maxYear > 0U) {
        if (year == 0U) {
            return false;
        }
        if (criteria.minYear > 0U && year < criteria.minYear) {
            return false;
        }
        if (criteria.maxYear > 0U && year > criteria.maxYear) {
            return false;
        }
    }
    if (!matchResolution(criteria.resolution, summary.width, summary.height)) {
        return false;
    }
    if (!matchHdr(criteria.hdr, summary.hdrFormat)) {
        return false;
    }
    if (!criteria.videoCodec.empty()) {
        const std::string_view actualNorm{MediaBadgeFormatter::videoCodecLabel(summary.videoCodec)};
        const std::string_view wantNorm{MediaBadgeFormatter::videoCodecLabel(criteria.videoCodec)};
        const std::string_view actualCmp{actualNorm.empty() ? summary.videoCodec : actualNorm};
        const std::string_view wantCmp{wantNorm.empty() ? std::string_view{criteria.videoCodec} : wantNorm};
        if (actualCmp.empty() || !tfm::file::equalsIgnoreCase(actualCmp, wantCmp)) {
            return false;
        }
    }
    if (!criteria.audioCodec.empty()) {
        const std::string_view actualNorm{
            MediaBadgeFormatter::audioCodecLabel(summary.audioCodec, summary.hasAtmos)};
        const std::string_view wantNorm{
            MediaBadgeFormatter::audioCodecLabel(criteria.audioCodec, false)};
        const std::string_view actualCmp{actualNorm.empty() ? summary.audioCodec : actualNorm};
        const std::string_view wantCmp{wantNorm.empty() ? std::string_view{criteria.audioCodec} : wantNorm};
        if (actualCmp.empty() || !tfm::file::equalsIgnoreCase(actualCmp, wantCmp)) {
            return false;
        }
    }
    return true;
}

bool MediaFilter::matchesMovie(const Movie& movie,
                               const MediaFilterCriteria& criteria,
                               bool isDuplicate) noexcept {
    if (criteria.isDefault()) {
        return true;
    }
    const MediaFacetSummary s{summarizeMovie(movie, isDuplicate)};
    const std::uint16_t yr{movie.year.has_value() ? movie.year->value() : static_cast<std::uint16_t>(0U)};
    if (!matchesSummary(s, movie.title, movie.originalTitle, yr, movie.watched, criteria)) {
        return false;
    }
    if (!matchTri(criteria.isLocked, movie.lockData)) {
        return false;
    }
    if (!matchTri(criteria.is3D, movie.is3D)) {
        return false;
    }
    if (!matchTri(criteria.isOffline, movie.isOffline)) {
        return false;
    }
    if (!criteria.certification.empty() && !containsAsciiCI(movie.certification, criteria.certification)) {
        return false;
    }
    if (!criteria.studio.empty() && !anyContainsAsciiCI(movie.studios, criteria.studio)) {
        return false;
    }
    if (!criteria.genre.empty() && !anyContainsAsciiCI(movie.genres, criteria.genre)) {
        return false;
    }
    if (!criteria.tag.empty() && !anyContainsAsciiCI(movie.tags, criteria.tag)) {
        return false;
    }
    if ((criteria.dataSourceId != 0U) && (movie.sourceId.value() != criteria.dataSourceId)) {
        return false;
    }
    if ((criteria.mediaSource != MediaSource::Unknown) && (movie.mediaSource != criteria.mediaSource)) {
        return false;
    }
    if ((criteria.edition != MediaEdition::None) && (movie.edition != criteria.edition)) {
        return false;
    }
    const bool inSet{!movie.setName.empty() || movie.setId.isValid()};
    if (!matchTri(criteria.hasMovieSet, inSet)) {
        return false;
    }
    if (!criteria.movieSet.empty() && !containsAsciiCI(movie.setName, criteria.movieSet)) {
        return false;
    }
    if (!criteria.excludeGenre.empty() && anyContainsAsciiCI(movie.genres, criteria.excludeGenre)) {
        return false;
    }
    if (!criteria.excludeTag.empty() && anyContainsAsciiCI(movie.tags, criteria.excludeTag)) {
        return false;
    }
    if (!matchRatingRange(primaryRating(movie.ratings), criteria.minRating, criteria.maxRating)) {
        return false;
    }
    const std::uint16_t rt{movie.runtime.has_value()
                               ? static_cast<std::uint16_t>(movie.runtime->value())
                               : static_cast<std::uint16_t>(0U)};
    if (!matchRuntimeRange(rt, criteria.minRuntime, criteria.maxRuntime)) {
        return false;
    }
    if (!criteria.person.empty()) {
        const bool hit{castMatchesPerson(movie.cast, criteria.person) ||
                       anyContainsAsciiCI(movie.directors, criteria.person) ||
                       anyContainsAsciiCI(movie.writers, criteria.person)};
        if (!hit) {
            return false;
        }
    }
    if (!criteria.language.empty()) {
        const bool hit{anyContainsAsciiCI(movie.spokenLanguages, criteria.language) ||
                       filesMatchLanguage(movie.files, criteria.language)};
        if (!hit) {
            return false;
        }
    }
    if (!criteria.country.empty() && !anyContainsAsciiCI(movie.countries, criteria.country)) {
        return false;
    }
    return true;
}

bool MediaFilter::matchesShow(const TvShow& show,
                              const MediaFilterCriteria& criteria,
                              bool isDuplicate) noexcept {
    if (criteria.isDefault()) {
        return true;
    }
    const MediaFacetSummary s{summarizeShow(show, isDuplicate)};
    const std::uint16_t yr{show.year.has_value() ? show.year->value() : static_cast<std::uint16_t>(0U)};
    bool allWatched{true};
    bool hasEpisodes{false};
    for (const Season& season : show.seasons) {
        for (const Episode& ep : season.episodes) {
            hasEpisodes = true;
            if (!ep.watched) {
                allWatched = false;
            }
        }
    }
    const bool showWatched{hasEpisodes && allWatched};
    if (!matchesSummary(s, show.title, show.originalTitle, yr, showWatched, criteria)) {
        return false;
    }
    if (!matchTri(criteria.isLocked, show.lockData)) {
        return false;
    }
    if (!criteria.certification.empty() && !containsAsciiCI(show.certification, criteria.certification)) {
        return false;
    }
    if (!criteria.studio.empty() && !anyContainsAsciiCI(show.studios, criteria.studio)) {
        return false;
    }
    if (!criteria.genre.empty() && !anyContainsAsciiCI(show.genres, criteria.genre)) {
        return false;
    }
    if (!criteria.tag.empty() && !anyContainsAsciiCI(show.tags, criteria.tag)) {
        return false;
    }
    if ((criteria.dataSourceId != 0U) && (show.sourceId.value() != criteria.dataSourceId)) {
        return false;
    }
    if (criteria.mediaSource != MediaSource::Unknown) {
        bool hitSource{false};
        for (const Season& season : show.seasons) {
            for (const Episode& ep : season.episodes) {
                if (ep.mediaSource == criteria.mediaSource) {
                    hitSource = true;
                    break;
                }
            }
            if (hitSource) {
                break;
            }
        }
        if (!hitSource) {
            return false;
        }
    }
    if (!criteria.excludeGenre.empty() && anyContainsAsciiCI(show.genres, criteria.excludeGenre)) {
        return false;
    }
    if (!criteria.excludeTag.empty() && anyContainsAsciiCI(show.tags, criteria.excludeTag)) {
        return false;
    }
    if (!matchRatingRange(primaryRating(show.ratings), criteria.minRating, criteria.maxRating)) {
        return false;
    }
    if (!criteria.person.empty() && !castMatchesPerson(show.cast, criteria.person)) {
        return false;
    }
    if (!criteria.language.empty()) {
        bool hitLang{anyContainsAsciiCI(show.spokenLanguages, criteria.language)};
        if (!hitLang) {
            for (const Season& season : show.seasons) {
                for (const Episode& ep : season.episodes) {
                    if (filesMatchLanguage(ep.files, criteria.language)) {
                        hitLang = true;
                        break;
                    }
                }
                if (hitLang) {
                    break;
                }
            }
        }
        if (!hitLang) {
            return false;
        }
    }
    if (!criteria.country.empty() && !anyContainsAsciiCI(show.countries, criteria.country)) {
        return false;
    }
    return true;
}

bool MediaFilter::matchesSong(const Song& song,
                              const MediaFilterCriteria& criteria,
                              bool isDuplicate) noexcept {
    if (criteria.isDefault()) {
        return true;
    }
    if (!criteria.textQuery.empty()) {
        const bool hit{containsAsciiCI(song.title, criteria.textQuery) ||
                       containsAsciiCI(song.artistName, criteria.textQuery) ||
                       containsAsciiCI(song.albumTitle, criteria.textQuery)};
        if (!hit) {
            return false;
        }
    }
    if (!matchTri(criteria.watched, song.playCount > 0U)) {
        return false;
    }
    if (!matchTri(criteria.isDuplicate, isDuplicate)) {
        return false;
    }
    const std::uint16_t yr{song.year.has_value() ? song.year->value() : static_cast<std::uint16_t>(0U)};
    if ((criteria.minYear > 0U) || (criteria.maxYear > 0U)) {
        if (yr == 0U) {
            return false;
        }
        if ((criteria.minYear > 0U) && (yr < criteria.minYear)) {
            return false;
        }
        if ((criteria.maxYear > 0U) && (yr > criteria.maxYear)) {
            return false;
        }
    }
    if (!criteria.genre.empty() && !anyContainsAsciiCI(song.genres, criteria.genre)) {
        return false;
    }
    if (!criteria.excludeGenre.empty() && anyContainsAsciiCI(song.genres, criteria.excludeGenre)) {
        return false;
    }
    if (!criteria.tag.empty() && !anyContainsAsciiCI(song.tags, criteria.tag)) {
        return false;
    }
    if (!criteria.excludeTag.empty() && anyContainsAsciiCI(song.tags, criteria.excludeTag)) {
        return false;
    }
    if ((criteria.dataSourceId != 0U) && (song.sourceId.value() != criteria.dataSourceId)) {
        return false;
    }
    if (!criteria.audioCodec.empty() &&
        !containsAsciiCI(song.file.tech.audioCodec, criteria.audioCodec)) {
        return false;
    }
    const float ratingVal{song.rating.has_value() ? song.rating->value() : 0.0F};
    if (!matchRatingRange(ratingVal, criteria.minRating, criteria.maxRating)) {
        return false;
    }
    if (!criteria.person.empty() && !containsAsciiCI(song.artistName, criteria.person)) {
        return false;
    }
    return true;
}

bool MediaFilter::isSongDuplicate(const Song& song,
                                  const std::set<std::string>& dupPaths) noexcept {
    if (dupPaths.empty() || song.file.relativePath.empty()) {
        return false;
    }
    return dupPaths.find(song.file.relativePath) != dupPaths.end();
}

bool MediaFilter::isMovieDuplicate(const Movie& movie,
                                   const std::set<std::string>& dupPaths) noexcept {
    if (dupPaths.empty()) {
        return false;
    }
    for (const MediaFile& mf : movie.files) {
        if (dupPaths.find(mf.relativePath) != dupPaths.end()) {
            return true;
        }
    }
    return false;
}

bool MediaFilter::isShowDuplicate(const TvShow& show,
                                  const std::set<std::string>& dupPaths) noexcept {
    if (dupPaths.empty()) {
        return false;
    }
    for (const Season& season : show.seasons) {
        for (const Episode& ep : season.episodes) {
            for (const MediaFile& mf : ep.files) {
                if (dupPaths.find(mf.relativePath) != dupPaths.end()) {
                    return true;
                }
            }
        }
    }
    return false;
}

void MediaFilter::parseQueryExpr(std::string_view expr, MediaFilterCriteria& outCriteria) {
    outCriteria = MediaFilterCriteria{};
    std::size_t pos{0U};
    while (pos < expr.size()) {
        while (pos < expr.size() && (expr[pos] == ' ' || expr[pos] == '\t')) {
            ++pos;
        }
        if (pos >= expr.size()) {
            break;
        }
        std::size_t end{pos};
        bool inQuotes{false};
        while (end < expr.size()) {
            const char ch{expr[end]};
            if (ch == '"') {
                inQuotes = !inQuotes;
            } else if (!inQuotes && (ch == ' ' || ch == '\t')) {
                break;
            }
            ++end;
        }
        const std::string_view tok{expr.substr(pos, end - pos)};
        pos = end;

        const std::size_t colon{tok.find(':')};
        bool consumed{false};
        if (colon != std::string_view::npos && colon > 0U && (colon + 1U) < tok.size()) {
            const std::string_view key{tok.substr(0U, colon)};
            std::string_view val{tok.substr(colon + 1U)};
            if (!val.empty() && val.front() == '"') {
                val.remove_prefix(1U);
                if (!val.empty() && val.back() == '"') {
                    val.remove_suffix(1U);
                }
            }

            if (val.empty()) {
                consumed = false;
            } else if (tfm::file::equalsIgnoreCase(key, "missing") || tfm::file::equalsIgnoreCase(key, "has")) {
                const TriFilter tf{tfm::file::equalsIgnoreCase(key, "missing")
                                       ? TriFilter::OnlyNo
                                       : TriFilter::OnlyYes};
                if (tfm::file::equalsIgnoreCase(val, "nfo")) {
                    outCriteria.hasNfo = tf;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "art") ||
                           tfm::file::equalsIgnoreCase(val, "artwork")) {
                    outCriteria.hasArtwork = tf;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "sub") ||
                           tfm::file::equalsIgnoreCase(val, "subs") ||
                           tfm::file::equalsIgnoreCase(val, "subtitles")) {
                    outCriteria.hasSubtitles = tf;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "trailer")) {
                    outCriteria.hasTrailer = tf;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "set") ||
                           tfm::file::equalsIgnoreCase(val, "movieset")) {
                    outCriteria.hasMovieSet = tf;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "watched")) {
                if (tfm::file::equalsIgnoreCase(val, "yes") || tfm::file::equalsIgnoreCase(val, "true")) {
                    outCriteria.watched = TriFilter::OnlyYes;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "no") || tfm::file::equalsIgnoreCase(val, "false")) {
                    outCriteria.watched = TriFilter::OnlyNo;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "dup") || tfm::file::equalsIgnoreCase(key, "duplicates")) {
                if (tfm::file::equalsIgnoreCase(val, "yes") || tfm::file::equalsIgnoreCase(val, "true")) {
                    outCriteria.isDuplicate = TriFilter::OnlyYes;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "no") || tfm::file::equalsIgnoreCase(val, "false")) {
                    outCriteria.isDuplicate = TriFilter::OnlyNo;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "res") || tfm::file::equalsIgnoreCase(key, "resolution")) {
                consumed = parseResFilter(val, outCriteria.resolution);
            } else if (tfm::file::equalsIgnoreCase(key, "hdr")) {
                consumed = parseHdrFilter(val, outCriteria.hdr);
            } else if (tfm::file::equalsIgnoreCase(key, "codec")) {
                outCriteria.videoCodec = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "audio")) {
                outCriteria.audioCodec = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "locked")) {
                if (tfm::file::equalsIgnoreCase(val, "yes") || tfm::file::equalsIgnoreCase(val, "true")) {
                    outCriteria.isLocked = TriFilter::OnlyYes;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "no") || tfm::file::equalsIgnoreCase(val, "false")) {
                    outCriteria.isLocked = TriFilter::OnlyNo;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "3d")) {
                if (tfm::file::equalsIgnoreCase(val, "yes") || tfm::file::equalsIgnoreCase(val, "true")) {
                    outCriteria.is3D = TriFilter::OnlyYes;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "no") || tfm::file::equalsIgnoreCase(val, "false")) {
                    outCriteria.is3D = TriFilter::OnlyNo;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "offline")) {
                if (tfm::file::equalsIgnoreCase(val, "yes") || tfm::file::equalsIgnoreCase(val, "true")) {
                    outCriteria.isOffline = TriFilter::OnlyYes;
                    consumed = true;
                } else if (tfm::file::equalsIgnoreCase(val, "no") || tfm::file::equalsIgnoreCase(val, "false")) {
                    outCriteria.isOffline = TriFilter::OnlyNo;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "cert") ||
                       tfm::file::equalsIgnoreCase(key, "certification")) {
                outCriteria.certification = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "studio")) {
                outCriteria.studio = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "genre")) {
                outCriteria.genre = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "!genre")) {
                outCriteria.excludeGenre = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "tag")) {
                outCriteria.tag = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "!tag")) {
                outCriteria.excludeTag = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "person") ||
                       tfm::file::equalsIgnoreCase(key, "cast") ||
                       tfm::file::equalsIgnoreCase(key, "director") ||
                       tfm::file::equalsIgnoreCase(key, "artist")) {
                outCriteria.person = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "lang") ||
                       tfm::file::equalsIgnoreCase(key, "language")) {
                outCriteria.language = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "country")) {
                outCriteria.country = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "rating")) {
                const std::size_t dots{val.find("..")};
                if (dots == std::string_view::npos) {
                    float r{0.0F};
                    if (parseRatingVal(val, r)) {
                        outCriteria.minRating = r;
                        consumed = true;
                    }
                } else {
                    const std::string_view loStr{val.substr(0U, dots)};
                    const std::string_view hiStr{val.substr(dots + 2U)};
                    float lo{0.0F};
                    float hi{0.0F};
                    const bool loOk{loStr.empty() || parseRatingVal(loStr, lo)};
                    const bool hiOk{hiStr.empty() || parseRatingVal(hiStr, hi)};
                    if (loOk && hiOk && (!loStr.empty() || !hiStr.empty())) {
                        outCriteria.minRating = lo;
                        outCriteria.maxRating = hi;
                        consumed = true;
                    }
                }
            } else if (tfm::file::equalsIgnoreCase(key, "runtime")) {
                const std::size_t dots{val.find("..")};
                if (dots == std::string_view::npos) {
                    std::uint16_t rt{0U};
                    if (parseU16(val, rt)) {
                        outCriteria.minRuntime = rt;
                        consumed = true;
                    }
                } else {
                    const std::string_view loStr{val.substr(0U, dots)};
                    const std::string_view hiStr{val.substr(dots + 2U)};
                    std::uint16_t lo{0U};
                    std::uint16_t hi{0U};
                    const bool loOk{loStr.empty() || parseU16(loStr, lo)};
                    const bool hiOk{hiStr.empty() || parseU16(hiStr, hi)};
                    if (loOk && hiOk && (!loStr.empty() || !hiStr.empty())) {
                        outCriteria.minRuntime = lo;
                        outCriteria.maxRuntime = hi;
                        consumed = true;
                    }
                }
            } else if (tfm::file::equalsIgnoreCase(key, "set") ||
                       tfm::file::equalsIgnoreCase(key, "movieset")) {
                outCriteria.movieSet = std::string{val};
                consumed = true;
            } else if (tfm::file::equalsIgnoreCase(key, "datasource") ||
                       tfm::file::equalsIgnoreCase(key, "ds")) {
                std::uint64_t dsId{0U};
                if (parseU64(val, dsId) && dsId > 0U) {
                    outCriteria.dataSourceId = dsId;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "source")) {
                const MediaSource parsedSrc{parseMediaSource(val)};
                if (parsedSrc != MediaSource::Unknown) {
                    outCriteria.mediaSource = parsedSrc;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "edition")) {
                const MediaEdition parsedEd{parseMediaEdition(val)};
                if (parsedEd != MediaEdition::None) {
                    outCriteria.edition = parsedEd;
                    consumed = true;
                }
            } else if (tfm::file::equalsIgnoreCase(key, "year")) {
                const std::size_t dots{val.find("..")};
                if (dots == std::string_view::npos) {
                    std::uint16_t yr{0U};
                    if (parseU16(val, yr)) {
                        outCriteria.minYear = yr;
                        outCriteria.maxYear = yr;
                        consumed = true;
                    }
                } else {
                    const std::string_view loStr{val.substr(0U, dots)};
                    const std::string_view hiStr{val.substr(dots + 2U)};
                    std::uint16_t lo{0U};
                    std::uint16_t hi{0U};
                    const bool loOk{loStr.empty() || parseU16(loStr, lo)};
                    const bool hiOk{hiStr.empty() || parseU16(hiStr, hi)};
                    if (loOk && hiOk && (!loStr.empty() || !hiStr.empty())) {
                        outCriteria.minYear = lo;
                        outCriteria.maxYear = hi;
                        consumed = true;
                    }
                }
            }
        }

        if (!consumed) {
            if (!outCriteria.textQuery.empty()) {
                outCriteria.textQuery.push_back(' ');
            }
            outCriteria.textQuery.append(tok);
        }
    }
}

FacetCounts MediaFilter::computeMovieCounts(const std::vector<Movie>& movies,
                                            const std::set<std::string>& dupPaths) {
    FacetCounts c{};
    c.total = movies.size();
    for (const Movie& m : movies) {
        const bool dup{isMovieDuplicate(m, dupPaths)};
        const MediaFacetSummary s{summarizeMovie(m, dup)};
        if (!s.hasNfo) {
            ++c.missingNfo;
        }
        if (!s.hasArtwork) {
            ++c.missingArtwork;
        }
        if (!s.hasSubtitles) {
            ++c.missingSubtitles;
        }
        if (!s.hasTrailer) {
            ++c.missingTrailer;
        }
        if (!m.setName.empty() || m.setId.isValid()) {
            ++c.inMovieSet;
        }
        if (!m.watched) {
            ++c.unwatched;
        }
        if (matchResolution(ResolutionFilter::Uhd4K, s.width, s.height)) {
            ++c.uhd4k;
        }
        if (matchResolution(ResolutionFilter::Fhd1080p, s.width, s.height)) {
            ++c.fhd1080p;
        }
        if (dup) {
            ++c.duplicates;
        }
    }
    return c;
}

MediaFacetOptions MediaFilter::collectMovieFacets(const std::vector<Movie>& movies) {
    MediaFacetOptions opts{};
    for (const Movie& m : movies) {
        for (const std::string& g : m.genres) {
            addUniqueFacet(opts.genres, g);
        }
        for (const std::string& t : m.tags) {
            addUniqueFacet(opts.tags, t);
        }
        addUniqueFacet(opts.certifications, m.certification);
        for (const std::string& st : m.studios) {
            addUniqueFacet(opts.studios, st);
        }
        addUniqueFacet(opts.movieSets, m.setName);
    }
    sortFacetList(opts.genres);
    sortFacetList(opts.tags);
    sortFacetList(opts.certifications);
    sortFacetList(opts.studios);
    sortFacetList(opts.movieSets);
    return opts;
}

MediaFacetOptions MediaFilter::collectShowFacets(const std::vector<TvShow>& shows) {
    MediaFacetOptions opts{};
    for (const TvShow& s : shows) {
        for (const std::string& g : s.genres) {
            addUniqueFacet(opts.genres, g);
        }
        for (const std::string& t : s.tags) {
            addUniqueFacet(opts.tags, t);
        }
        addUniqueFacet(opts.certifications, s.certification);
        for (const std::string& st : s.studios) {
            addUniqueFacet(opts.studios, st);
        }
    }
    sortFacetList(opts.genres);
    sortFacetList(opts.tags);
    sortFacetList(opts.certifications);
    sortFacetList(opts.studios);
    return opts;
}

MediaFacetOptions MediaFilter::collectSongFacets(const std::vector<Song>& songs) {
    MediaFacetOptions opts{};
    for (const Song& s : songs) {
        for (const std::string& g : s.genres) {
            addUniqueFacet(opts.genres, g);
        }
        for (const std::string& t : s.tags) {
            addUniqueFacet(opts.tags, t);
        }
        addUniqueFacet(opts.studios, s.artistName);
        addUniqueFacet(opts.movieSets, s.albumTitle);
    }
    sortFacetList(opts.genres);
    sortFacetList(opts.tags);
    sortFacetList(opts.studios);
    sortFacetList(opts.movieSets);
    return opts;
}

} // namespace tfm::media
