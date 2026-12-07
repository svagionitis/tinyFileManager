/// @file FileScanner.cpp
/// @brief Implementation of iterative FileScanner, non-regex glob matching, and sidecar grouping.
#include "FileScanner.h"

#include <cstddef>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CancelToken.h"
#include "FileClassifier.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "IFileSystem.h"

namespace tfm::file {

namespace {

bool isIgnored(std::string_view name, const ScanOptions& options) noexcept {
    if (!options.includeHidden && !name.empty() && name[0] == '.') {
        return true;
    }
    for (const std::string& pattern : options.ignoreGlobs) {
        if (FileScanner::matchesGlob(name, pattern)) {
            return true;
        }
    }
    return false;
}

std::string joinFsPath(std::string_view root, std::string_view rel) {
    if (rel.empty()) {
        return std::string{root};
    }
    std::string out{root};
    if (!out.empty() && out.back() != '/' && out.back() != '\\') {
        out.push_back('/');
    }
    out.append(rel);
    return out;
}

bool isSidecarKind(MediaFileKind kind) noexcept {
    return (kind == MediaFileKind::Nfo) ||
           (kind == MediaFileKind::Subtitle) ||
           (kind == MediaFileKind::Artwork) ||
           (kind == MediaFileKind::Trailer);
}

bool sidecarMatchesPrimary(std::string_view primaryStem,
                           std::string_view sidecarName,
                           MediaFileKind sidecarKind) noexcept {
    const std::string_view sideStem{FileClassifier::stemOf(sidecarName)};
    if (equalsIgnoreCase(sideStem, primaryStem)) {
        return true;
    }

    // Match prefixed sidecars such as "<movie>.en.srt" or "<movie>-poster.jpg".
    if (sideStem.size() > primaryStem.size()) {
        const std::string_view prefix{sideStem.substr(0U, primaryStem.size())};
        const char sep{sideStem[primaryStem.size()]};
        if (equalsIgnoreCase(prefix, primaryStem) && (sep == '.' || sep == '-' || sep == '_')) {
            return true;
        }
    }

    // Standard folder-level Kodi sidecars (movie.nfo, poster.jpg, fanart.jpg, etc.).
    if (sidecarKind == MediaFileKind::Nfo && equalsIgnoreCase(sideStem, "movie")) {
        return true;
    }
    if (sidecarKind == MediaFileKind::Artwork) {
        return equalsIgnoreCase(sideStem, "poster") ||
               equalsIgnoreCase(sideStem, "fanart") ||
               equalsIgnoreCase(sideStem, "banner") ||
               equalsIgnoreCase(sideStem, "clearlogo") ||
               equalsIgnoreCase(sideStem, "thumb");
    }
    return false;
}

} // namespace

bool FileScanner::matchesGlob(std::string_view text, std::string_view pattern) noexcept {
    std::size_t ti{0U};
    std::size_t pi{0U};
    std::size_t starPi{std::string_view::npos};
    std::size_t starTi{0U};

    while (ti < text.size()) {
        if (pi < pattern.size() &&
            (pattern[pi] == '?' || toLowerAscii(pattern[pi]) == toLowerAscii(text[ti]))) {
            ++ti;
            ++pi;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            starPi = pi;
            starTi = ti;
            ++pi;
        } else if (starPi != std::string_view::npos) {
            pi = starPi + 1U;
            ++starTi;
            ti = starTi;
        } else {
            return false;
        }
    }

    while (pi < pattern.size() && pattern[pi] == '*') {
        ++pi;
    }
    return pi == pattern.size();
}

FileError FileScanner::scan(const IFileSystem& fs,
                            std::string_view rootDir,
                            const ScanOptions& options,
                            const CancelToken& cancel,
                            std::vector<ScannedEntry>& outEntries) {
    outEntries.clear();
    if (cancel.isCanceled()) {
        return FileError::IoError;
    }

    FileStat rootStat{};
    const FileError rootErr{fs.stat(rootDir, rootStat)};
    if (rootErr != FileError::Ok) {
        return rootErr;
    }
    if (!rootStat.isDirectory) {
        return FileError::InvalidPath;
    }

    struct WorkItem final {
        std::string relDir{};
        std::size_t depth{0U};
    };

    std::vector<WorkItem> stack{};
    stack.push_back(WorkItem{std::string{}, 0U});

    while (!stack.empty()) {
        if (cancel.isCanceled()) {
            return FileError::IoError;
        }

        const WorkItem current{std::move(stack.back())};
        stack.pop_back();

        const std::string fullDir{joinFsPath(rootDir, current.relDir)};
        std::vector<DirEntry> children{};
        const FileError listErr{fs.listDir(fullDir, children)};
        if (listErr != FileError::Ok) {
            continue;
        }

        for (const DirEntry& child : children) {
            if (isIgnored(child.name, options)) {
                continue;
            }

            const std::string relStr{
                current.relDir.empty() ? child.name : (current.relDir + "/" + child.name)};

            if (child.stat.isDirectory) {
                if (current.depth < options.maxDepth) {
                    stack.push_back(WorkItem{relStr, current.depth + 1U});
                }
                continue;
            }

            std::optional<RelativePath> relPath{RelativePath::create(relStr)};
            if (!relPath.has_value()) {
                continue;
            }

            ScannedEntry entry{std::move(*relPath), child.stat, FileClassifier::classify(child.name)};
            outEntries.push_back(std::move(entry));
        }
    }

    std::sort(outEntries.begin(), outEntries.end(),
              [](const ScannedEntry& a, const ScannedEntry& b) {
                  return a.path < b.path;
              });
    return FileError::Ok;
}

std::vector<MediaGroup> FileScanner::groupMedia(const std::vector<ScannedEntry>& entries) {
    std::map<std::string_view, std::vector<const ScannedEntry*>> byDir{};
    for (const ScannedEntry& entry : entries) {
        byDir[entry.path.parentView()].push_back(&entry);
    }

    std::vector<MediaGroup> groups{};
    for (const auto& kv : byDir) {
        const auto& dirItems{kv.second};
        std::vector<const ScannedEntry*> primaries{};
        std::vector<const ScannedEntry*> sidecars{};

        for (const ScannedEntry* item : dirItems) {
            if (item->kind == MediaFileKind::Video) {
                primaries.push_back(item);
            } else if (isSidecarKind(item->kind)) {
                sidecars.push_back(item);
            }
        }

        for (const ScannedEntry* primary : primaries) {
            MediaGroup group{*primary, {}};
            const std::string_view primaryStem{FileClassifier::stemOf(primary->path.fileName())};
            for (const ScannedEntry* sc : sidecars) {
                if (primaries.size() == 1U ||
                    sidecarMatchesPrimary(primaryStem, sc->path.fileName(), sc->kind)) {
                    group.sidecars.push_back(*sc);
                }
            }
            groups.push_back(std::move(group));
        }
    }
    return groups;
}

std::vector<ScanDelta> FileScanner::diffSnapshots(const std::vector<ScannedEntry>& oldEntries,
                                                  const std::vector<ScannedEntry>& newEntries) {
    std::map<std::string_view, const ScannedEntry*> oldMap{};
    for (const ScannedEntry& e : oldEntries) {
        oldMap[e.path.view()] = &e;
    }

    std::map<std::string_view, const ScannedEntry*> newMap{};
    for (const ScannedEntry& e : newEntries) {
        newMap[e.path.view()] = &e;
    }

    std::vector<ScanDelta> deltas{};
    for (const auto& kv : newMap) {
        const auto oldIt{oldMap.find(kv.first)};
        if (oldIt == oldMap.end()) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Added});
        } else if (oldIt->second->stat.sizeBytes != kv.second->stat.sizeBytes ||
                   oldIt->second->stat.mtimeMs != kv.second->stat.mtimeMs) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Modified});
        }
    }

    for (const auto& kv : oldMap) {
        if (newMap.find(kv.first) == newMap.end()) {
            deltas.push_back(ScanDelta{kv.second->path, DeltaKind::Removed});
        }
    }

    std::sort(deltas.begin(), deltas.end(),
              [](const ScanDelta& a, const ScanDelta& b) {
                  return a.path < b.path;
              });
    return deltas;
}

} // namespace tfm::file
