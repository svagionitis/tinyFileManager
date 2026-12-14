/// @file BulkMetadataEditor.h
/// @brief Pure C++17 bulk metadata patch engine for Movies, TV Shows, Episodes, and Songs.
#pragma once

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

/// @enum ListEditMode
/// @brief Mutation mode for string-list fields (genres, tags) during bulk edits.
enum class ListEditMode : std::uint8_t {
    NoChange = 0U, ///< Leave existing list untouched.
    Add,           ///< Append items not already present (ASCII case-insensitive).
    Remove,        ///< Remove matching items (ASCII case-insensitive).
    Replace        ///< Replace entire list with deduplicated tokens.
};

/// @enum WatchedEdit
/// @brief Watched-state mutation mode during bulk edits.
enum class WatchedEdit : std::uint8_t {
    NoChange = 0U,
    MarkWatched,
    MarkUnwatched
};

/// @enum RatingEdit
/// @brief Rating mutation mode during bulk edits.
enum class RatingEdit : std::uint8_t {
    NoChange = 0U,
    Set,   ///< Upsert rating entry for ratingSource (or set Episode/Song rating).
    Clear  ///< Clear ratings list (or reset Episode/Song rating).
};

/// @struct BulkEditPatch
/// @brief Declarative batch patch applied across selected media entities.
struct BulkEditPatch final {
    ListEditMode genresMode{ListEditMode::NoChange};
    std::vector<std::string> genres{};
    ListEditMode tagsMode{ListEditMode::NoChange};
    std::vector<std::string> tags{};
    WatchedEdit watchedEdit{WatchedEdit::NoChange};
    bool cascadeWatchedToEpisodes{true};
    RatingEdit ratingEdit{RatingEdit::NoChange};
    std::string ratingSource{"user"};
    std::optional<RatingScore> ratingScore{};
    std::uint32_t ratingVotes{1U};
};

/// @struct BulkEditReport
/// @brief Aggregate counters returned by batch edit operations.
struct BulkEditReport final {
    std::size_t itemsEvaluated{0U};
    std::size_t itemsModified{0U};
    std::size_t fieldsChanged{0U};
};

/// @class BulkMetadataEditor
/// @brief Applies validated, ASCII-normalized metadata patches to media entities.
class BulkMetadataEditor final {
public:
    /// @brief Check whether a BulkEditPatch would make zero changes.
    /// @details Zero heap allocations (CERT ERR55-CPP).
    /// @param[in] patch Patch to inspect.
    /// @return True if all edit modes are NoChange (or Set without a ratingScore).
    [[nodiscard]] static bool isNoOp(const BulkEditPatch& patch) noexcept;

    /// @brief Parse a comma- or semicolon-delimited string into trimmed, deduplicated tokens.
    /// @param[in] csv Raw UTF-8 token list.
    /// @return Deduplicated non-empty tokens preserving first-seen casing and order.
    [[nodiscard]] static std::vector<std::string> parseTokenList(std::string_view csv);

    /// @brief Apply a BulkEditPatch to a single Movie entity.
    /// @param[in,out] movie Target movie to mutate.
    /// @param[in] patch Patch to apply.
    /// @param[out] outFields Number of distinct fields changed on this movie.
    /// @return True if at least one field changed.
    [[nodiscard]] static bool applyMovie(Movie& movie,
                                         const BulkEditPatch& patch,
                                         std::size_t& outFields);

    /// @brief Apply a BulkEditPatch to a single TvShow (and optionally its episodes).
    /// @param[in,out] show Target TV show to mutate.
    /// @param[in] patch Patch to apply.
    /// @param[out] outFields Number of distinct fields changed.
    /// @return True if at least one field changed.
    [[nodiscard]] static bool applyShow(TvShow& show,
                                        const BulkEditPatch& patch,
                                        std::size_t& outFields);

    /// @brief Apply a BulkEditPatch to a single Episode entity.
    /// @param[in,out] episode Target episode to mutate.
    /// @param[in] patch Patch to apply.
    /// @param[out] outFields Number of distinct fields changed.
    /// @return True if at least one field changed.
    [[nodiscard]] static bool applyEpisode(Episode& episode,
                                           const BulkEditPatch& patch,
                                           std::size_t& outFields);

    /// @brief Apply a BulkEditPatch to a single Song entity.
    /// @param[in,out] song Target song to mutate.
    /// @param[in] patch Patch to apply.
    /// @param[out] outFields Number of distinct fields changed.
    /// @return True if at least one field changed.
    [[nodiscard]] static bool applySong(Song& song,
                                        const BulkEditPatch& patch,
                                        std::size_t& outFields);

    /// @brief Apply a BulkEditPatch to selected Movie indices (bounds-checked & deduplicated).
    [[nodiscard]] static BulkEditReport applyMovies(
        std::vector<Movie>& movies,
        const std::vector<std::size_t>& indices,
        const BulkEditPatch& patch);

    /// @brief Apply a BulkEditPatch to selected TvShow indices (bounds-checked & deduplicated).
    [[nodiscard]] static BulkEditReport applyShows(
        std::vector<TvShow>& shows,
        const std::vector<std::size_t>& indices,
        const BulkEditPatch& patch);

    /// @brief Apply a BulkEditPatch to selected Song indices (bounds-checked & deduplicated).
    [[nodiscard]] static BulkEditReport applySongs(
        std::vector<Song>& songs,
        const std::vector<std::size_t>& indices,
        const BulkEditPatch& patch);
};

} // namespace tfm::media
