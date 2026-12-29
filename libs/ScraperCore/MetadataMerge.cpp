/// @file MetadataMerge.cpp
/// @brief Implementation of selective metadata merging and diff building.
#include "MetadataMerge.h"

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::scraper {
namespace {

constexpr std::size_t kMaxSummaryLen{96U};

[[nodiscard]] std::string clipSummary(std::string_view text) {
    std::string out{};
    out.reserve(text.size() < kMaxSummaryLen ? text.size() : kMaxSummaryLen + 3U);
    for (const char ch : text) {
        if (ch == '\r' || ch == '\n' || ch == '\t') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
        if (out.size() >= kMaxSummaryLen) {
            out.append("...");
            break;
        }
    }
    return out;
}

[[nodiscard]] std::string joinStrings(const std::vector<std::string>& items) {
    std::string out{};
    for (std::size_t i{0U}; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(items[i]);
        if (out.size() >= kMaxSummaryLen) {
            return clipSummary(out);
        }
    }
    return out;
}

[[nodiscard]] std::string joinExternalIds(const std::vector<tfm::media::ExternalId>& ids) {
    std::string out{};
    for (std::size_t i{0U}; i < ids.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(tfm::media::providerSlug(ids[i].provider));
        out.push_back(':');
        out.append(ids[i].id);
        if (out.size() >= kMaxSummaryLen) {
            return clipSummary(out);
        }
    }
    return out;
}

[[nodiscard]] std::string joinRatings(const std::vector<tfm::media::RatingEntry>& ratings) {
    std::string out{};
    for (std::size_t i{0U}; i < ratings.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(ratings[i].source);
        if (ratings[i].score.has_value()) {
            const int tenths{static_cast<int>(ratings[i].score->value() * 10.0F + 0.5F)};
            out.push_back(':');
            out.append(std::to_string(tenths / 10));
            out.push_back('.');
            out.append(std::to_string(tenths % 10));
        }
        if (out.size() >= kMaxSummaryLen) {
            return clipSummary(out);
        }
    }
    return out;
}

[[nodiscard]] std::string joinPeople(const std::vector<tfm::media::Person>& people) {
    std::string out{};
    for (std::size_t i{0U}; i < people.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(people[i].name);
        if (out.size() >= kMaxSummaryLen) {
            return clipSummary(out);
        }
    }
    return out;
}

[[nodiscard]] std::string summarizeArtwork(const std::vector<tfm::media::ArtworkRef>& art) {
    if (art.empty()) {
        return {};
    }
    return std::to_string(art.size()) + " image(s)";
}

[[nodiscard]] FieldDiffRow makeDiffRow(std::string_view key,
                                       std::string_view label,
                                       std::string currentText,
                                       std::string scrapedText) {
    FieldDiffRow row{};
    row.fieldKey = std::string{key};
    row.fieldLabel = std::string{label};
    row.currentEmpty = currentText.empty();
    row.scrapedEmpty = scrapedText.empty();
    row.currentSummary = std::move(currentText);
    row.scrapedSummary = std::move(scrapedText);
    row.differs = (row.currentSummary != row.scrapedSummary);
    return row;
}

void mergeStringField(bool selected,
                      std::string& target,
                      const std::string& scraped,
                      OverwriteMode mode,
                      MergeReport& report) {
    if (!selected) {
        return;
    }
    if (scraped.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    if (mode == OverwriteMode::FillEmptyOnly && !target.empty()) {
        ++report.fieldsPreserved;
        return;
    }
    if (target != scraped) {
        target = scraped;
        ++report.fieldsUpdated;
    }
}

template <typename T>
void mergeOptionalField(bool selected,
                        std::optional<T>& target,
                        const std::optional<T>& scraped,
                        OverwriteMode mode,
                        MergeReport& report) {
    if (!selected) {
        return;
    }
    if (!scraped.has_value()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    if (mode == OverwriteMode::FillEmptyOnly && target.has_value()) {
        ++report.fieldsPreserved;
        return;
    }
    if (!target.has_value() || !(target->value() == scraped->value())) {
        target = scraped;
        ++report.fieldsUpdated;
    }
}

[[nodiscard]] std::vector<std::string> dedupAsciiStrings(const std::vector<std::string>& items) {
    std::vector<std::string> out{};
    out.reserve(items.size());
    for (const std::string& item : items) {
        if (item.empty()) {
            continue;
        }
        bool seen{false};
        for (const std::string& existing : out) {
            if (tfm::file::equalsIgnoreCase(existing, item)) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            out.push_back(item);
        }
    }
    return out;
}

void mergeStringVec(bool selected,
                    std::vector<std::string>& target,
                    const std::vector<std::string>& scraped,
                    OverwriteMode mode,
                    MergeReport& report) {
    if (!selected) {
        return;
    }
    std::vector<std::string> clean{dedupAsciiStrings(scraped)};
    if (clean.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    if (mode == OverwriteMode::FillEmptyOnly && !target.empty()) {
        ++report.fieldsPreserved;
        return;
    }
    target = std::move(clean);
    ++report.fieldsUpdated;
}

void mergeExternalIds(bool selected,
                      std::vector<tfm::media::ExternalId>& target,
                      const std::vector<tfm::media::ExternalId>& scraped,
                      OverwriteMode mode,
                      MergeReport& report) {
    if (!selected) {
        return;
    }
    if (scraped.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    if (mode == OverwriteMode::FillEmptyOnly && !target.empty()) {
        ++report.fieldsPreserved;
        return;
    }
    std::vector<tfm::media::ExternalId> merged{};
    merged.reserve(scraped.size() + target.size());
    for (const tfm::media::ExternalId& ext : scraped) {
        if (ext.id.empty()) {
            continue;
        }
        bool dup{false};
        for (const tfm::media::ExternalId& ex : merged) {
            if (ex.provider == ext.provider && ex.id == ext.id) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            merged.push_back(ext);
        }
    }
    if (merged.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    target = std::move(merged);
    ++report.fieldsUpdated;
}

void mergeRatings(bool selected,
                  std::vector<tfm::media::RatingEntry>& target,
                  const std::vector<tfm::media::RatingEntry>& scraped,
                  OverwriteMode mode,
                  MergeReport& report) {
    if (!selected) {
        return;
    }
    if (scraped.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    if (mode == OverwriteMode::FillEmptyOnly && !target.empty()) {
        ++report.fieldsPreserved;
        return;
    }
    std::vector<tfm::media::RatingEntry> deduped{};
    deduped.reserve(scraped.size());
    for (const tfm::media::RatingEntry& r : scraped) {
        if (r.source.empty()) {
            continue;
        }
        bool dup{false};
        for (const tfm::media::RatingEntry& ex : deduped) {
            if (tfm::file::equalsIgnoreCase(ex.source, r.source)) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            deduped.push_back(r);
        }
    }
    if (deduped.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    target = std::move(deduped);
    ++report.fieldsUpdated;
}

template <typename T>
void mergeVectorField(bool selected,
                      std::vector<T>& target,
                      const std::vector<T>& scraped,
                      OverwriteMode mode,
                      MergeReport& report) {
    if (!selected) {
        return;
    }
    if (scraped.empty()) {
        ++report.fieldsSkippedEmpty;
        return;
    }
    if (mode == OverwriteMode::FillEmptyOnly && !target.empty()) {
        ++report.fieldsPreserved;
        return;
    }
    target = scraped;
    ++report.fieldsUpdated;
}

} // namespace

bool ScrapeFieldMask::setByKey(std::string_view key, bool enabled) noexcept {
    if (key == "title") { title = enabled; return true; }
    if (key == "originalTitle") { originalTitle = enabled; return true; }
    if (key == "sortTitle") { sortTitle = enabled; return true; }
    if (key == "tagline") { tagline = enabled; return true; }
    if (key == "plot") { plot = enabled; return true; }
    if (key == "year") { year = enabled; return true; }
    if (key == "runtime") { runtime = enabled; return true; }
    if (key == "ratings") { ratings = enabled; return true; }
    if (key == "externalIds") { externalIds = enabled; return true; }
    if (key == "genres") { genres = enabled; return true; }
    if (key == "tags") { tags = enabled; return true; }
    if (key == "directors") { directors = enabled; return true; }
    if (key == "cast") { cast = enabled; return true; }
    if (key == "artwork") { artwork = enabled; return true; }
    if (key == "setName") { setName = enabled; return true; }
    if (key == "status") { status = enabled; return true; }
    if (key == "artistName") { artistName = enabled; return true; }
    if (key == "albumTitle") { albumTitle = enabled; return true; }
    if (key == "lyrics") { lyrics = enabled; return true; }
    if (key == "trackNumber") { trackNumber = enabled; return true; }
    if (key == "certification") { certification = enabled; return true; }
    if (key == "studios") { studios = enabled; return true; }
    if (key == "countries") { countries = enabled; return true; }
    if (key == "spokenLanguages") { spokenLanguages = enabled; return true; }
    if (key == "premiered") { premiered = enabled; return true; }
    if (key == "writers") { writers = enabled; return true; }
    if (key == "producers") { producers = enabled; return true; }
    if (key == "trailerUrl") { trailerUrl = enabled; return true; }
    if (key == "top250") { top250 = enabled; return true; }
    return false;
}

bool ScrapeFieldMask::getByKey(std::string_view key) const noexcept {
    if (key == "title") { return title; }
    if (key == "originalTitle") { return originalTitle; }
    if (key == "sortTitle") { return sortTitle; }
    if (key == "tagline") { return tagline; }
    if (key == "plot") { return plot; }
    if (key == "year") { return year; }
    if (key == "runtime") { return runtime; }
    if (key == "ratings") { return ratings; }
    if (key == "externalIds") { return externalIds; }
    if (key == "genres") { return genres; }
    if (key == "tags") { return tags; }
    if (key == "directors") { return directors; }
    if (key == "cast") { return cast; }
    if (key == "artwork") { return artwork; }
    if (key == "setName") { return setName; }
    if (key == "status") { return status; }
    if (key == "artistName") { return artistName; }
    if (key == "albumTitle") { return albumTitle; }
    if (key == "lyrics") { return lyrics; }
    if (key == "trackNumber") { return trackNumber; }
    if (key == "certification") { return certification; }
    if (key == "studios") { return studios; }
    if (key == "countries") { return countries; }
    if (key == "spokenLanguages") { return spokenLanguages; }
    if (key == "premiered") { return premiered; }
    if (key == "writers") { return writers; }
    if (key == "producers") { return producers; }
    if (key == "trailerUrl") { return trailerUrl; }
    if (key == "top250") { return top250; }
    return false;
}

ScrapeFieldMask MetadataMerge::computeStaleMask(const tfm::media::FieldProvenanceMap& prov,
                                                std::int64_t nowMs,
                                                std::int64_t maxAgeMs) noexcept {
    static constexpr std::string_view kKeys[]{
        "title", "originalTitle", "sortTitle", "tagline", "plot", "year",
        "runtime", "ratings", "externalIds", "genres", "tags", "directors",
        "cast", "artwork", "setName", "status", "artistName", "albumTitle",
        "lyrics", "trackNumber", "certification", "studios", "countries",
        "spokenLanguages", "premiered", "writers", "producers", "trailerUrl",
        "top250"
    };
    ScrapeFieldMask mask{ScrapeFieldMask::all()};
    for (const std::string_view key : kKeys) {
        if (tfm::media::isFieldManual(prov, key) ||
            tfm::media::isFieldFresh(prov, key, nowMs, maxAgeMs)) {
            static_cast<void>(mask.setByKey(key, false));
        }
    }
    return mask;
}

MergeReport MetadataMerge::mergeMovieProv(tfm::media::Movie& target,
                                          const tfm::media::Movie& scraped,
                                          const ScrapeFieldMask& mask,
                                          OverwriteMode mode,
                                          tfm::media::FieldProvenanceMap& prov,
                                          std::string_view providerId,
                                          std::int64_t nowMs) {
    static constexpr std::string_view kMovieKeys[]{
        "title", "originalTitle", "sortTitle", "tagline", "plot", "year",
        "runtime", "ratings", "externalIds", "genres", "tags", "directors",
        "cast", "artwork", "setName", "certification", "studios", "countries",
        "spokenLanguages", "premiered", "writers", "producers", "trailerUrl",
        "top250"
    };
    ScrapeFieldMask effective{mask};
    std::uint32_t lockedCount{0U};
    for (const std::string_view key : kMovieKeys) {
        if (effective.getByKey(key) && tfm::media::isFieldManual(prov, key)) {
            static_cast<void>(effective.setByKey(key, false));
            ++lockedCount;
        }
    }

    const tfm::media::Movie before{target};
    MergeReport report{mergeMovie(target, scraped, effective, mode)};
    report.fieldsPreserved += lockedCount;

    const auto stampIf = [&](std::string_view key, bool changed) {
        if (effective.getByKey(key) && changed) {
            prov[std::string{key}] = tfm::media::FieldOrigin{
                std::string{providerId}, nowMs, false};
        }
    };
    stampIf("title", target.title != before.title);
    stampIf("originalTitle", target.originalTitle != before.originalTitle);
    stampIf("sortTitle", target.sortTitle != before.sortTitle);
    stampIf("tagline", target.tagline != before.tagline);
    stampIf("plot", target.plot != before.plot);
    const bool yearChanged{
        (target.year.has_value() != before.year.has_value()) ||
        (target.year.has_value() && (target.year->value() != before.year->value()))};
    const bool runtimeChanged{
        (target.runtime.has_value() != before.runtime.has_value()) ||
        (target.runtime.has_value() && (target.runtime->value() != before.runtime->value()))};
    stampIf("year", yearChanged);
    stampIf("runtime", runtimeChanged);
    stampIf("ratings", target.ratings.size() != before.ratings.size());
    stampIf("externalIds", target.externalIds.size() != before.externalIds.size());
    stampIf("genres", target.genres != before.genres);
    stampIf("tags", target.tags != before.tags);
    stampIf("directors", target.directors != before.directors);
    stampIf("cast", target.cast.size() != before.cast.size());
    stampIf("artwork", target.artwork.size() != before.artwork.size());
    stampIf("setName", target.setName != before.setName);
    stampIf("certification", target.certification != before.certification);
    stampIf("studios", target.studios != before.studios);
    stampIf("countries", target.countries != before.countries);
    stampIf("spokenLanguages", target.spokenLanguages != before.spokenLanguages);
    stampIf("premiered", target.premiered != before.premiered);
    stampIf("writers", target.writers != before.writers);
    stampIf("producers", target.producers != before.producers);
    stampIf("trailerUrl", target.trailerUrl != before.trailerUrl);
    stampIf("top250", target.top250 != before.top250);
    return report;
}

MergeReport MetadataMerge::mergeMovie(tfm::media::Movie& target,
                                      const tfm::media::Movie& scraped,
                                      const ScrapeFieldMask& mask,
                                      OverwriteMode mode) {
    MergeReport report{};
    if (target.lockData) {
        report.fieldsPreserved = mask.selectedCount();
        return report;
    }
    mergeStringField(mask.title, target.title, scraped.title, mode, report);
    mergeStringField(mask.originalTitle, target.originalTitle, scraped.originalTitle, mode, report);
    mergeStringField(mask.sortTitle, target.sortTitle, scraped.sortTitle, mode, report);
    mergeStringField(mask.tagline, target.tagline, scraped.tagline, mode, report);
    mergeStringField(mask.plot, target.plot, scraped.plot, mode, report);
    mergeStringField(mask.setName, target.setName, scraped.setName, mode, report);
    mergeOptionalField(mask.year, target.year, scraped.year, mode, report);
    mergeOptionalField(mask.runtime, target.runtime, scraped.runtime, mode, report);
    mergeRatings(mask.ratings, target.ratings, scraped.ratings, mode, report);
    mergeExternalIds(mask.externalIds, target.externalIds, scraped.externalIds, mode, report);
    mergeStringVec(mask.genres, target.genres, scraped.genres, mode, report);
    mergeStringVec(mask.tags, target.tags, scraped.tags, mode, report);
    mergeStringVec(mask.directors, target.directors, scraped.directors, mode, report);
    mergeVectorField(mask.cast, target.cast, scraped.cast, mode, report);
    mergeVectorField(mask.artwork, target.artwork, scraped.artwork, mode, report);
    mergeStringField(mask.certification, target.certification, scraped.certification, mode, report);
    mergeStringVec(mask.studios, target.studios, scraped.studios, mode, report);
    mergeStringVec(mask.countries, target.countries, scraped.countries, mode, report);
    mergeStringVec(mask.spokenLanguages, target.spokenLanguages, scraped.spokenLanguages, mode, report);
    mergeStringField(mask.premiered, target.premiered, scraped.premiered, mode, report);
    mergeStringVec(mask.writers, target.writers, scraped.writers, mode, report);
    mergeStringVec(mask.producers, target.producers, scraped.producers, mode, report);
    mergeStringField(mask.trailerUrl, target.trailerUrl, scraped.trailerUrl, mode, report);
    if (mask.top250) {
        if (scraped.top250 == 0U || scraped.top250 > 250U) {
            ++report.fieldsSkippedEmpty;
        } else if (mode == OverwriteMode::FillEmptyOnly && target.top250 != 0U) {
            ++report.fieldsPreserved;
        } else if (target.top250 != scraped.top250) {
            target.top250 = scraped.top250;
            ++report.fieldsUpdated;
        }
    }
    return report;
}

MergeReport MetadataMerge::mergeTvShow(tfm::media::TvShow& target,
                                       const tfm::media::TvShow& scraped,
                                       const ScrapeFieldMask& mask,
                                       OverwriteMode mode) {
    MergeReport report{};
    if (target.lockData) {
        report.fieldsPreserved = mask.selectedCount();
        return report;
    }
    mergeStringField(mask.title, target.title, scraped.title, mode, report);
    mergeStringField(mask.originalTitle, target.originalTitle, scraped.originalTitle, mode, report);
    mergeStringField(mask.plot, target.plot, scraped.plot, mode, report);
    mergeStringField(mask.status, target.status, scraped.status, mode, report);
    mergeOptionalField(mask.year, target.year, scraped.year, mode, report);
    mergeExternalIds(mask.externalIds, target.externalIds, scraped.externalIds, mode, report);
    mergeStringVec(mask.genres, target.genres, scraped.genres, mode, report);
    mergeStringVec(mask.tags, target.tags, scraped.tags, mode, report);
    mergeRatings(mask.ratings, target.ratings, scraped.ratings, mode, report);
    mergeVectorField(mask.cast, target.cast, scraped.cast, mode, report);
    mergeVectorField(mask.artwork, target.artwork, scraped.artwork, mode, report);
    mergeStringField(mask.certification, target.certification, scraped.certification, mode, report);
    mergeStringVec(mask.studios, target.studios, scraped.studios, mode, report);
    mergeStringVec(mask.countries, target.countries, scraped.countries, mode, report);
    mergeStringVec(mask.spokenLanguages, target.spokenLanguages, scraped.spokenLanguages, mode, report);
    mergeStringField(mask.premiered, target.premiered, scraped.premiered, mode, report);
    mergeStringField(mask.trailerUrl, target.trailerUrl, scraped.trailerUrl, mode, report);
    return report;
}

MergeReport MetadataMerge::mergeSong(tfm::media::Song& target,
                                     const tfm::media::Song& scraped,
                                     const ScrapeFieldMask& mask,
                                     OverwriteMode mode) {
    MergeReport report{};
    mergeStringField(mask.title, target.title, scraped.title, mode, report);
    mergeStringField(mask.artistName, target.artistName, scraped.artistName, mode, report);
    mergeStringField(mask.albumTitle, target.albumTitle, scraped.albumTitle, mode, report);
    mergeStringField(mask.lyrics, target.lyrics, scraped.lyrics, mode, report);
    mergeOptionalField(mask.trackNumber, target.trackNumber, scraped.trackNumber, mode, report);
    mergeOptionalField(mask.year, target.year, scraped.year, mode, report);
    mergeOptionalField(mask.ratings, target.rating, scraped.rating, mode, report);
    mergeStringVec(mask.genres, target.genres, scraped.genres, mode, report);
    mergeStringVec(mask.tags, target.tags, scraped.tags, mode, report);
    mergeExternalIds(mask.externalIds, target.externalIds, scraped.externalIds, mode, report);
    return report;
}

std::vector<FieldDiffRow> MetadataMerge::diffMovie(const tfm::media::Movie& current,
                                                   const tfm::media::Movie& scraped) {
    std::vector<FieldDiffRow> rows{};
    rows.reserve(15U);
    rows.push_back(makeDiffRow("title", "Title", clipSummary(current.title), clipSummary(scraped.title)));
    rows.push_back(makeDiffRow("originalTitle", "Original Title",
                               clipSummary(current.originalTitle), clipSummary(scraped.originalTitle)));
    rows.push_back(makeDiffRow("sortTitle", "Sort Title",
                               clipSummary(current.sortTitle), clipSummary(scraped.sortTitle)));
    rows.push_back(makeDiffRow("year", "Year",
                               current.year.has_value() ? std::to_string(current.year->value()) : std::string{},
                               scraped.year.has_value() ? std::to_string(scraped.year->value()) : std::string{}));
    rows.push_back(makeDiffRow("runtime", "Runtime",
                               current.runtime.has_value() ? tfm::media::formatHms(current.runtime->value()) : std::string{},
                               scraped.runtime.has_value() ? tfm::media::formatHms(scraped.runtime->value()) : std::string{}));
    rows.push_back(makeDiffRow("tagline", "Tagline", clipSummary(current.tagline), clipSummary(scraped.tagline)));
    rows.push_back(makeDiffRow("plot", "Plot", clipSummary(current.plot), clipSummary(scraped.plot)));
    rows.push_back(makeDiffRow("setName", "Collection", clipSummary(current.setName), clipSummary(scraped.setName)));
    rows.push_back(makeDiffRow("genres", "Genres", joinStrings(current.genres), joinStrings(scraped.genres)));
    rows.push_back(makeDiffRow("tags", "Tags", joinStrings(current.tags), joinStrings(scraped.tags)));
    rows.push_back(makeDiffRow("directors", "Directors",
                               joinStrings(current.directors), joinStrings(scraped.directors)));
    rows.push_back(makeDiffRow("cast", "Cast", joinPeople(current.cast), joinPeople(scraped.cast)));
    rows.push_back(makeDiffRow("ratings", "Ratings", joinRatings(current.ratings), joinRatings(scraped.ratings)));
    rows.push_back(makeDiffRow("externalIds", "External IDs",
                               joinExternalIds(current.externalIds), joinExternalIds(scraped.externalIds)));
    rows.push_back(makeDiffRow("artwork", "Artwork",
                               summarizeArtwork(current.artwork), summarizeArtwork(scraped.artwork)));
    return rows;
}

std::vector<FieldDiffRow> MetadataMerge::diffTvShow(const tfm::media::TvShow& current,
                                                    const tfm::media::TvShow& scraped) {
    std::vector<FieldDiffRow> rows{};
    rows.reserve(11U);
    rows.push_back(makeDiffRow("title", "Title", clipSummary(current.title), clipSummary(scraped.title)));
    rows.push_back(makeDiffRow("originalTitle", "Original Title",
                               clipSummary(current.originalTitle), clipSummary(scraped.originalTitle)));
    rows.push_back(makeDiffRow("year", "Year",
                               current.year.has_value() ? std::to_string(current.year->value()) : std::string{},
                               scraped.year.has_value() ? std::to_string(scraped.year->value()) : std::string{}));
    rows.push_back(makeDiffRow("status", "Status", clipSummary(current.status), clipSummary(scraped.status)));
    rows.push_back(makeDiffRow("plot", "Plot", clipSummary(current.plot), clipSummary(scraped.plot)));
    rows.push_back(makeDiffRow("genres", "Genres", joinStrings(current.genres), joinStrings(scraped.genres)));
    rows.push_back(makeDiffRow("tags", "Tags", joinStrings(current.tags), joinStrings(scraped.tags)));
    rows.push_back(makeDiffRow("cast", "Cast", joinPeople(current.cast), joinPeople(scraped.cast)));
    rows.push_back(makeDiffRow("ratings", "Ratings", joinRatings(current.ratings), joinRatings(scraped.ratings)));
    rows.push_back(makeDiffRow("externalIds", "External IDs",
                               joinExternalIds(current.externalIds), joinExternalIds(scraped.externalIds)));
    rows.push_back(makeDiffRow("artwork", "Artwork",
                               summarizeArtwork(current.artwork), summarizeArtwork(scraped.artwork)));
    return rows;
}

std::vector<FieldDiffRow> MetadataMerge::diffSong(const tfm::media::Song& current,
                                                  const tfm::media::Song& scraped) {
    std::vector<FieldDiffRow> rows{};
    rows.reserve(10U);
    rows.push_back(makeDiffRow("title", "Title", clipSummary(current.title), clipSummary(scraped.title)));
    rows.push_back(makeDiffRow("artistName", "Artist",
                               clipSummary(current.artistName), clipSummary(scraped.artistName)));
    rows.push_back(makeDiffRow("albumTitle", "Album",
                               clipSummary(current.albumTitle), clipSummary(scraped.albumTitle)));
    rows.push_back(makeDiffRow("trackNumber", "Track #",
                               current.trackNumber.has_value() ? std::to_string(current.trackNumber->value()) : std::string{},
                               scraped.trackNumber.has_value() ? std::to_string(scraped.trackNumber->value()) : std::string{}));
    rows.push_back(makeDiffRow("year", "Year",
                               current.year.has_value() ? std::to_string(current.year->value()) : std::string{},
                               scraped.year.has_value() ? std::to_string(scraped.year->value()) : std::string{}));
    rows.push_back(makeDiffRow("genres", "Genres", joinStrings(current.genres), joinStrings(scraped.genres)));
    rows.push_back(makeDiffRow("tags", "Tags", joinStrings(current.tags), joinStrings(scraped.tags)));
    rows.push_back(makeDiffRow("lyrics", "Lyrics", clipSummary(current.lyrics), clipSummary(scraped.lyrics)));
    auto fmtRating = [](const std::optional<tfm::media::RatingScore>& r) -> std::string {
        if (!r.has_value()) {
            return {};
        }
        const int tenths{static_cast<int>(r->value() * 10.0F + 0.5F)};
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
    };
    rows.push_back(makeDiffRow("ratings", "Rating", fmtRating(current.rating), fmtRating(scraped.rating)));
    rows.push_back(makeDiffRow("externalIds", "External IDs",
                               joinExternalIds(current.externalIds), joinExternalIds(scraped.externalIds)));
    return rows;
}

namespace {

void appendJsonEscapedStr(std::string& out, std::string_view raw) {
    out.push_back('"');
    for (const char ch : raw) {
        const auto byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte < 0x20U) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kHex[(byte >> 4U) & 0x0FU]);
                    out.push_back(kHex[byte & 0x0FU]);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    out.push_back('"');
}

} // namespace

std::vector<FieldDiffProvRow> MetadataMerge::diffMovieProv(
    const tfm::media::Movie& current,
    const tfm::media::Movie& scraped,
    const tfm::media::FieldProvenanceMap& prov,
    std::string_view nextProvider) {
    const std::vector<FieldDiffRow> base{diffMovie(current, scraped)};
    std::vector<FieldDiffProvRow> out{};
    out.reserve(base.size());
    for (const FieldDiffRow& row : base) {
        FieldDiffProvRow item{};
        item.diff = row;
        item.nextProvider = std::string{nextProvider};
        const auto it{prov.find(row.fieldKey)};
        if (it != prov.end()) {
            item.lockedManual = it->second.isManualEdit;
            item.currentProvider = it->second.isManualEdit ? std::string{"manual"}
                                                           : it->second.providerId;
        }
        out.push_back(std::move(item));
    }
    return out;
}

std::string MetadataMerge::formatDiffText(const std::vector<FieldDiffProvRow>& rows) {
    std::string out{};
    for (const FieldDiffProvRow& row : rows) {
        if (!row.diff.differs) {
            continue;
        }
        out.append(row.lockedManual ? "[LOCKED] " : "[CHANGE] ");
        out.append(row.diff.fieldKey);
        if (!row.currentProvider.empty()) {
            out.append(" (");
            out.append(row.currentProvider);
            out.append(" -> ");
            out.append(row.nextProvider);
            out.append(")");
        }
        out.append(": \"");
        out.append(row.diff.currentSummary);
        out.append("\" => \"");
        out.append(row.diff.scrapedSummary);
        out.append("\"\n");
    }
    return out;
}

std::string MetadataMerge::formatDiffJson(const std::vector<FieldDiffProvRow>& rows) {
    std::string out{"["};
    bool first{true};
    for (const FieldDiffProvRow& row : rows) {
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out += "{\"field\":";
        appendJsonEscapedStr(out, row.diff.fieldKey);
        out += ",\"current\":";
        appendJsonEscapedStr(out, row.diff.currentSummary);
        out += ",\"scraped\":";
        appendJsonEscapedStr(out, row.diff.scrapedSummary);
        out += ",\"differs\":";
        out += row.diff.differs ? "true" : "false";
        out += ",\"currentProvider\":";
        appendJsonEscapedStr(out, row.currentProvider);
        out += ",\"nextProvider\":";
        appendJsonEscapedStr(out, row.nextProvider);
        out += ",\"lockedManual\":";
        out += row.lockedManual ? "true" : "false";
        out.push_back('}');
    }
    out.push_back(']');
    return out;
}

} // namespace tfm::scraper
