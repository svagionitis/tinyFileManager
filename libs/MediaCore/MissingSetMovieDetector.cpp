/// @file MissingSetMovieDetector.cpp
/// @brief Implementation of zero-Qt MissingSetMovieDetector.
#include "MissingSetMovieDetector.h"

#include <cstdint>

#include <algorithm>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::string lowerAsciiStr(std::string_view sv) {
    std::string out{};
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    return out;
}

[[nodiscard]] std::string findTmdbId(const Movie& m) {
    for (const ExternalId& eid : m.externalIds) {
        if (eid.provider == ExternalProvider::Tmdb && !eid.id.empty()) {
            return lowerAsciiStr(eid.id);
        }
    }
    return {};
}

[[nodiscard]] std::string titleYearKey(const Movie& m) {
    std::string key{lowerAsciiStr(m.title)};
    if (m.year.has_value()) {
        key.push_back('\x1f');
        key.append(std::to_string(m.year->value()));
    }
    return key;
}

} // namespace

std::vector<Movie> MissingSetMovieDetector::detect(
    const std::vector<Movie>& localMovies,
    const std::vector<Movie>& collectionMovies,
    const MissingSetMovieOpts& opts) {
    std::set<std::string> localTmdbIds{};
    std::set<std::string> localTitleYears{};

    for (const Movie& lm : localMovies) {
        const std::string tmdb{findTmdbId(lm)};
        if (!tmdb.empty()) {
            localTmdbIds.insert(tmdb);
        }
        if (!lm.title.empty()) {
            localTitleYears.insert(titleYearKey(lm));
        }
    }

    std::set<std::string> seenMissing{};
    std::vector<Movie> missing{};
    for (const Movie& cand : collectionMovies) {
        if (cand.title.empty()) {
            continue;
        }
        if (!opts.includeUnreleased && opts.currentYear > 0U &&
            cand.year.has_value() && cand.year->value() > opts.currentYear) {
            continue;
        }
        const std::string tmdb{findTmdbId(cand)};
        if (!tmdb.empty()) {
            if (localTmdbIds.count(tmdb) > 0U) {
                continue;
            }
            if (!seenMissing.insert("id:" + tmdb).second) {
                continue;
            }
        } else {
            const std::string ty{titleYearKey(cand)};
            if (localTitleYears.count(ty) > 0U) {
                continue;
            }
            if (!seenMissing.insert("ty:" + ty).second) {
                continue;
            }
        }
        missing.push_back(cand);
    }

    std::sort(missing.begin(), missing.end(), [](const Movie& a, const Movie& b) {
        const auto ya{a.year.has_value() ? a.year->value() : 0U};
        const auto yb{b.year.has_value() ? b.year->value() : 0U};
        if (ya != yb) {
            return ya < yb;
        }
        return lowerAsciiStr(a.title) < lowerAsciiStr(b.title);
    });
    return missing;
}

} // namespace tfm::media
