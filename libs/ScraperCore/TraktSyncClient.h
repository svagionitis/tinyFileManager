/// @file TraktSyncClient.h
/// @brief Zero-Qt Trakt.tv v2 bi-directional collection, watched, and ratings sync engine.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IHttpClient.h"
#include "MediaEntities.h"
#include "TraktAuth.h"

namespace tfm::scraper {

class RateLimiter;

/// @enum TraktSyncDirection
/// @brief Direction of Trakt.tv library synchronization.
enum class TraktSyncDirection : std::uint8_t {
    Both = 0U,  ///< Pull remote state into local catalog and push local deltas to Trakt.
    PullOnly,   ///< Pull remote watched/ratings into local catalog (zero POST writes).
    PushOnly    ///< Push local collection/watched/ratings to Trakt (zero local mutations).
};

/// @enum TraktConflictPolicy
/// @brief Resolution strategy when local and remote watched/rating states diverge.
enum class TraktConflictPolicy : std::uint8_t {
    MergePreferWatched = 0U,  ///< watched = local || remote, playCount = max; remote wins rating tie.
    RemoteWins,               ///< Remote Trakt state overwrites local state.
    LocalWins                 ///< Local catalog state overwrites remote Trakt state.
};

/// @struct TraktSyncOptions
/// @brief Configuration for a TraktSyncClient::syncLibrary() run.
struct TraktSyncOptions final {
    TraktSyncDirection direction{TraktSyncDirection::Both};
    TraktConflictPolicy conflictPolicy{TraktConflictPolicy::MergePreferWatched};
    bool syncCollection{true};
    bool syncWatched{true};
    bool syncRatings{true};
    bool allowRemoteRemove{false};  ///< Opt-in guard: never remove remote entries unless true.
    bool dryRun{false};             ///< Compute full diff without mutating local or calling POST.
    std::size_t maxBatchItems{200U};
    std::int64_t nowEpochSec{0};    ///< Optional clock override for deterministic tests (0 = system).
};

/// @struct TraktMediaIds
/// @brief Canonical external ID bundle for matching Trakt items against local entities.
struct TraktMediaIds final {
    std::string imdb{};
    std::string tmdb{};
    std::string tvdb{};
    std::string trakt{};

    /// @brief True when at least one external identifier is populated.
    [[nodiscard]] bool any() const noexcept {
        return !imdb.empty() || !tmdb.empty() || !tvdb.empty() || !trakt.empty();
    }

    /// @brief Return highest-priority canonical lookup key ("imdb:...", "tmdb:...", etc.).
    [[nodiscard]] std::string primaryKey() const;

    /// @brief Extract TraktMediaIds from a vector of MediaCore ExternalId entries.
    [[nodiscard]] static TraktMediaIds fromExternalIds(
        const std::vector<tfm::media::ExternalId>& ids);
};

/// @struct TraktSyncReport
/// @brief Structured summary of a TraktSyncClient::syncLibrary() execution.
struct TraktSyncReport final {
    std::size_t moviesMatched{0U};
    std::size_t episodesMatched{0U};
    std::size_t unmatchedLocal{0U};
    std::size_t pushedCollection{0U};
    std::size_t pulledWatched{0U};
    std::size_t pushedWatched{0U};
    std::size_t pulledRatings{0U};
    std::size_t pushedRatings{0U};
    bool dryRun{false};
    bool tokenRefreshed{false};
    bool canceled{false};
    TraktAuthStatus authStatus{TraktAuthStatus::Ok};
    std::string errorMessage{};

    /// @brief Format a compact human-readable one-line summary.
    [[nodiscard]] std::string formatSummary() const;
};

/// @class TraktSyncClient
/// @brief Bi-directional Trakt.tv v2 sync engine over injectable IHttpClient.
class TraktSyncClient final {
public:
    /// @brief Construct a TraktSyncClient bound to IHttpClient and optional RateLimiter.
    explicit TraktSyncClient(IHttpClient& http, RateLimiter* limiter = nullptr) noexcept;

    /// @brief Return canonical ASCII slug for TraktSyncDirection (zero-heap, noexcept).
    [[nodiscard]] static std::string_view directionSlug(TraktSyncDirection dir) noexcept;

    /// @brief Parse TraktSyncDirection from ASCII slug (zero-heap, noexcept).
    [[nodiscard]] static bool parseDirection(std::string_view text,
                                             TraktSyncDirection& out) noexcept;

    /// @brief Return canonical ASCII slug for TraktConflictPolicy (zero-heap, noexcept).
    [[nodiscard]] static std::string_view conflictSlug(TraktConflictPolicy policy) noexcept;

    /// @brief Parse TraktConflictPolicy from ASCII slug (zero-heap, noexcept).
    [[nodiscard]] static bool parseConflict(std::string_view text,
                                            TraktConflictPolicy& out) noexcept;

    /// @brief Execute bi-directional Trakt sync against local movies and TV shows.
    /// @details Refreshes tokens automatically if needed, pulls remote state, applies
    ///          conflict policy, mutates local entities (unless dryRun/PushOnly), and
    ///          pushes batched POST payloads (unless dryRun/PullOnly).
    [[nodiscard]] bool syncLibrary(const TraktCredentials& creds,
                                   TraktTokenSet& tokens,
                                   std::vector<tfm::media::Movie>& movies,
                                   std::vector<tfm::media::TvShow>& shows,
                                   const TraktSyncOptions& opts,
                                   const tfm::file::CancelToken& cancel,
                                   TraktSyncReport& outReport) const;

private:
    IHttpClient& http_;
    RateLimiter* limiter_{nullptr};
};

} // namespace tfm::scraper
