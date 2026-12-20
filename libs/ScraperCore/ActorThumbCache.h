/// @file ActorThumbCache.h
/// @brief Zero-Qt Kodi/Jellyfin-compatible local `.actors/` headshot downloader and cache.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CancelToken.h"
#include "IFileSystem.h"
#include "IHttpClient.h"
#include "MediaEntities.h"

namespace tfm::scraper {

class RateLimiter;

/// @struct ActorCacheOptions
/// @brief Bounds and behavior options for ActorThumbCache operations.
struct ActorCacheOptions final {
    std::size_t maxActors{50U};                       ///< Maximum cast entries processed per entity.
    std::size_t maxImageBytes{4U * 1024U * 1024U};    ///< Hard per-image byte cap (4 MiB).
    bool overwriteExisting{false};                    ///< False skips already-cached headshots.
    bool rewriteThumbPath{false};                     ///< True updates Person::thumbUrl to local rel path.
    std::string actorsSubdir{".actors"};              ///< Subdirectory name (validated by isSafeSubdir).
};

/// @struct ActorCacheReport
/// @brief Aggregate outcome of caching cast headshots for one or more entities.
struct ActorCacheReport final {
    std::size_t evaluated{0U};
    std::size_t downloaded{0U};
    std::size_t skippedExisting{0U};
    std::size_t skippedInvalid{0U};
    std::size_t failed{0U};
    bool canceled{false};
};

/// @class ActorThumbCache
/// @brief Downloads magic-byte-verified actor headshots atomically into `<entityDir>/.actors/`.
class ActorThumbCache final {
public:
    static constexpr std::size_t kMaxStemLen{120U};

    /// @brief Validate that subdir is a single safe directory name (zero-heap, noexcept).
    [[nodiscard]] static bool isSafeSubdir(std::string_view subdir) noexcept;

    /// @brief Sanitize an actor display name into a portable filename stem (`First_Last`).
    [[nodiscard]] static std::string sanitizeActorStem(std::string_view actorName);

    /// @brief Build a full `<entityDir>/.actors/<Stem>.<ext>` destination path.
    [[nodiscard]] static std::string resolveActorPath(std::string_view entityDir,
                                                      std::string_view actorName,
                                                      std::string_view ext,
                                                      std::string_view actorsSubdir = ".actors");

    /// @brief Download and cache headshots for a cast list into `<entityDir>/<actorsSubdir>/`.
    [[nodiscard]] static ActorCacheReport cacheCast(IHttpClient& http,
                                                    tfm::file::IFileSystem& fs,
                                                    std::string_view entityDir,
                                                    std::vector<tfm::media::Person>& cast,
                                                    const ActorCacheOptions& opts,
                                                    const tfm::file::CancelToken& cancel,
                                                    RateLimiter* limiter = nullptr);

    /// @brief Cache `.actors/` headshots in the movie root folder (disc-layout aware).
    [[nodiscard]] static ActorCacheReport cacheMovieActors(IHttpClient& http,
                                                           tfm::file::IFileSystem& fs,
                                                           std::string_view libraryRoot,
                                                           tfm::media::Movie& movie,
                                                           const ActorCacheOptions& opts,
                                                           const tfm::file::CancelToken& cancel,
                                                           RateLimiter* limiter = nullptr);

    /// @brief Cache `.actors/` headshots in a TV show root folder.
    [[nodiscard]] static ActorCacheReport cacheTvShowActors(IHttpClient& http,
                                                            tfm::file::IFileSystem& fs,
                                                            std::string_view showDir,
                                                            tfm::media::TvShow& show,
                                                            const ActorCacheOptions& opts,
                                                            const tfm::file::CancelToken& cancel,
                                                            RateLimiter* limiter = nullptr);
};

} // namespace tfm::scraper
