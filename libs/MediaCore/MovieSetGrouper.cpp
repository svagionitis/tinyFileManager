/// @file MovieSetGrouper.cpp
/// @brief Implementation of zero-Qt MovieSetGrouper.
#include "MovieSetGrouper.h"

#include <cstddef>

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "MediaEntities.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::string trimCopy(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' ||
                           sv.front() == '\n')) {
        sv.remove_prefix(1U);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' ||
                           sv.back() == '\n')) {
        sv.remove_suffix(1U);
    }
    return std::string{sv};
}

[[nodiscard]] std::string lowerAscii(std::string_view sv) {
    std::string out{};
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    return out;
}

} // namespace

std::vector<MovieSetGroup> MovieSetGrouper::groupMovies(
    const std::vector<Movie>& movies,
    const std::vector<MovieSet>& existingSets) {
    std::map<std::string, MovieSet> existingByKey{};
    for (const MovieSet& s : existingSets) {
        const std::string trimmed{trimCopy(s.name)};
        if (trimmed.empty()) {
            continue;
        }
        const std::string key{lowerAscii(trimmed)};
        if (existingByKey.find(key) == existingByKey.end()) {
            MovieSet copy{s};
            copy.name = trimmed;
            existingByKey.emplace(key, std::move(copy));
        }
    }

    std::map<std::string, MovieSetGroup> groupsByKey{};
    for (std::size_t i{0U}; i < movies.size(); ++i) {
        const std::string trimmed{trimCopy(movies[i].setName)};
        if (trimmed.empty()) {
            continue;
        }
        const std::string key{lowerAscii(trimmed)};
        auto it{groupsByKey.find(key)};
        if (it == groupsByKey.end()) {
            MovieSetGroup grp{};
            const auto exIt{existingByKey.find(key)};
            if (exIt != existingByKey.end()) {
                grp.set = exIt->second;
            } else {
                grp.set.name = trimmed;
            }
            it = groupsByKey.emplace(key, std::move(grp)).first;
        }
        it->second.movieIndices.push_back(i);
    }

    std::vector<MovieSetGroup> out{};
    out.reserve(groupsByKey.size());
    for (auto& kv : groupsByKey) {
        auto& idxs{kv.second.movieIndices};
        std::sort(idxs.begin(), idxs.end(), [&movies](std::size_t a, std::size_t b) {
            const auto ya{movies[a].year.has_value() ? movies[a].year->value() : 0U};
            const auto yb{movies[b].year.has_value() ? movies[b].year->value() : 0U};
            if (ya != yb) {
                return ya < yb;
            }
            return lowerAscii(movies[a].title) < lowerAscii(movies[b].title);
        });
        out.push_back(std::move(kv.second));
    }
    return out;
}

[[nodiscard]] std::string lowerAscii(std::string_view sv) {
    std::string out{};
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    return out;
}

} // namespace tfm::media
