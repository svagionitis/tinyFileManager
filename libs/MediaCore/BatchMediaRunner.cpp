/// @file BatchMediaRunner.cpp
/// @brief Implementation of cooperative batch NFO sidecar writer and movie renamer.
#include "BatchMediaRunner.h"

#include <cstddef>
#include <cstdint>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "FileClassifier.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"
#include "RenamerEngine.h"

namespace tfm::media {

namespace {

std::string joinRoot(std::string_view rootDir, std::string_view rel) {
    if (rootDir.empty()) {
        return std::string{rel};
    }
    if (rel.empty()) {
        return std::string{rootDir};
    }
    std::string out{rootDir};
    if (out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    if (rel.front() == '/' || rel.front() == '\\') {
        rel.remove_prefix(1U);
    }
    out.append(rel);
    return out;
}

std::string deriveNfoPath(std::string_view rootDir, const Movie& movie) {
    std::string videoRel{};
    for (const MediaFile& f : movie.files) {
        if (f.kind == tfm::file::MediaFileKind::Nfo) {
            return joinRoot(rootDir, f.relativePath);
        }
        if (videoRel.empty() && f.kind == tfm::file::MediaFileKind::Video) {
            videoRel = f.relativePath;
        }
    }
    if (videoRel.empty() && !movie.files.empty()) {
        videoRel = movie.files.front().relativePath;
    }
    if (videoRel.empty()) {
        return std::string{};
    }
    const std::size_t dot{videoRel.rfind('.')};
    const std::size_t slash{videoRel.rfind('/')};
    const bool hasExt{(dot != std::string::npos) &&
                      (slash == std::string::npos || dot > slash)};
    const std::string stem{hasExt ? videoRel.substr(0U, dot) : videoRel};
    return joinRoot(rootDir, stem + ".nfo");
}

std::vector<std::uint8_t> toUtf8Bytes(std::string_view text) {
    std::vector<std::uint8_t> out{};
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

} // namespace

BatchRunResult BatchMediaRunner::writeMovieNfos(tfm::file::IFileSystem& fs,
                                                std::string_view rootDir,
                                                const std::vector<Movie>& movies,
                                                const tfm::file::CancelToken& cancel,
                                                const ProgressFn& onProgress,
                                                const NfoWriteOpts& nfoOpts,
                                                const NfoNamingPolicy& namingPolicy) {
    BatchRunResult res{};
    res.totalItems = movies.size();

    // Detect flat multi-movie directories so generic movie.nfo writes never clobber siblings.
    std::map<std::string, std::size_t> rootCounts{};
    std::vector<std::string> movieRoots(movies.size());
    for (std::size_t i{0U}; i < movies.size(); ++i) {
        std::string primary{};
        for (const MediaFile& f : movies[i].files) {
            if (f.kind == tfm::file::MediaFileKind::Video && !f.relativePath.empty()) {
                primary = f.relativePath;
                break;
            }
        }
        if (primary.empty() && !movies[i].files.empty()) {
            primary = movies[i].files.front().relativePath;
        }
        movieRoots[i] = NfoNamingPolicy::movieRootDirOf(primary);
        ++rootCounts[movieRoots[i]];
    }

    for (std::size_t i{0U}; i < movies.size(); ++i) {
        if (cancel.isCanceled()) {
            res.canceled = true;
            break;
        }
        const Movie& movie{movies[i]};
        const bool isMultiMovieDir{rootCounts[movieRoots[i]] > 1U};
        std::vector<std::string> targets{
            NfoNamingPolicy::resolveMoviePaths(movie, namingPolicy, isMultiMovieDir)};
        if (targets.empty()) {
            const std::string fallback{deriveNfoPath(rootDir, movie)};
            if (!fallback.empty()) {
                const std::string xml{NfoCodec::writeMovieNfo(movie, nfoOpts)};
                const tfm::file::FileError err{fs.writeAtomic(fallback, toUtf8Bytes(xml))};
                if (err == tfm::file::FileError::Ok) {
                    ++res.succeeded;
                } else {
                    ++res.failed;
                }
            } else {
                ++res.failed;
            }
        } else {
            const std::string xml{NfoCodec::writeMovieNfo(movie, nfoOpts)};
            const std::vector<std::uint8_t> payload{toUtf8Bytes(xml)};
            bool allOk{true};
            for (const std::string& relTarget : targets) {
                const std::string fullPath{joinRoot(rootDir, relTarget)};
                const std::size_t slash{fullPath.find_last_of("/\\")};
                if ((slash != std::string::npos) && (slash > 0U)) {
                    (void)fs.createDirs(fullPath.substr(0U, slash));
                }
                if (fs.writeAtomic(fullPath, payload) != tfm::file::FileError::Ok) {
                    allOk = false;
                }
            }
            if (allOk) {
                ++res.succeeded;
            } else {
                ++res.failed;
            }
        }
        if (onProgress) {
            onProgress(i + 1U, movies.size(), movie.title);
        }
    }
    return res;
}

BatchRunResult BatchMediaRunner::renameMovies(tfm::file::IFileSystem& fs,
                                              std::string_view rootDir,
                                              const std::vector<Movie>& movies,
                                              std::string_view tmpl,
                                              bool applyChanges,
                                              const tfm::file::CancelToken& cancel,
                                              const ProgressFn& onProgress,
                                              std::string_view journalPath) {
    BatchRunResult res{};
    res.totalItems = movies.size();

    for (std::size_t i{0U}; i < movies.size(); ++i) {
        if (cancel.isCanceled()) {
            res.canceled = true;
            break;
        }
        const Movie& movie{movies[i]};
        std::optional<tfm::file::RelativePath> primaryRel{};
        std::vector<tfm::file::RelativePath> sidecars{};
        for (const MediaFile& f : movie.files) {
            const auto rel{tfm::file::RelativePath::create(f.relativePath)};
            if (!rel.has_value()) {
                continue;
            }
            if (!primaryRel.has_value() && f.kind == tfm::file::MediaFileKind::Video) {
                primaryRel = *rel;
            } else {
                sidecars.push_back(*rel);
            }
        }
        if (!primaryRel.has_value()) {
            ++res.failed;
        } else {
            tfm::file::RenameMetadata meta{};
            meta.title = movie.title;
            meta.year = movie.year.has_value() ? movie.year->value() : std::uint16_t{0U};
            const tfm::file::RenameRequest req{
                std::string{rootDir}, std::string{}, std::string{tmpl},
                *primaryRel, sidecars, meta};

            const tfm::file::RenamePlan plan{tfm::file::RenamerEngine::buildPlan(req, fs)};
            if (plan.error != tfm::file::RenameError::Ok) {
                ++res.failed;
            } else if (!applyChanges) {
                ++res.succeeded;
            } else {
                const tfm::file::RenameResult app{
                    tfm::file::RenamerEngine::applyPlan(plan, fs, journalPath)};
                if (app.error == tfm::file::RenameError::Ok) {
                    ++res.succeeded;
                } else {
                    ++res.failed;
                    if ((app.error == tfm::file::RenameError::Collision) &&
                        !journalPath.empty() && fs.exists(journalPath)) {
                        // Pending unrecovered journal blocks subsequent renames in this batch.
                        break;
                    }
                }
            }
        }
        if (onProgress) {
            onProgress(i + 1U, movies.size(), movie.title);
        }
    }
    return res;
}

} // namespace tfm::media
