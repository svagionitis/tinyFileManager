/// @file ActorThumbCache.cpp
/// @brief Implementation of local `.actors/` headshot downloader and cache.
#include "ActorThumbCache.h"

#include <cstddef>
#include <cstdint>

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "FileTypes.h"
#include "NfoNamingPolicy.h"
#include "RateLimiter.h"

namespace tfm::scraper {

namespace {

[[nodiscard]] bool isReservedWindowsStem(std::string_view stem) noexcept {
    static constexpr std::string_view kFixed[4]{"CON", "PRN", "AUX", "NUL"};
    for (const std::string_view r : kFixed) {
        if (tfm::file::equalsIgnoreCase(stem, r)) {
            return true;
        }
    }
    if (stem.size() == 4U && stem[3U] >= '1' && stem[3U] <= '9') {
        const std::string_view pfx{stem.substr(0U, 3U)};
        if (tfm::file::equalsIgnoreCase(pfx, "COM") || tfm::file::equalsIgnoreCase(pfx, "LPT")) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::string joinPath(std::string_view a, std::string_view b) {
    if (a.empty()) {
        return std::string{b};
    }
    if (b.empty()) {
        return std::string{a};
    }
    std::string out{a};
    while (!out.empty() && (out.back() == '/' || out.back() == '\\')) {
        out.pop_back();
    }
    while (!b.empty() && (b.front() == '/' || b.front() == '\\')) {
        b.remove_prefix(1U);
    }
    if (out.empty()) {
        return std::string{b};
    }
    out.push_back('/');
    out.append(b);
    return out;
}

[[nodiscard]] std::string toLowerAsciiKey(std::string_view sv) {
    std::string out{};
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(tfm::file::toLowerAscii(ch));
    }
    return out;
}

[[nodiscard]] bool findExistingActorFile(const tfm::file::IFileSystem& fs,
                                         std::string_view actorsDir,
                                         std::string_view stem,
                                         std::string& outExt) {
    static constexpr std::string_view kExts[3]{"jpg", "png", "webp"};
    for (const std::string_view ext : kExts) {
        const std::string cand{joinPath(actorsDir, std::string{stem} + "." + std::string{ext})};
        if (fs.exists(cand)) {
            outExt = std::string{ext};
            return true;
        }
    }
    return false;
}

} // namespace

bool ActorThumbCache::isSafeSubdir(std::string_view subdir) noexcept {
    if (subdir.empty() || subdir == "." || subdir == "..") {
        return false;
    }
    for (const char ch : subdir) {
        const unsigned char u{static_cast<unsigned char>(ch)};
        if (u < 0x20U || ch == '/' || ch == '\\' || ch == ':' || ch == '*' ||
            ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') {
            return false;
        }
    }
    return true;
}

std::string ActorThumbCache::sanitizeActorStem(std::string_view actorName) {
    std::string out{};
    out.reserve(actorName.size() < kMaxStemLen ? actorName.size() : kMaxStemLen);

    bool prevUnderscore{false};
    for (const char ch : actorName) {
        const unsigned char u{static_cast<unsigned char>(ch)};
        if (u < 0x20U) {
            continue;
        }
        if (ch == ' ' || ch == '\t' || ch == '_') {
            if (!out.empty() && !prevUnderscore) {
                out.push_back('_');
                prevUnderscore = true;
            }
            continue;
        }
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
            ch == '"' || ch == '<' || ch == '>' || ch == '|') {
            continue;
        }
        out.push_back(ch);
        prevUnderscore = false;
        if (out.size() >= kMaxStemLen) {
            break;
        }
    }

    // Trim leading/trailing dots and underscores (also removes ".." traversal stems).
    std::size_t start{0U};
    while (start < out.size() && (out[start] == '.' || out[start] == '_')) {
        ++start;
    }
    std::size_t end{out.size()};
    while (end > start && (out[end - 1U] == '.' || out[end - 1U] == '_')) {
        --end;
    }
    out = out.substr(start, end - start);
    if (out.empty()) {
        return std::string{};
    }
    if (isReservedWindowsStem(out)) {
        out.append("_actor");
    }
    return out;
}

std::string ActorThumbCache::resolveActorPath(std::string_view entityDir,
                                              std::string_view actorName,
                                              std::string_view ext,
                                              std::string_view actorsSubdir) {
    if (!isSafeSubdir(actorsSubdir) || ext.empty()) {
        return std::string{};
    }
    const std::string stem{sanitizeActorStem(actorName)};
    if (stem.empty()) {
        return std::string{};
    }
    const std::string actorsDir{joinPath(entityDir, actorsSubdir)};
    return joinPath(actorsDir, stem + "." + std::string{ext});
}

ActorCacheReport ActorThumbCache::cacheCast(IHttpClient& http,
                                            tfm::file::IFileSystem& fs,
                                            std::string_view entityDir,
                                            std::vector<tfm::media::Person>& cast,
                                            const ActorCacheOptions& opts,
                                            const tfm::file::CancelToken& cancel,
                                            RateLimiter* limiter) {
    ActorCacheReport rep{};
    if (!isSafeSubdir(opts.actorsSubdir) || entityDir.empty()) {
        return rep;
    }
    const std::string actorsDir{joinPath(entityDir, opts.actorsSubdir)};
    const std::size_t cap{(opts.maxActors == 0U) ? 50U : opts.maxActors};
    const std::size_t maxBytes{(opts.maxImageBytes == 0U) ? (4U * 1024U * 1024U) : opts.maxImageBytes};

    std::set<std::string> seenStems{};
    bool createdDir{false};

    for (tfm::media::Person& person : cast) {
        if (rep.evaluated >= cap) {
            break;
        }
        if (cancel.isCanceled()) {
            rep.canceled = true;
            break;
        }
        ++rep.evaluated;

        const std::string stem{sanitizeActorStem(person.name)};
        if (stem.empty() || !ArtworkDownloader::isSafeHttpUrl(person.thumbUrl)) {
            ++rep.skippedInvalid;
            continue;
        }

        const std::string stemKey{toLowerAsciiKey(stem)};
        if (!seenStems.insert(stemKey).second) {
            ++rep.skippedExisting;
            continue;
        }

        if (!opts.overwriteExisting) {
            std::string existingExt{};
            if (findExistingActorFile(fs, actorsDir, stem, existingExt)) {
                ++rep.skippedExisting;
                if (opts.rewriteThumbPath) {
                    person.thumbUrl = opts.actorsSubdir + "/" + stem + "." + existingExt;
                }
                continue;
            }
        }

        if (limiter != nullptr && !limiter->tryAcquire("actors")) {
            ++rep.failed;
            continue;
        }

        HttpRequest req{};
        req.url = person.thumbUrl;
        req.maxBodyBytes = maxBytes;
        req.headers.emplace_back("User-Agent", "tinyFileManager/1.0");
        HttpResponse resp{};
        if (!http.get(req, resp) || resp.statusCode < 200U || resp.statusCode >= 300U) {
            if (limiter != nullptr && resp.statusCode == 429U) {
                limiter->notifyRateLimited("actors", resp.retryAfterSec * 1000U);
            }
            ++rep.failed;
            continue;
        }
        if (resp.body.empty() || resp.body.size() > maxBytes) {
            ++rep.failed;
            continue;
        }

        std::vector<std::uint8_t> bytes{};
        bytes.reserve(resp.body.size());
        for (const char ch : resp.body) {
            bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
        }

        const std::string_view ext{ArtworkDownloader::sniffImageExt(bytes.data(), bytes.size())};
        if (ext.empty()) {
            ++rep.failed;
            continue;
        }

        if (!createdDir) {
            (void)fs.createDirs(actorsDir);
            createdDir = true;
        }
        const std::string destPath{joinPath(actorsDir, stem + "." + std::string{ext})};
        if (fs.writeAtomic(destPath, bytes) != tfm::file::FileError::Ok) {
            ++rep.failed;
            continue;
        }
        ++rep.downloaded;
        if (opts.rewriteThumbPath) {
            person.thumbUrl = opts.actorsSubdir + "/" + stem + "." + std::string{ext};
        }
    }
    return rep;
}

ActorCacheReport ActorThumbCache::cacheMovieActors(IHttpClient& http,
                                                   tfm::file::IFileSystem& fs,
                                                   std::string_view libraryRoot,
                                                   tfm::media::Movie& movie,
                                                   const ActorCacheOptions& opts,
                                                   const tfm::file::CancelToken& cancel,
                                                   RateLimiter* limiter) {
    if (movie.files.empty()) {
        return ActorCacheReport{};
    }
    std::string primaryRel{};
    for (const tfm::media::MediaFile& f : movie.files) {
        if (f.kind == tfm::file::MediaFileKind::Video && !f.relativePath.empty()) {
            primaryRel = f.relativePath;
            break;
        }
    }
    if (primaryRel.empty()) {
        primaryRel = movie.files.front().relativePath;
    }
    const std::string movieRelDir{tfm::media::NfoNamingPolicy::movieRootDirOf(primaryRel)};
    const std::string entityDir{joinPath(libraryRoot, movieRelDir)};
    return cacheCast(http, fs, entityDir, movie.cast, opts, cancel, limiter);
}

ActorCacheReport ActorThumbCache::cacheTvShowActors(IHttpClient& http,
                                                    tfm::file::IFileSystem& fs,
                                                    std::string_view showDir,
                                                    tfm::media::TvShow& show,
                                                    const ActorCacheOptions& opts,
                                                    const tfm::file::CancelToken& cancel,
                                                    RateLimiter* limiter) {
    return cacheCast(http, fs, showDir, show.cast, opts, cancel, limiter);
}

} // namespace tfm::scraper
