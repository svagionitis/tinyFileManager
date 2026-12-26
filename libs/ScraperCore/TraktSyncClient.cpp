/// @file TraktSyncClient.cpp
/// @brief Implementation of Trakt.tv v2 bi-directional collection, watched, and ratings sync.
#include "TraktSyncClient.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CatalogExporter.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"
#include "RateLimiter.h"

namespace tfm::scraper {

namespace {

struct RemoteMovieEntry final {
    bool inCollection{false};
    bool watched{false};
    std::uint32_t plays{0U};
    std::uint8_t rating{0U};  // 1..10 (0 = unrated).
};

struct EpisodeKey final {
    std::string showKey{};
    std::uint16_t season{0U};
    std::uint16_t episode{0U};

    bool operator<(const EpisodeKey& o) const noexcept {
        if (showKey != o.showKey) {
            return showKey < o.showKey;
        }
        if (season != o.season) {
            return season < o.season;
        }
        return episode < o.episode;
    }
};

struct RemoteState final {
    std::map<std::string, RemoteMovieEntry> movies{};
    std::map<EpisodeKey, RemoteMovieEntry> episodes{};
    std::map<std::string, std::uint8_t> showRatings{};
};

struct PushMovieItem final {
    TraktMediaIds ids{};
    std::uint8_t rating{0U};
};

struct PushEpisodeItem final {
    TraktMediaIds showIds{};
    std::uint16_t season{0U};
    std::uint16_t episode{0U};
    std::uint8_t rating{0U};
};

[[nodiscard]] std::int64_t nowEpoch(std::int64_t overrideSec) noexcept {
    if (overrideSec > 0) {
        return overrideSec;
    }
    const auto now{std::chrono::system_clock::now().time_since_epoch()};
    return std::chrono::duration_cast<std::chrono::seconds>(now).count();
}

[[nodiscard]] std::string makeApiUrl(const TraktCredentials& creds, std::string_view endpoint) {
    std::string base{creds.apiBaseUrl.empty() ? std::string{"https://api.trakt.tv"}
                                              : creds.apiBaseUrl};
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    base.append(endpoint);
    return base;
}

[[nodiscard]] HttpRequest makeAuthReq(const TraktCredentials& creds,
                                      const TraktTokenSet& tokens,
                                      std::string_view endpoint) {
    HttpRequest req{};
    req.url = makeApiUrl(creds, endpoint);
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("trakt-api-version", "2");
    req.headers.emplace_back("trakt-api-key", creds.clientId);
    req.headers.emplace_back("Authorization", "Bearer " + tokens.accessToken);
    req.headers.emplace_back("User-Agent", "tinyFileManager/1.0");
    return req;
}

[[nodiscard]] TraktMediaIds parseIdsObj(const tfm::file::JsonValue* idsObj) {
    TraktMediaIds out{};
    if (idsObj == nullptr || !idsObj->isObject()) {
        return out;
    }
    out.imdb = std::string{idsObj->getString("imdb")};
    const tfm::file::JsonValue* tmdbV{idsObj->find("tmdb")};
    if (tmdbV != nullptr && tmdbV->isNumber() && tmdbV->numberVal > 0.0) {
        out.tmdb = std::to_string(static_cast<std::int64_t>(tmdbV->numberVal));
    } else if (tmdbV != nullptr && tmdbV->isString()) {
        out.tmdb = tmdbV->stringVal;
    }
    const tfm::file::JsonValue* tvdbV{idsObj->find("tvdb")};
    if (tvdbV != nullptr && tvdbV->isNumber() && tvdbV->numberVal > 0.0) {
        out.tvdb = std::to_string(static_cast<std::int64_t>(tvdbV->numberVal));
    } else if (tvdbV != nullptr && tvdbV->isString()) {
        out.tvdb = tvdbV->stringVal;
    }
    const tfm::file::JsonValue* traktV{idsObj->find("trakt")};
    if (traktV != nullptr && traktV->isNumber() && traktV->numberVal > 0.0) {
        out.trakt = std::to_string(static_cast<std::int64_t>(traktV->numberVal));
    } else if (traktV != nullptr && traktV->isString()) {
        out.trakt = traktV->stringVal;
    }
    return out;
}

void collectLookupKeys(const TraktMediaIds& ids, std::vector<std::string>& keys) {
    if (!ids.imdb.empty()) {
        keys.push_back("imdb:" + ids.imdb);
    }
    if (!ids.tmdb.empty()) {
        keys.push_back("tmdb:" + ids.tmdb);
    }
    if (!ids.tvdb.empty()) {
        keys.push_back("tvdb:" + ids.tvdb);
    }
    if (!ids.trakt.empty()) {
        keys.push_back("trakt:" + ids.trakt);
    }
}

[[nodiscard]] const RemoteMovieEntry* findMovieRemote(const RemoteState& remote,
                                                      const TraktMediaIds& ids) {
    std::vector<std::string> keys{};
    collectLookupKeys(ids, keys);
    for (const std::string& k : keys) {
        const auto it{remote.movies.find(k)};
        if (it != remote.movies.end()) {
            return &it->second;
        }
    }
    return nullptr;
}

[[nodiscard]] const RemoteMovieEntry* findEpisodeRemote(const RemoteState& remote,
                                                        const TraktMediaIds& showIds,
                                                        std::uint16_t season,
                                                        std::uint16_t episode) {
    std::vector<std::string> keys{};
    collectLookupKeys(showIds, keys);
    for (const std::string& k : keys) {
        const auto it{remote.episodes.find(EpisodeKey{k, season, episode})};
        if (it != remote.episodes.end()) {
            return &it->second;
        }
    }
    return nullptr;
}

[[nodiscard]] std::uint8_t extractLocalRating(const std::vector<tfm::media::RatingEntry>& ratings) noexcept {
    const tfm::media::RatingEntry* fallback{nullptr};
    for (const tfm::media::RatingEntry& r : ratings) {
        if (!r.score.has_value()) {
            continue;
        }
        if (tfm::file::equalsIgnoreCase(r.source, "trakt")) {
            const long rounded{std::lround(static_cast<double>(r.score->value()))};
            if (rounded >= 1 && rounded <= 10) {
                return static_cast<std::uint8_t>(rounded);
            }
        }
        if (r.isDefault && fallback == nullptr) {
            fallback = &r;
        }
    }
    if (fallback != nullptr && fallback->score.has_value()) {
        const long rounded{std::lround(static_cast<double>(fallback->score->value()))};
        if (rounded >= 1 && rounded <= 10) {
            return static_cast<std::uint8_t>(rounded);
        }
    }
    return 0U;
}

void upsertTraktRating(std::vector<tfm::media::RatingEntry>& ratings, std::uint8_t scoreInt) {
    if (scoreInt < 1U || scoreInt > 10U) {
        return;
    }
    const auto score{tfm::media::RatingScore::create(static_cast<float>(scoreInt))};
    if (!score.has_value()) {
        return;
    }
    for (tfm::media::RatingEntry& r : ratings) {
        if (tfm::file::equalsIgnoreCase(r.source, "trakt")) {
            r.score = score;
            r.votes = 1U;
            return;
        }
    }
    tfm::media::RatingEntry entry{};
    entry.source = "trakt";
    entry.score = score;
    entry.votes = 1U;
    entry.isDefault = ratings.empty();
    ratings.push_back(std::move(entry));
}

void appendIdsJson(std::string& out, const TraktMediaIds& ids) {
    out.append("\"ids\":{");
    bool first{true};
    auto addStr = [&](std::string_view k, const std::string& v) {
        if (v.empty()) {
            return;
        }
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.push_back('"');
        out.append(k);
        out.append("\":\"");
        out.append(tfm::media::CatalogExporter::escapeJson(v));
        out.push_back('"');
    };
    auto addNumOrStr = [&](std::string_view k, const std::string& v) {
        if (v.empty()) {
            return;
        }
        bool digitsOnly{true};
        for (const char ch : v) {
            if (!tfm::file::isAsciiDigit(ch)) {
                digitsOnly = false;
                break;
            }
        }
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.push_back('"');
        out.append(k);
        out.append("\":");
        if (digitsOnly) {
            out.append(v);
        } else {
            out.push_back('"');
            out.append(tfm::media::CatalogExporter::escapeJson(v));
            out.push_back('"');
        }
    };
    addStr("imdb", ids.imdb);
    addNumOrStr("tmdb", ids.tmdb);
    addNumOrStr("tvdb", ids.tvdb);
    addNumOrStr("trakt", ids.trakt);
    out.push_back('}');
}

[[nodiscard]] bool fetchJsonArray(IHttpClient& http,
                                  RateLimiter* limiter,
                                  const TraktCredentials& creds,
                                  const TraktTokenSet& tokens,
                                  std::string_view endpoint,
                                  tfm::file::JsonValue& outArray,
                                  TraktAuthStatus& outStatus) {
    if (limiter != nullptr && !limiter->tryAcquire("trakt")) {
        outStatus = TraktAuthStatus::SlowDown;
        return false;
    }
    HttpResponse resp{};
    if (!http.get(makeAuthReq(creds, tokens, endpoint), resp) || resp.statusCode == 0U) {
        outStatus = TraktAuthStatus::NetworkError;
        return false;
    }
    if (resp.statusCode == 401U || resp.statusCode == 403U) {
        outStatus = TraktAuthStatus::InvalidCredentials;
        return false;
    }
    if (resp.statusCode == 429U) {
        if (limiter != nullptr) {
            limiter->notifyRateLimited("trakt", resp.retryAfterSec * 1000U);
        }
        outStatus = TraktAuthStatus::SlowDown;
        return false;
    }
    if (resp.statusCode != 200U) {
        outStatus = TraktAuthStatus::NetworkError;
        return false;
    }
    if (tfm::file::JsonLite::parse(resp.body, outArray) != tfm::file::JsonError::Ok || !outArray.isArray()) {
        outStatus = TraktAuthStatus::ParseError;
        return false;
    }
    outStatus = TraktAuthStatus::Ok;
    return true;
}

[[nodiscard]] bool postSyncBatch(IHttpClient& http,
                                 RateLimiter* limiter,
                                 const TraktCredentials& creds,
                                 const TraktTokenSet& tokens,
                                 std::string_view endpoint,
                                 const std::vector<PushMovieItem>& movies,
                                 const std::vector<PushEpisodeItem>& episodes,
                                 std::size_t maxBatch,
                                 bool includeRating,
                                 const tfm::file::CancelToken& cancel,
                                 TraktAuthStatus& outStatus) {
    const std::size_t cap{(maxBatch == 0U) ? 200U : maxBatch};

    // Push movies in bounded chunks.
    for (std::size_t offset{0U}; offset < movies.size(); offset += cap) {
        if (cancel.isCanceled()) {
            return false;
        }
        const std::size_t end{((offset + cap) < movies.size()) ? (offset + cap) : movies.size()};
        std::string body{"{\"movies\":["};
        for (std::size_t i{offset}; i < end; ++i) {
            if (i > offset) {
                body.push_back(',');
            }
            body.push_back('{');
            if (includeRating && movies[i].rating >= 1U && movies[i].rating <= 10U) {
                body.append("\"rating\":");
                body.append(std::to_string(movies[i].rating));
                body.push_back(',');
            }
            appendIdsJson(body, movies[i].ids);
            body.push_back('}');
        }
        body.append("]}");
        if (limiter != nullptr && !limiter->tryAcquire("trakt")) {
            outStatus = TraktAuthStatus::SlowDown;
            return false;
        }
        HttpResponse resp{};
        if (!http.post(makeAuthReq(creds, tokens, endpoint), body, resp) || resp.statusCode == 0U) {
            outStatus = TraktAuthStatus::NetworkError;
            return false;
        }
        if (resp.statusCode == 401U || resp.statusCode == 403U) {
            outStatus = TraktAuthStatus::InvalidCredentials;
            return false;
        }
        if (resp.statusCode == 429U) {
            if (limiter != nullptr) {
                limiter->notifyRateLimited("trakt", resp.retryAfterSec * 1000U);
            }
            outStatus = TraktAuthStatus::SlowDown;
            return false;
        }
        if (resp.statusCode != 200U && resp.statusCode != 201U) {
            outStatus = TraktAuthStatus::NetworkError;
            return false;
        }
    }

    // Group episodes by show and push in bounded chunks.
    for (std::size_t offset{0U}; offset < episodes.size(); offset += cap) {
        if (cancel.isCanceled()) {
            return false;
        }
        const std::size_t end{((offset + cap) < episodes.size()) ? (offset + cap) : episodes.size()};
        std::string body{"{\"shows\":["};
        for (std::size_t i{offset}; i < end; ++i) {
            if (i > offset) {
                body.push_back(',');
            }
            body.push_back('{');
            appendIdsJson(body, episodes[i].showIds);
            body.append(",\"seasons\":[{\"number\":");
            body.append(std::to_string(episodes[i].season));
            body.append(",\"episodes\":[{\"number\":");
            body.append(std::to_string(episodes[i].episode));
            if (includeRating && episodes[i].rating >= 1U && episodes[i].rating <= 10U) {
                body.append(",\"rating\":");
                body.append(std::to_string(episodes[i].rating));
            }
            body.append("}]}]}");
        }
        body.append("]}");
        if (limiter != nullptr && !limiter->tryAcquire("trakt")) {
            outStatus = TraktAuthStatus::SlowDown;
            return false;
        }
        HttpResponse resp{};
        if (!http.post(makeAuthReq(creds, tokens, endpoint), body, resp) || resp.statusCode == 0U) {
            outStatus = TraktAuthStatus::NetworkError;
            return false;
        }
        if (resp.statusCode == 401U || resp.statusCode == 403U) {
            outStatus = TraktAuthStatus::InvalidCredentials;
            return false;
        }
        if (resp.statusCode == 429U) {
            if (limiter != nullptr) {
                limiter->notifyRateLimited("trakt", resp.retryAfterSec * 1000U);
            }
            outStatus = TraktAuthStatus::SlowDown;
            return false;
        }
        if (resp.statusCode != 200U && resp.statusCode != 201U) {
            outStatus = TraktAuthStatus::NetworkError;
            return false;
        }
    }
    outStatus = TraktAuthStatus::Ok;
    return true;
}

} // namespace

std::string TraktMediaIds::primaryKey() const {
    if (!imdb.empty()) {
        return "imdb:" + imdb;
    }
    if (!tmdb.empty()) {
        return "tmdb:" + tmdb;
    }
    if (!tvdb.empty()) {
        return "tvdb:" + tvdb;
    }
    if (!trakt.empty()) {
        return "trakt:" + trakt;
    }
    return std::string{};
}

TraktMediaIds TraktMediaIds::fromExternalIds(const std::vector<tfm::media::ExternalId>& ids) {
    TraktMediaIds out{};
    for (const tfm::media::ExternalId& e : ids) {
        if (e.id.empty()) {
            continue;
        }
        if (e.provider == tfm::media::ExternalProvider::Imdb && out.imdb.empty()) {
            out.imdb = e.id;
        } else if (e.provider == tfm::media::ExternalProvider::Tmdb && out.tmdb.empty()) {
            out.tmdb = e.id;
        } else if (e.provider == tfm::media::ExternalProvider::Tvdb && out.tvdb.empty()) {
            out.tvdb = e.id;
        } else if (e.provider == tfm::media::ExternalProvider::Trakt && out.trakt.empty()) {
            out.trakt = e.id;
        }
    }
    return out;
}

std::string TraktSyncReport::formatSummary() const {
    std::string out{dryRun ? "Trakt dry-run: " : "Trakt sync: "};
    out.append("matched=");
    out.append(std::to_string(moviesMatched));
    out.append("m/");
    out.append(std::to_string(episodesMatched));
    out.append("ep, pushedColl=");
    out.append(std::to_string(pushedCollection));
    out.append(", watched(pull=");
    out.append(std::to_string(pulledWatched));
    out.append(",push=");
    out.append(std::to_string(pushedWatched));
    out.append("), ratings(pull=");
    out.append(std::to_string(pulledRatings));
    out.append(",push=");
    out.append(std::to_string(pushedRatings));
    out.append(")");
    return out;
}

TraktSyncClient::TraktSyncClient(IHttpClient& http, RateLimiter* limiter) noexcept
    : http_{http}, limiter_{limiter} {}

std::string_view TraktSyncClient::directionSlug(TraktSyncDirection dir) noexcept {
    switch (dir) {
        case TraktSyncDirection::Both:
            return "both";
        case TraktSyncDirection::PullOnly:
            return "pull";
        case TraktSyncDirection::PushOnly:
            return "push";
    }
    return "both";
}

bool TraktSyncClient::parseDirection(std::string_view text, TraktSyncDirection& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "both")) {
        out = TraktSyncDirection::Both;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "pull") || tfm::file::equalsIgnoreCase(text, "pull-only")) {
        out = TraktSyncDirection::PullOnly;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "push") || tfm::file::equalsIgnoreCase(text, "push-only")) {
        out = TraktSyncDirection::PushOnly;
        return true;
    }
    return false;
}

std::string_view TraktSyncClient::conflictSlug(TraktConflictPolicy policy) noexcept {
    switch (policy) {
        case TraktConflictPolicy::MergePreferWatched:
            return "merge";
        case TraktConflictPolicy::RemoteWins:
            return "remote";
        case TraktConflictPolicy::LocalWins:
            return "local";
    }
    return "merge";
}

bool TraktSyncClient::parseConflict(std::string_view text, TraktConflictPolicy& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "merge") ||
        tfm::file::equalsIgnoreCase(text, "merge-prefer-watched")) {
        out = TraktConflictPolicy::MergePreferWatched;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "remote") ||
        tfm::file::equalsIgnoreCase(text, "remote-wins")) {
        out = TraktConflictPolicy::RemoteWins;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "local") ||
        tfm::file::equalsIgnoreCase(text, "local-wins")) {
        out = TraktConflictPolicy::LocalWins;
        return true;
    }
    return false;
}

bool TraktSyncClient::syncLibrary(const TraktCredentials& creds,
                                  TraktTokenSet& tokens,
                                  std::vector<tfm::media::Movie>& movies,
                                  std::vector<tfm::media::TvShow>& shows,
                                  const TraktSyncOptions& opts,
                                  const tfm::file::CancelToken& cancel,
                                  TraktSyncReport& outReport) const {
    outReport = TraktSyncReport{};
    outReport.dryRun = opts.dryRun;

    if (creds.clientId.empty() || !tokens.isValid()) {
        outReport.authStatus = TraktAuthStatus::InvalidCredentials;
        outReport.errorMessage = "Trakt credentials or access token missing";
        return false;
    }

    // 1. Auto-refresh expiring token before issuing sync calls.
    const std::int64_t nowSec{nowEpoch(opts.nowEpochSec)};
    if (tokens.needsRefresh(nowSec)) {
        TraktAuthClient authClient{http_};
        TraktTokenSet refreshed{};
        const TraktAuthStatus st{authClient.refreshAccessToken(creds, tokens, refreshed)};
        if (st != TraktAuthStatus::Ok) {
            outReport.authStatus = st;
            outReport.errorMessage = "Trakt token refresh failed";
            return false;
        }
        tokens = std::move(refreshed);
        outReport.tokenRefreshed = true;
    }

    if (cancel.isCanceled()) {
        outReport.canceled = true;
        return false;
    }

    // 2. Pull remote Trakt state (collection, watched, ratings).
    RemoteState remote{};
    TraktAuthStatus st{TraktAuthStatus::Ok};

    auto indexMovieEntry = [&](const TraktMediaIds& ids, auto&& updater) {
        std::vector<std::string> keys{};
        collectLookupKeys(ids, keys);
        for (const std::string& k : keys) {
            updater(remote.movies[k]);
        }
    };
    auto indexEpEntry = [&](const TraktMediaIds& showIds, std::uint16_t s, std::uint16_t e,
                            auto&& updater) {
        std::vector<std::string> keys{};
        collectLookupKeys(showIds, keys);
        for (const std::string& k : keys) {
            updater(remote.episodes[EpisodeKey{k, s, e}]);
        }
    };

    if (opts.syncCollection) {
        tfm::file::JsonValue arr{};
        if (!fetchJsonArray(http_, limiter_, creds, tokens, "/sync/collection/movies", arr, st)) {
            outReport.authStatus = st;
            outReport.errorMessage = "Failed to fetch Trakt movie collection";
            return false;
        }
        for (const tfm::file::JsonValue& item : arr.arrayVal) {
            const tfm::file::JsonValue* mv{item.find("movie")};
            const TraktMediaIds ids{parseIdsObj(mv != nullptr ? mv->find("ids") : nullptr)};
            indexMovieEntry(ids, [](RemoteMovieEntry& e) { e.inCollection = true; });
        }
        if (cancel.isCanceled()) {
            outReport.canceled = true;
            return false;
        }
        tfm::file::JsonValue showArr{};
        if (!fetchJsonArray(http_, limiter_, creds, tokens, "/sync/collection/shows", showArr, st)) {
            outReport.authStatus = st;
            outReport.errorMessage = "Failed to fetch Trakt show collection";
            return false;
        }
        for (const tfm::file::JsonValue& item : showArr.arrayVal) {
            const tfm::file::JsonValue* sh{item.find("show")};
            const TraktMediaIds showIds{parseIdsObj(sh != nullptr ? sh->find("ids") : nullptr)};
            const tfm::file::JsonValue* seasons{item.find("seasons")};
            if (seasons == nullptr || !seasons->isArray()) {
                continue;
            }
            for (const tfm::file::JsonValue& sea : seasons->arrayVal) {
                const std::int64_t sNum{sea.getInt64("number", -1)};
                const tfm::file::JsonValue* eps{sea.find("episodes")};
                if (sNum < 0 || sNum > 9999 || eps == nullptr || !eps->isArray()) {
                    continue;
                }
                for (const tfm::file::JsonValue& ep : eps->arrayVal) {
                    const std::int64_t eNum{ep.getInt64("number", -1)};
                    if (eNum < 0 || eNum > 9999) {
                        continue;
                    }
                    indexEpEntry(showIds, static_cast<std::uint16_t>(sNum),
                                 static_cast<std::uint16_t>(eNum),
                                 [](RemoteMovieEntry& e) { e.inCollection = true; });
                }
            }
        }
    }

    if (opts.syncWatched) {
        if (cancel.isCanceled()) {
            outReport.canceled = true;
            return false;
        }
        tfm::file::JsonValue arr{};
        if (!fetchJsonArray(http_, limiter_, creds, tokens, "/sync/watched/movies", arr, st)) {
            outReport.authStatus = st;
            outReport.errorMessage = "Failed to fetch Trakt watched movies";
            return false;
        }
        for (const tfm::file::JsonValue& item : arr.arrayVal) {
            const tfm::file::JsonValue* mv{item.find("movie")};
            const TraktMediaIds ids{parseIdsObj(mv != nullptr ? mv->find("ids") : nullptr)};
            const std::int64_t plays{item.getInt64("plays", 1)};
            const std::uint32_t pCount{(plays > 0) ? static_cast<std::uint32_t>(plays) : 1U};
            indexMovieEntry(ids, [pCount](RemoteMovieEntry& e) {
                e.watched = true;
                if (pCount > e.plays) {
                    e.plays = pCount;
                }
            });
        }
        if (cancel.isCanceled()) {
            outReport.canceled = true;
            return false;
        }
        tfm::file::JsonValue showArr{};
        if (!fetchJsonArray(http_, limiter_, creds, tokens, "/sync/watched/shows", showArr, st)) {
            outReport.authStatus = st;
            outReport.errorMessage = "Failed to fetch Trakt watched shows";
            return false;
        }
        for (const tfm::file::JsonValue& item : showArr.arrayVal) {
            const tfm::file::JsonValue* sh{item.find("show")};
            const TraktMediaIds showIds{parseIdsObj(sh != nullptr ? sh->find("ids") : nullptr)};
            const tfm::file::JsonValue* seasons{item.find("seasons")};
            if (seasons == nullptr || !seasons->isArray()) {
                continue;
            }
            for (const tfm::file::JsonValue& sea : seasons->arrayVal) {
                const std::int64_t sNum{sea.getInt64("number", -1)};
                const tfm::file::JsonValue* eps{sea.find("episodes")};
                if (sNum < 0 || sNum > 9999 || eps == nullptr || !eps->isArray()) {
                    continue;
                }
                for (const tfm::file::JsonValue& ep : eps->arrayVal) {
                    const std::int64_t eNum{ep.getInt64("number", -1)};
                    if (eNum < 0 || eNum > 9999) {
                        continue;
                    }
                    const std::int64_t plays{ep.getInt64("plays", 1)};
                    const std::uint32_t pCount{(plays > 0) ? static_cast<std::uint32_t>(plays) : 1U};
                    indexEpEntry(showIds, static_cast<std::uint16_t>(sNum),
                                 static_cast<std::uint16_t>(eNum),
                                 [pCount](RemoteMovieEntry& e) {
                                     e.watched = true;
                                     if (pCount > e.plays) {
                                         e.plays = pCount;
                                     }
                                 });
                }
            }
        }
    }

    if (opts.syncRatings) {
        if (cancel.isCanceled()) {
            outReport.canceled = true;
            return false;
        }
        tfm::file::JsonValue arr{};
        if (!fetchJsonArray(http_, limiter_, creds, tokens, "/sync/ratings/movies", arr, st)) {
            outReport.authStatus = st;
            outReport.errorMessage = "Failed to fetch Trakt movie ratings";
            return false;
        }
        for (const tfm::file::JsonValue& item : arr.arrayVal) {
            const std::int64_t r{item.getInt64("rating", 0)};
            if (r < 1 || r > 10) {
                continue;
            }
            const tfm::file::JsonValue* mv{item.find("movie")};
            const TraktMediaIds ids{parseIdsObj(mv != nullptr ? mv->find("ids") : nullptr)};
            const std::uint8_t score{static_cast<std::uint8_t>(r)};
            indexMovieEntry(ids, [score](RemoteMovieEntry& e) { e.rating = score; });
        }
    }

    // 3. Compute bi-directional deltas across movies and episodes.
    const bool allowPull{opts.direction == TraktSyncDirection::Both ||
                         opts.direction == TraktSyncDirection::PullOnly};
    const bool allowPush{opts.direction == TraktSyncDirection::Both ||
                         opts.direction == TraktSyncDirection::PushOnly};

    std::vector<PushMovieItem> pushCollMovies{};
    std::vector<PushMovieItem> pushWatchedMovies{};
    std::vector<PushMovieItem> pushRatingMovies{};
    std::vector<PushEpisodeItem> pushCollEps{};
    std::vector<PushEpisodeItem> pushWatchedEps{};

    for (tfm::media::Movie& m : movies) {
        const TraktMediaIds ids{TraktMediaIds::fromExternalIds(m.externalIds)};
        if (!ids.any()) {
            ++outReport.unmatchedLocal;
            continue;
        }
        const RemoteMovieEntry* rem{findMovieRemote(remote, ids)};
        if (rem != nullptr) {
            ++outReport.moviesMatched;
        }
        const bool remColl{(rem != nullptr) && rem->inCollection};
        const bool remWatched{(rem != nullptr) && rem->watched};
        const std::uint32_t remPlays{(rem != nullptr) ? rem->plays : 0U};
        const std::uint8_t remRating{(rem != nullptr) ? rem->rating : std::uint8_t{0U}};

        if (opts.syncCollection && allowPush && !remColl) {
            pushCollMovies.push_back(PushMovieItem{ids, 0U});
            ++outReport.pushedCollection;
        }

        if (opts.syncWatched) {
            if (opts.conflictPolicy == TraktConflictPolicy::MergePreferWatched) {
                if (allowPull && remWatched && (!m.watched || remPlays > m.playCount)) {
                    if (!opts.dryRun) {
                        m.watched = true;
                        if (remPlays > m.playCount) {
                            m.playCount = remPlays;
                        }
                    }
                    ++outReport.pulledWatched;
                }
                if (allowPush && m.watched && !remWatched) {
                    pushWatchedMovies.push_back(PushMovieItem{ids, 0U});
                    ++outReport.pushedWatched;
                }
            } else if (opts.conflictPolicy == TraktConflictPolicy::RemoteWins) {
                if (allowPull && (m.watched != remWatched || (remWatched && m.playCount != remPlays))) {
                    if (!opts.dryRun) {
                        m.watched = remWatched;
                        m.playCount = remWatched ? remPlays : 0U;
                    }
                    ++outReport.pulledWatched;
                }
            } else {
                // LocalWins
                if (allowPush && m.watched && !remWatched) {
                    pushWatchedMovies.push_back(PushMovieItem{ids, 0U});
                    ++outReport.pushedWatched;
                }
            }
        }

        if (opts.syncRatings) {
            const std::uint8_t localRating{extractLocalRating(m.ratings)};
            if (opts.conflictPolicy == TraktConflictPolicy::LocalWins) {
                if (allowPush && localRating > 0U && localRating != remRating) {
                    pushRatingMovies.push_back(PushMovieItem{ids, localRating});
                    ++outReport.pushedRatings;
                }
            } else {
                // RemoteWins or MergePreferWatched (remote breaks ties).
                if (allowPull && remRating > 0U && remRating != localRating) {
                    if (!opts.dryRun) {
                        upsertTraktRating(m.ratings, remRating);
                    }
                    ++outReport.pulledRatings;
                } else if (allowPush && localRating > 0U && remRating == 0U) {
                    pushRatingMovies.push_back(PushMovieItem{ids, localRating});
                    ++outReport.pushedRatings;
                }
            }
        }
    }

    for (tfm::media::TvShow& show : shows) {
        const TraktMediaIds showIds{TraktMediaIds::fromExternalIds(show.externalIds)};
        if (!showIds.any()) {
            continue;
        }
        for (tfm::media::Season& sea : show.seasons) {
            for (tfm::media::Episode& ep : sea.episodes) {
                const RemoteMovieEntry* rem{
                    findEpisodeRemote(remote, showIds, ep.seasonNumber, ep.episodeNumber)};
                if (rem != nullptr) {
                    ++outReport.episodesMatched;
                }
                const bool remColl{(rem != nullptr) && rem->inCollection};
                const bool remWatched{(rem != nullptr) && rem->watched};
                if (opts.syncCollection && allowPush && !remColl) {
                    pushCollEps.push_back(PushEpisodeItem{showIds, ep.seasonNumber, ep.episodeNumber, 0U});
                    ++outReport.pushedCollection;
                }
                if (opts.syncWatched) {
                    if (opts.conflictPolicy == TraktConflictPolicy::RemoteWins) {
                        if (allowPull && ep.watched != remWatched) {
                            if (!opts.dryRun) {
                                ep.watched = remWatched;
                            }
                            ++outReport.pulledWatched;
                        }
                    } else if (opts.conflictPolicy == TraktConflictPolicy::MergePreferWatched) {
                        if (allowPull && remWatched && !ep.watched) {
                            if (!opts.dryRun) {
                                ep.watched = true;
                            }
                            ++outReport.pulledWatched;
                        }
                        if (allowPush && ep.watched && !remWatched) {
                            pushWatchedEps.push_back(
                                PushEpisodeItem{showIds, ep.seasonNumber, ep.episodeNumber, 0U});
                            ++outReport.pushedWatched;
                        }
                    } else if (allowPush && ep.watched && !remWatched) {
                        pushWatchedEps.push_back(
                            PushEpisodeItem{showIds, ep.seasonNumber, ep.episodeNumber, 0U});
                        ++outReport.pushedWatched;
                    }
                }
            }
        }
    }

    // 4. Push batched updates to Trakt (skipped on dryRun or PullOnly).
    if (!opts.dryRun && allowPush) {
        if (!pushCollMovies.empty() || !pushCollEps.empty()) {
            if (!postSyncBatch(http_, limiter_, creds, tokens, "/sync/collection",
                               pushCollMovies, pushCollEps, opts.maxBatchItems, false, cancel, st)) {
                outReport.canceled = cancel.isCanceled();
                outReport.authStatus = st;
                outReport.errorMessage = "Failed to push Trakt collection";
                return false;
            }
        }
        if (!pushWatchedMovies.empty() || !pushWatchedEps.empty()) {
            if (!postSyncBatch(http_, limiter_, creds, tokens, "/sync/history",
                               pushWatchedMovies, pushWatchedEps, opts.maxBatchItems, false, cancel, st)) {
                outReport.canceled = cancel.isCanceled();
                outReport.authStatus = st;
                outReport.errorMessage = "Failed to push Trakt watch history";
                return false;
            }
        }
        if (!pushRatingMovies.empty()) {
            if (!postSyncBatch(http_, limiter_, creds, tokens, "/sync/ratings",
                               pushRatingMovies, {}, opts.maxBatchItems, true, cancel, st)) {
                outReport.canceled = cancel.isCanceled();
                outReport.authStatus = st;
                outReport.errorMessage = "Failed to push Trakt ratings";
                return false;
            }
        }
    }

    outReport.authStatus = TraktAuthStatus::Ok;
    return true;
}

} // namespace tfm::scraper
