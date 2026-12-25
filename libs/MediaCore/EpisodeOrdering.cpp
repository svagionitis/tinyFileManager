/// @file EpisodeOrdering.cpp
/// @brief Implementation of zero-Qt EpisodeOrdering comparison and collision-safe remapper.
#include "EpisodeOrdering.h"

#include <cstdint>

#include <algorithm>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::media {

namespace {

[[nodiscard]] std::uint32_t packKey(std::uint16_t season, std::uint16_t episode) noexcept {
    return (static_cast<std::uint32_t>(season) << 16U) | static_cast<std::uint32_t>(episode);
}

[[nodiscard]] std::map<std::uint32_t, EpisodeGroupEntry> buildEntryMap(const EpisodeGroup& group) {
    std::map<std::uint32_t, EpisodeGroupEntry> map{};
    for (const EpisodeGroupEntry& e : group.entries) {
        map[packKey(e.sourceSeason, e.sourceEpisode)] = e;
    }
    return map;
}

} // namespace

std::string_view EpisodeOrdering::orderSlug(EpisodeOrder order) noexcept {
    switch (order) {
        case EpisodeOrder::Aired:
            return "aired";
        case EpisodeOrder::Dvd:
            return "dvd";
        case EpisodeOrder::Absolute:
            return "absolute";
        case EpisodeOrder::Streaming:
            return "streaming";
        case EpisodeOrder::Digital:
            return "digital";
    }
    return "aired";
}

bool EpisodeOrdering::parseOrder(std::string_view slug, EpisodeOrder& outOrder) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "aired")) {
        outOrder = EpisodeOrder::Aired;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "dvd")) {
        outOrder = EpisodeOrder::Dvd;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "absolute")) {
        outOrder = EpisodeOrder::Absolute;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "streaming")) {
        outOrder = EpisodeOrder::Streaming;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(slug, "digital")) {
        outOrder = EpisodeOrder::Digital;
        return true;
    }
    return false;
}

std::vector<EpisodeOrderDiff> EpisodeOrdering::compareOrders(const TvShow& localShow,
                                                             const EpisodeGroup& group) {
    const auto map{buildEntryMap(group)};
    std::vector<EpisodeOrderDiff> diffs{};

    for (const Season& season : localShow.seasons) {
        for (const Episode& ep : season.episodes) {
            EpisodeOrderDiff d{};
            d.title = ep.title;
            d.sourceSeason = ep.seasonNumber;
            d.sourceEpisode = ep.episodeNumber;

            const auto it{map.find(packKey(ep.seasonNumber, ep.episodeNumber))};
            if (it != map.end()) {
                d.targetSeason = it->second.targetSeason;
                d.targetEpisode = it->second.targetEpisode;
                d.changed = (d.targetSeason != d.sourceSeason) ||
                            (d.targetEpisode != d.sourceEpisode);
            } else {
                d.targetSeason = ep.seasonNumber;
                d.targetEpisode = ep.episodeNumber;
                d.changed = false;
            }
            diffs.push_back(std::move(d));
        }
    }
    return diffs;
}

bool EpisodeOrdering::remapShow(const TvShow& localShow,
                                const EpisodeGroup& group,
                                TvShow& outShow) {
    const auto map{buildEntryMap(group)};
    std::set<std::uint32_t> targetSeen{};
    std::map<std::uint16_t, std::vector<Episode>> buckets{};

    for (const Season& season : localShow.seasons) {
        for (const Episode& ep : season.episodes) {
            Episode copy{ep};
            const auto it{map.find(packKey(ep.seasonNumber, ep.episodeNumber))};
            if (it != map.end()) {
                copy.seasonNumber = it->second.targetSeason;
                copy.episodeNumber = it->second.targetEpisode;
            }
            const std::uint32_t targetKey{packKey(copy.seasonNumber, copy.episodeNumber)};
            if (!targetSeen.insert(targetKey).second) {
                return false;
            }
            buckets[copy.seasonNumber].push_back(std::move(copy));
        }
    }

    TvShow rebuilt{localShow};
    rebuilt.seasons.clear();
    for (auto& kv : buckets) {
        Season s{};
        s.seasonNumber = kv.first;
        std::sort(kv.second.begin(), kv.second.end(),
                  [](const Episode& a, const Episode& b) {
                      return a.episodeNumber < b.episodeNumber;
                  });
        s.episodes = std::move(kv.second);
        rebuilt.seasons.push_back(std::move(s));
    }

    outShow = std::move(rebuilt);
    return true;
}

} // namespace tfm::media
