/// @file MissingEpisodeDetector.cpp
/// @brief Implementation of zero-Qt MissingEpisodeDetector diff engine.
#include "MissingEpisodeDetector.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::uint32_t packSeKey(std::uint16_t season, std::uint16_t episode) noexcept {
    return (static_cast<std::uint32_t>(season) << 16U) | static_cast<std::uint32_t>(episode);
}

[[nodiscard]] bool isEpisodeUnaired(const std::string& aired,
                                    const std::string& todayIso,
                                    bool hasValidToday) noexcept {
    if (!hasValidToday) {
        return false;
    }
    if (aired.empty()) {
        return true;
    }
    if (!isValidIsoDate(aired)) {
        return false;
    }
    return aired > todayIso;
}

} // namespace

MissingEpisodeReport MissingEpisodeDetector::detect(const TvShow& localShow,
                                                    const std::vector<Episode>& remoteEpisodes,
                                                    const MissingEpisodeOptions& opts) {
    MissingEpisodeReport report{};
    report.showTitle = localShow.title;

    const bool hasValidToday{isValidIsoDate(opts.todayIso)};

    std::set<std::uint32_t> localPresent{};
    for (const Season& season : localShow.seasons) {
        for (const Episode& ep : season.episodes) {
            if (!ep.files.empty()) {
                localPresent.insert(packSeKey(ep.seasonNumber, ep.episodeNumber));
            }
        }
    }
    report.localCount = localPresent.size();

    std::set<std::uint32_t> seenRemote{};
    for (const Episode& rem : remoteEpisodes) {
        const std::uint32_t key{packSeKey(rem.seasonNumber, rem.episodeNumber)};
        if (!seenRemote.insert(key).second) {
            continue;
        }
        ++report.remoteEvaluated;

        const bool isSpecial{rem.seasonNumber == 0U};
        if (isSpecial && !opts.includeSpecials) {
            ++report.specialsSkipped;
            continue;
        }

        const bool isUnaired{isEpisodeUnaired(rem.aired, opts.todayIso, hasValidToday)};
        if (isUnaired && !opts.includeUnaired) {
            ++report.unairedSkipped;
            continue;
        }

        if (localPresent.find(key) != localPresent.end()) {
            continue;
        }

        report.missing.push_back(MissingEpisodeEntry{
            rem.seasonNumber, rem.episodeNumber, rem.title, rem.aired, isSpecial, isUnaired});
    }

    std::sort(report.missing.begin(), report.missing.end(),
              [](const MissingEpisodeEntry& a, const MissingEpisodeEntry& b) {
                  if (a.seasonNumber != b.seasonNumber) {
                      return a.seasonNumber < b.seasonNumber;
                  }
                  return a.episodeNumber < b.episodeNumber;
              });

    return report;
}

} // namespace tfm::media
