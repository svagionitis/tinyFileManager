/// @file BulkMetadataEditor.cpp
/// @brief Implementation of pure C++17 BulkMetadataEditor with ASCII deduplication.
#include "BulkMetadataEditor.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool isAsciiSpace(char ch) noexcept {
    return (ch == ' ') || (ch == '\t') || (ch == '\r') || (ch == '\n');
}

[[nodiscard]] std::string_view trimAscii(std::string_view text) noexcept {
    while (!text.empty() && isAsciiSpace(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && isAsciiSpace(text.back())) {
        text.remove_suffix(1U);
    }
    return text;
}

[[nodiscard]] bool containsIgnoreCase(const std::vector<std::string>& list,
                                      std::string_view needle) noexcept {
    for (const std::string& item : list) {
        if (tfm::file::equalsIgnoreCase(item, needle)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::vector<std::string> normalizeList(const std::vector<std::string>& raw) {
    std::vector<std::string> out{};
    out.reserve(raw.size());
    for (const std::string& item : raw) {
        const std::string_view trimmed{trimAscii(item)};
        if (trimmed.empty()) {
            continue;
        }
        if (!containsIgnoreCase(out, trimmed)) {
            out.emplace_back(trimmed);
        }
    }
    return out;
}

[[nodiscard]] bool applyStringList(std::vector<std::string>& target,
                                   ListEditMode mode,
                                   const std::vector<std::string>& rawTokens) {
    if (mode == ListEditMode::NoChange) {
        return false;
    }

    const std::vector<std::string> tokens{normalizeList(rawTokens)};
    if (mode == ListEditMode::Add) {
        bool changed{false};
        for (const std::string& tok : tokens) {
            if (!containsIgnoreCase(target, tok)) {
                target.push_back(tok);
                changed = true;
            }
        }
        return changed;
    }

    if (mode == ListEditMode::Remove) {
        const std::size_t before{target.size()};
        target.erase(std::remove_if(target.begin(), target.end(),
                                    [&tokens](const std::string& item) {
                                        return containsIgnoreCase(tokens, item);
                                    }),
                     target.end());
        return target.size() != before;
    }

    if (mode == ListEditMode::Replace) {
        if (target == tokens) {
            return false;
        }
        target = tokens;
        return true;
    }

    return false;
}

[[nodiscard]] bool applyRatingEntries(std::vector<RatingEntry>& ratings,
                                      const BulkEditPatch& patch) {
    if (patch.ratingEdit == RatingEdit::NoChange) {
        return false;
    }
    if (patch.ratingEdit == RatingEdit::Clear) {
        if (ratings.empty()) {
            return false;
        }
        ratings.clear();
        return true;
    }
    if (!patch.ratingScore.has_value()) {
        return false;
    }

    const std::string_view srcTrim{trimAscii(patch.ratingSource)};
    const std::string source{srcTrim.empty() ? std::string{"user"} : std::string{srcTrim}};

    for (RatingEntry& entry : ratings) {
        if (tfm::file::equalsIgnoreCase(entry.source, source)) {
            const bool sameScore{
                entry.score.has_value() &&
                (entry.score->value() == patch.ratingScore->value())};
            if (sameScore && (entry.votes == patch.ratingVotes)) {
                return false;
            }
            entry.score = patch.ratingScore;
            entry.votes = patch.ratingVotes;
            return true;
        }
    }

    RatingEntry created{};
    created.source = source;
    created.score = patch.ratingScore;
    created.votes = patch.ratingVotes;
    created.isDefault = ratings.empty();
    ratings.push_back(created);
    return true;
}

[[nodiscard]] bool applySingleRating(std::optional<RatingScore>& rating,
                                     const BulkEditPatch& patch) noexcept {
    if (patch.ratingEdit == RatingEdit::NoChange) {
        return false;
    }
    if (patch.ratingEdit == RatingEdit::Clear) {
        if (!rating.has_value()) {
            return false;
        }
        rating.reset();
        return true;
    }
    if (!patch.ratingScore.has_value()) {
        return false;
    }
    if (rating.has_value() && (rating->value() == patch.ratingScore->value())) {
        return false;
    }
    rating = patch.ratingScore;
    return true;
}

} // namespace

bool BulkMetadataEditor::isNoOp(const BulkEditPatch& patch) noexcept {
    const bool ratingActive{
        (patch.ratingEdit == RatingEdit::Clear) ||
        (patch.ratingEdit == RatingEdit::Set && patch.ratingScore.has_value())};
    return (patch.genresMode == ListEditMode::NoChange) &&
           (patch.tagsMode == ListEditMode::NoChange) &&
           (patch.watchedEdit == WatchedEdit::NoChange) &&
           (!ratingActive);
}

std::vector<std::string> BulkMetadataEditor::parseTokenList(std::string_view csv) {
    std::vector<std::string> out{};
    std::size_t pos{0U};
    while (pos <= csv.size()) {
        std::size_t sep{csv.size()};
        for (std::size_t i{pos}; i < csv.size(); ++i) {
            if (csv[i] == ',' || csv[i] == ';') {
                sep = i;
                break;
            }
        }
        const std::string_view tok{trimAscii(csv.substr(pos, sep - pos))};
        if (!tok.empty() && !containsIgnoreCase(out, tok)) {
            out.emplace_back(tok);
        }
        if (sep >= csv.size()) {
            break;
        }
        pos = sep + 1U;
    }
    return out;
}

bool BulkMetadataEditor::applyMovie(Movie& movie,
                                    const BulkEditPatch& patch,
                                    std::size_t& outFields) {
    outFields = 0U;
    if (isNoOp(patch)) {
        return false;
    }
    if (applyStringList(movie.genres, patch.genresMode, patch.genres)) {
        ++outFields;
    }
    if (applyStringList(movie.tags, patch.tagsMode, patch.tags)) {
        ++outFields;
    }
    if (patch.watchedEdit == WatchedEdit::MarkWatched) {
        if (!movie.watched || movie.playCount == 0U) {
            movie.watched = true;
            if (movie.playCount == 0U) {
                movie.playCount = 1U;
            }
            ++outFields;
        }
    } else if (patch.watchedEdit == WatchedEdit::MarkUnwatched) {
        if (movie.watched || movie.playCount != 0U) {
            movie.watched = false;
            movie.playCount = 0U;
            ++outFields;
        }
    }
    if (applyRatingEntries(movie.ratings, patch)) {
        ++outFields;
    }
    return outFields > 0U;
}

bool BulkMetadataEditor::applyEpisode(Episode& episode,
                                      const BulkEditPatch& patch,
                                      std::size_t& outFields) {
    outFields = 0U;
    if (isNoOp(patch)) {
        return false;
    }
    if (patch.watchedEdit == WatchedEdit::MarkWatched && !episode.watched) {
        episode.watched = true;
        ++outFields;
    } else if (patch.watchedEdit == WatchedEdit::MarkUnwatched && episode.watched) {
        episode.watched = false;
        ++outFields;
    }
    if (applySingleRating(episode.rating, patch)) {
        ++outFields;
    }
    return outFields > 0U;
}

bool BulkMetadataEditor::applyShow(TvShow& show,
                                   const BulkEditPatch& patch,
                                   std::size_t& outFields) {
    outFields = 0U;
    if (isNoOp(patch)) {
        return false;
    }
    if (applyStringList(show.genres, patch.genresMode, patch.genres)) {
        ++outFields;
    }
    if (applyStringList(show.tags, patch.tagsMode, patch.tags)) {
        ++outFields;
    }
    if (applyRatingEntries(show.ratings, patch)) {
        ++outFields;
    }
    if (patch.cascadeWatchedToEpisodes && (patch.watchedEdit != WatchedEdit::NoChange)) {
        bool anyEpChanged{false};
        for (Season& season : show.seasons) {
            for (Episode& ep : season.episodes) {
                if (patch.watchedEdit == WatchedEdit::MarkWatched && !ep.watched) {
                    ep.watched = true;
                    anyEpChanged = true;
                } else if (patch.watchedEdit == WatchedEdit::MarkUnwatched && ep.watched) {
                    ep.watched = false;
                    anyEpChanged = true;
                }
            }
        }
        if (anyEpChanged) {
            ++outFields;
        }
    }
    return outFields > 0U;
}

bool BulkMetadataEditor::applySong(Song& song,
                                   const BulkEditPatch& patch,
                                   std::size_t& outFields) {
    outFields = 0U;
    if (isNoOp(patch)) {
        return false;
    }
    if (applyStringList(song.genres, patch.genresMode, patch.genres)) {
        ++outFields;
    }
    if (applyStringList(song.tags, patch.tagsMode, patch.tags)) {
        ++outFields;
    }
    if (patch.watchedEdit == WatchedEdit::MarkWatched && song.playCount == 0U) {
        song.playCount = 1U;
        ++outFields;
    } else if (patch.watchedEdit == WatchedEdit::MarkUnwatched && song.playCount != 0U) {
        song.playCount = 0U;
        ++outFields;
    }
    if (applySingleRating(song.rating, patch)) {
        ++outFields;
    }
    return outFields > 0U;
}

BulkEditReport BulkMetadataEditor::applyMovies(std::vector<Movie>& movies,
                                               const std::vector<std::size_t>& indices,
                                               const BulkEditPatch& patch) {
    BulkEditReport report{};
    if (isNoOp(patch)) {
        return report;
    }
    std::set<std::size_t> seen{};
    for (const std::size_t idx : indices) {
        if (idx >= movies.size() || !seen.insert(idx).second) {
            continue;
        }
        ++report.itemsEvaluated;
        std::size_t fields{0U};
        if (applyMovie(movies[idx], patch, fields)) {
            ++report.itemsModified;
            report.fieldsChanged += fields;
        }
    }
    return report;
}

BulkEditReport BulkMetadataEditor::applyShows(std::vector<TvShow>& shows,
                                              const std::vector<std::size_t>& indices,
                                              const BulkEditPatch& patch) {
    BulkEditReport report{};
    if (isNoOp(patch)) {
        return report;
    }
    std::set<std::size_t> seen{};
    for (const std::size_t idx : indices) {
        if (idx >= shows.size() || !seen.insert(idx).second) {
            continue;
        }
        ++report.itemsEvaluated;
        std::size_t fields{0U};
        if (applyShow(shows[idx], patch, fields)) {
            ++report.itemsModified;
            report.fieldsChanged += fields;
        }
    }
    return report;
}

BulkEditReport BulkMetadataEditor::applySongs(std::vector<Song>& songs,
                                              const std::vector<std::size_t>& indices,
                                              const BulkEditPatch& patch) {
    BulkEditReport report{};
    if (isNoOp(patch)) {
        return report;
    }
    std::set<std::size_t> seen{};
    for (const std::size_t idx : indices) {
        if (idx >= songs.size() || !seen.insert(idx).second) {
            continue;
        }
        ++report.itemsEvaluated;
        std::size_t fields{0U};
        if (applySong(songs[idx], patch, fields)) {
            ++report.itemsModified;
            report.fieldsChanged += fields;
        }
    }
    return report;
}

} // namespace tfm::media
