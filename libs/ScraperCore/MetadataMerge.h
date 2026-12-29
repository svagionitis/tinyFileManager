/// @file MetadataMerge.h
/// @brief Pure C++17 field-selective metadata merge and diff engine for interactive scraping.
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "FieldProvenance.h"
#include "MediaEntities.h"

namespace tfm::scraper {

/// @enum OverwriteMode
/// @brief Controls whether selected fields overwrite existing non-empty values.
enum class OverwriteMode : std::uint8_t {
    OverwriteAll = 0U, ///< Replace selected fields whenever scraped data is non-empty.
    FillEmptyOnly      ///< Only populate selected fields that are currently empty/unset.
};

/// @struct ScrapeFieldMask
/// @brief Per-field selection flags controlling which scraped metadata fields to apply.
struct ScrapeFieldMask final {
    bool title{true};
    bool originalTitle{true};
    bool sortTitle{true};
    bool tagline{true};
    bool plot{true};
    bool year{true};
    bool runtime{true};
    bool ratings{true};
    bool externalIds{true};
    bool genres{true};
    bool tags{true};
    bool directors{true};
    bool cast{true};
    bool artwork{true};
    bool setName{true};
    bool status{true};
    bool artistName{true};
    bool albumTitle{true};
    bool lyrics{true};
    bool trackNumber{true};
    bool certification{true};
    bool studios{true};
    bool countries{true};
    bool spokenLanguages{true};
    bool premiered{true};
    bool writers{true};
    bool producers{true};
    bool trailerUrl{true};
    bool top250{true};

    /// @brief Return a mask with all scrapable fields enabled.
    [[nodiscard]] static constexpr ScrapeFieldMask all() noexcept {
        return ScrapeFieldMask{};
    }

    /// @brief Return a mask with all scrapable fields disabled.
    [[nodiscard]] static constexpr ScrapeFieldMask none() noexcept {
        ScrapeFieldMask m{};
        m.title = false;
        m.originalTitle = false;
        m.sortTitle = false;
        m.tagline = false;
        m.plot = false;
        m.year = false;
        m.runtime = false;
        m.ratings = false;
        m.externalIds = false;
        m.genres = false;
        m.tags = false;
        m.directors = false;
        m.cast = false;
        m.artwork = false;
        m.setName = false;
        m.status = false;
        m.artistName = false;
        m.albumTitle = false;
        m.lyrics = false;
        m.trackNumber = false;
        m.certification = false;
        m.studios = false;
        m.countries = false;
        m.spokenLanguages = false;
        m.premiered = false;
        m.writers = false;
        m.producers = false;
        m.trailerUrl = false;
        m.top250 = false;
        return m;
    }

    /// @brief Return true if at least one field flag is enabled (zero-heap, noexcept).
    [[nodiscard]] constexpr bool anySelected() const noexcept {
        return selectedCount() > 0U;
    }

    /// @brief Count enabled field flags (zero-heap, noexcept).
    [[nodiscard]] constexpr std::uint32_t selectedCount() const noexcept {
        std::uint32_t count{0U};
        count += title ? 1U : 0U;
        count += originalTitle ? 1U : 0U;
        count += sortTitle ? 1U : 0U;
        count += tagline ? 1U : 0U;
        count += plot ? 1U : 0U;
        count += year ? 1U : 0U;
        count += runtime ? 1U : 0U;
        count += ratings ? 1U : 0U;
        count += externalIds ? 1U : 0U;
        count += genres ? 1U : 0U;
        count += tags ? 1U : 0U;
        count += directors ? 1U : 0U;
        count += cast ? 1U : 0U;
        count += artwork ? 1U : 0U;
        count += setName ? 1U : 0U;
        count += status ? 1U : 0U;
        count += artistName ? 1U : 0U;
        count += albumTitle ? 1U : 0U;
        count += lyrics ? 1U : 0U;
        count += trackNumber ? 1U : 0U;
        count += certification ? 1U : 0U;
        count += studios ? 1U : 0U;
        count += countries ? 1U : 0U;
        count += spokenLanguages ? 1U : 0U;
        count += premiered ? 1U : 0U;
        count += writers ? 1U : 0U;
        count += producers ? 1U : 0U;
        count += trailerUrl ? 1U : 0U;
        count += top250 ? 1U : 0U;
        return count;
    }

    /// @brief Set or clear a single flag by canonical field key (e.g. "title", "plot").
    /// @param[in] key Canonical field identifier.
    /// @param[in] enabled Target flag value.
    /// @return True if key matched a known field; false otherwise.
    [[nodiscard]] bool setByKey(std::string_view key, bool enabled) noexcept;

    /// @brief Read a single flag by canonical field key.
    /// @param[in] key Canonical field identifier.
    /// @return Flag value, or false if key is unknown.
    [[nodiscard]] bool getByKey(std::string_view key) const noexcept;
};

/// @struct MergeReport
/// @brief Summary of field mutations performed by MetadataMerge.
struct MergeReport final {
    std::uint32_t fieldsUpdated{0U};      ///< Number of fields modified on target.
    std::uint32_t fieldsSkippedEmpty{0U}; ///< Selected fields skipped because scraped value was empty.
    std::uint32_t fieldsPreserved{0U};    ///< Selected fields preserved under FillEmptyOnly.
};

/// @struct FieldDiffRow
/// @brief Human-readable comparison row for a single metadata field.
struct FieldDiffRow final {
    std::string fieldKey{};       ///< Canonical key matching ScrapeFieldMask::setByKey().
    std::string fieldLabel{};     ///< Display label (e.g. "Title", "Plot").
    std::string currentSummary{}; ///< Bounded summary of current entity value.
    std::string scrapedSummary{}; ///< Bounded summary of scraped candidate value.
    bool differs{false};          ///< True when currentSummary != scrapedSummary.
    bool currentEmpty{true};      ///< True when current entity field is empty/unset.
    bool scrapedEmpty{true};      ///< True when scraped candidate field is empty/unset.
};

/// @struct FieldDiffProvRow
/// @brief Side-by-side field diff row annotated with provider provenance and manual lock state.
struct FieldDiffProvRow final {
    FieldDiffRow diff{};          ///< Underlying field diff comparison.
    std::string currentProvider{}; ///< Prior provider slug (or "manual" when locked).
    std::string nextProvider{};    ///< Incoming candidate provider slug.
    bool lockedManual{false};      ///< True when FieldOrigin::isManualEdit is set.
};

/// @class MetadataMerge
/// @brief Deterministic, zero-Qt selective metadata merger and diff builder.
class MetadataMerge final {
public:
    /// @brief Merge selected fields from scraped into target Movie while preserving local state.
    /// @param[in,out] target Local Movie entity (id, sourceId, files, watched, playCount preserved).
    /// @param[in] scraped Scraped candidate Movie entity.
    /// @param[in] mask Selected field bitmask.
    /// @param[in] mode OverwriteAll or FillEmptyOnly.
    /// @return Summary of updated, skipped, and preserved fields.
    [[nodiscard]] static MergeReport mergeMovie(tfm::media::Movie& target,
                                                const tfm::media::Movie& scraped,
                                                const ScrapeFieldMask& mask,
                                                OverwriteMode mode);

    /// @brief Merge selected fields from scraped into target TvShow while preserving local state.
    /// @param[in,out] target Local TvShow entity (id, sourceId, local seasons preserved).
    /// @param[in] scraped Scraped candidate TvShow entity.
    /// @param[in] mask Selected field bitmask.
    /// @param[in] mode OverwriteAll or FillEmptyOnly.
    /// @return Summary of updated, skipped, and preserved fields.
    [[nodiscard]] static MergeReport mergeTvShow(tfm::media::TvShow& target,
                                                 const tfm::media::TvShow& scraped,
                                                 const ScrapeFieldMask& mask,
                                                 OverwriteMode mode);

    /// @brief Merge selected fields from scraped into target Song while preserving local state.
    /// @param[in,out] target Local Song entity (id, sourceId, file, playCount preserved).
    /// @param[in] scraped Scraped candidate Song entity.
    /// @param[in] mask Selected field bitmask.
    /// @param[in] mode OverwriteAll or FillEmptyOnly.
    /// @return Summary of updated, skipped, and preserved fields.
    [[nodiscard]] static MergeReport mergeSong(tfm::media::Song& target,
                                               const tfm::media::Song& scraped,
                                               const ScrapeFieldMask& mask,
                                               OverwriteMode mode);

    /// @brief Build a ScrapeFieldMask selecting only missing or stale non-manual fields.
    /// @param[in] prov Existing provenance map.
    /// @param[in] nowMs Current UTC epoch milliseconds.
    /// @param[in] maxAgeMs Freshness window in milliseconds (<= 0 treats all non-manual as stale).
    [[nodiscard]] static ScrapeFieldMask computeStaleMask(const tfm::media::FieldProvenanceMap& prov,
                                                          std::int64_t nowMs,
                                                          std::int64_t maxAgeMs) noexcept;

    /// @brief Merge Movie fields while enforcing manual-edit locks and stamping provenance.
    [[nodiscard]] static MergeReport mergeMovieProv(tfm::media::Movie& target,
                                                    const tfm::media::Movie& scraped,
                                                    const ScrapeFieldMask& mask,
                                                    OverwriteMode mode,
                                                    tfm::media::FieldProvenanceMap& prov,
                                                    std::string_view providerId,
                                                    std::int64_t nowMs);

    /// @brief Build a side-by-side field diff table between current and scraped Movie.
    [[nodiscard]] static std::vector<FieldDiffRow> diffMovie(const tfm::media::Movie& current,
                                                             const tfm::media::Movie& scraped);

    /// @brief Build a side-by-side field diff table between current and scraped TvShow.
    [[nodiscard]] static std::vector<FieldDiffRow> diffTvShow(const tfm::media::TvShow& current,
                                                              const tfm::media::TvShow& scraped);

    /// @brief Build a side-by-side field diff table between current and scraped Song.
    [[nodiscard]] static std::vector<FieldDiffRow> diffSong(const tfm::media::Song& current,
                                                            const tfm::media::Song& scraped);

    /// @brief Build a read-only Movie diff annotated with FieldProvenanceMap origins.
    [[nodiscard]] static std::vector<FieldDiffProvRow> diffMovieProv(
        const tfm::media::Movie& current,
        const tfm::media::Movie& scraped,
        const tfm::media::FieldProvenanceMap& prov,
        std::string_view nextProvider);

    /// @brief Format provenance-annotated diff rows as compact human-readable text.
    [[nodiscard]] static std::string formatDiffText(const std::vector<FieldDiffProvRow>& rows);

    /// @brief Format provenance-annotated diff rows as escaped JSON array.
    [[nodiscard]] static std::string formatDiffJson(const std::vector<FieldDiffProvRow>& rows);
};

} // namespace tfm::scraper
