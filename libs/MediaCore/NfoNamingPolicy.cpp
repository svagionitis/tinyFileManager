/// @file NfoNamingPolicy.cpp
/// @brief Implementation of configurable NFO filename and optical-disc placement policy.
#include "NfoNamingPolicy.h"

#include <cstddef>
#include <cstdint>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileClassifier.h"
#include "FileValueObjects.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool isSlash(char ch) noexcept {
    return (ch == '/') || (ch == '\\');
}

/// @brief Find the start and end offsets of a VIDEO_TS or BDMV directory segment.
[[nodiscard]] bool findDiscSegment(std::string_view relPath,
                                   std::size_t& outSegStart,
                                   std::size_t& outSegEnd,
                                   DiscLayoutKind& outKind) noexcept {
    std::size_t pos{0U};
    while (pos < relPath.size()) {
        while (pos < relPath.size() && isSlash(relPath[pos])) {
            ++pos;
        }
        if (pos >= relPath.size()) {
            break;
        }
        std::size_t end{pos};
        while (end < relPath.size() && !isSlash(relPath[end])) {
            ++end;
        }
        const std::string_view seg{relPath.substr(pos, end - pos)};
        // Must be a directory segment (followed by a slash and child path) or exact folder.
        if (end < relPath.size()) {
            if (tfm::file::equalsIgnoreCase(seg, "VIDEO_TS")) {
                outSegStart = pos;
                outSegEnd = end;
                outKind = DiscLayoutKind::DvdVideoTs;
                return true;
            }
            if (tfm::file::equalsIgnoreCase(seg, "BDMV")) {
                outSegStart = pos;
                outSegEnd = end;
                outKind = DiscLayoutKind::BluRayBdmv;
                return true;
            }
        }
        pos = end;
    }
    return false;
}

[[nodiscard]] std::string joinRel(std::string_view dir, std::string_view leaf) {
    if (dir.empty()) {
        return std::string{leaf};
    }
    if (leaf.empty()) {
        return std::string{dir};
    }
    std::string out{dir};
    if (out.back() != '/') {
        out.push_back('/');
    }
    out.append(leaf);
    return out;
}

[[nodiscard]] std::string_view basenameOf(std::string_view path) noexcept {
    std::size_t lastSlash{std::string_view::npos};
    for (std::size_t i{0U}; i < path.size(); ++i) {
        if (isSlash(path[i])) {
            lastSlash = i;
        }
    }
    if (lastSlash == std::string_view::npos) {
        return path;
    }
    return path.substr(lastSlash + 1U);
}

[[nodiscard]] std::string parentDirOf(std::string_view path) {
    std::size_t lastSlash{std::string_view::npos};
    for (std::size_t i{0U}; i < path.size(); ++i) {
        if (isSlash(path[i])) {
            lastSlash = i;
        }
    }
    if (lastSlash == std::string_view::npos) {
        return std::string{};
    }
    std::string out{};
    out.reserve(lastSlash);
    for (std::size_t i{0U}; i < lastSlash; ++i) {
        out.push_back(isSlash(path[i]) ? '/' : path[i]);
    }
    return out;
}

[[nodiscard]] std::string_view primaryRelPathOf(const Movie& movie) noexcept {
    for (const MediaFile& f : movie.files) {
        if (f.kind == tfm::file::MediaFileKind::Video && !f.relativePath.empty()) {
            return f.relativePath;
        }
    }
    for (const MediaFile& f : movie.files) {
        if (f.kind != tfm::file::MediaFileKind::Nfo && !f.relativePath.empty()) {
            return f.relativePath;
        }
    }
    if (!movie.files.empty()) {
        return movie.files.front().relativePath;
    }
    return std::string_view{};
}

void appendUniqueValidated(std::vector<std::string>& out, std::string_view candidate) {
    const std::optional<tfm::file::RelativePath> valid{tfm::file::RelativePath::create(candidate)};
    if (!valid.has_value()) {
        return;
    }
    const std::string& norm{valid->str()};
    for (const std::string& existing : out) {
        if (tfm::file::equalsIgnoreCase(existing, norm)) {
            return;
        }
    }
    out.push_back(norm);
}

[[nodiscard]] std::string resolveSingleTarget(MovieNfoFilename kind,
                                              DiscLayoutKind discKind,
                                              DiscNfoPlacement placement,
                                              std::string_view movieRoot,
                                              std::string_view fileDir,
                                              std::string_view cleanStem) {
    if (kind == MovieNfoFilename::MovieNfo) {
        return joinRel(movieRoot, "movie.nfo");
    }
    if (kind == MovieNfoFilename::DirectoryNfo) {
        const std::string_view folderName{basenameOf(movieRoot)};
        if (folderName.empty()) {
            if (cleanStem.empty()) {
                return std::string{};
            }
            return joinRel(fileDir, std::string{cleanStem} + ".nfo");
        }
        return joinRel(movieRoot, std::string{folderName} + ".nfo");
    }
    if (discKind == DiscLayoutKind::DvdVideoTs) {
        if (placement == DiscNfoPlacement::DiscSubfolder) {
            return joinRel(joinRel(movieRoot, "VIDEO_TS"), "VIDEO_TS.nfo");
        }
        return joinRel(movieRoot, "VIDEO_TS.nfo");
    }
    if (discKind == DiscLayoutKind::BluRayBdmv) {
        if (placement == DiscNfoPlacement::DiscSubfolder) {
            return joinRel(joinRel(movieRoot, "BDMV"), "index.nfo");
        }
        return joinRel(movieRoot, "index.nfo");
    }
    // Regular video, .iso/.img, or .disc stub: FilenameNfo and DiscFolderNfo both resolve to <stem>.nfo.
    if (cleanStem.empty()) {
        return std::string{};
    }
    return joinRel(fileDir, std::string{cleanStem} + ".nfo");
}

} // namespace

DiscLayoutKind NfoNamingPolicy::detectDiscLayout(std::string_view relPath) noexcept {
    std::size_t segStart{0U};
    std::size_t segEnd{0U};
    DiscLayoutKind kind{DiscLayoutKind::None};
    if (findDiscSegment(relPath, segStart, segEnd, kind)) {
        return kind;
    }
    const std::string_view ext{tfm::file::FileClassifier::extensionOf(relPath)};
    if (tfm::file::equalsIgnoreCase(ext, "iso") || tfm::file::equalsIgnoreCase(ext, "img")) {
        return DiscLayoutKind::IsoImage;
    }
    return DiscLayoutKind::None;
}

std::string_view NfoNamingPolicy::filenameSlug(MovieNfoFilename kind) noexcept {
    switch (kind) {
        case MovieNfoFilename::FilenameNfo:
            return "<stem>.nfo";
        case MovieNfoFilename::MovieNfo:
            return "movie.nfo";
        case MovieNfoFilename::DiscFolderNfo:
            return "disc";
        case MovieNfoFilename::DirectoryNfo:
            return "<folder>.nfo";
    }
    return "<stem>.nfo";
}

bool NfoNamingPolicy::parseFilenameSlug(std::string_view text, MovieNfoFilename& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "<stem>.nfo") ||
        tfm::file::equalsIgnoreCase(text, "filename") ||
        tfm::file::equalsIgnoreCase(text, "filename.nfo") ||
        tfm::file::equalsIgnoreCase(text, "stem")) {
        out = MovieNfoFilename::FilenameNfo;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "movie.nfo") ||
        tfm::file::equalsIgnoreCase(text, "movie")) {
        out = MovieNfoFilename::MovieNfo;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "disc") ||
        tfm::file::equalsIgnoreCase(text, "video_ts.nfo") ||
        tfm::file::equalsIgnoreCase(text, "index.nfo") ||
        tfm::file::equalsIgnoreCase(text, "disc-folder")) {
        out = MovieNfoFilename::DiscFolderNfo;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "<folder>.nfo") ||
        tfm::file::equalsIgnoreCase(text, "folder") ||
        tfm::file::equalsIgnoreCase(text, "directory") ||
        tfm::file::equalsIgnoreCase(text, "dir")) {
        out = MovieNfoFilename::DirectoryNfo;
        return true;
    }
    return false;
}

std::string_view NfoNamingPolicy::placementSlug(DiscNfoPlacement placement) noexcept {
    switch (placement) {
        case DiscNfoPlacement::DiscSubfolder:
            return "disc-subfolder";
        case DiscNfoPlacement::MovieRoot:
            return "movie-root";
    }
    return "disc-subfolder";
}

bool NfoNamingPolicy::parsePlacement(std::string_view text, DiscNfoPlacement& out) noexcept {
    if (tfm::file::equalsIgnoreCase(text, "disc-subfolder") ||
        tfm::file::equalsIgnoreCase(text, "subfolder") ||
        tfm::file::equalsIgnoreCase(text, "kodi")) {
        out = DiscNfoPlacement::DiscSubfolder;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(text, "movie-root") ||
        tfm::file::equalsIgnoreCase(text, "root") ||
        tfm::file::equalsIgnoreCase(text, "flat")) {
        out = DiscNfoPlacement::MovieRoot;
        return true;
    }
    return false;
}

std::string NfoNamingPolicy::movieRootDirOf(std::string_view relPath) {
    std::size_t segStart{0U};
    std::size_t segEnd{0U};
    DiscLayoutKind kind{DiscLayoutKind::None};
    if (findDiscSegment(relPath, segStart, segEnd, kind)) {
        if (segStart == 0U) {
            return std::string{};
        }
        std::size_t trimEnd{segStart};
        while (trimEnd > 0U && isSlash(relPath[trimEnd - 1U])) {
            --trimEnd;
        }
        std::string out{};
        out.reserve(trimEnd);
        for (std::size_t i{0U}; i < trimEnd; ++i) {
            out.push_back(isSlash(relPath[i]) ? '/' : relPath[i]);
        }
        return out;
    }
    return parentDirOf(relPath);
}

std::string_view NfoNamingPolicy::stripStackingSuffix(std::string_view stem) noexcept {
    // Strip trailing space/dot/dash/underscore + (cd|disc|disk|part|pt) + optional sep + digits.
    std::size_t end{stem.size()};
    while (end > 0U && tfm::file::isAsciiDigit(stem[end - 1U])) {
        --end;
    }
    if (end == stem.size() || end == 0U) {
        return stem;
    }
    // Optional separator between keyword and digits.
    std::size_t kwEnd{end};
    while (kwEnd > 0U && (stem[kwEnd - 1U] == ' ' || stem[kwEnd - 1U] == '.' ||
                          stem[kwEnd - 1U] == '-' || stem[kwEnd - 1U] == '_')) {
        --kwEnd;
    }
    static constexpr std::string_view kTokens[5]{"part", "disc", "disk", "cd", "pt"};
    for (const std::string_view tok : kTokens) {
        if (kwEnd < tok.size()) {
            continue;
        }
        const std::size_t kwStart{kwEnd - tok.size()};
        if (!tfm::file::equalsIgnoreCase(stem.substr(kwStart, tok.size()), tok)) {
            continue;
        }
        if (kwStart == 0U) {
            return stem;
        }
        const char sep{stem[kwStart - 1U]};
        if (sep == ' ' || sep == '.' || sep == '-' || sep == '_') {
            std::size_t trimmed{kwStart};
            while (trimmed > 0U && (stem[trimmed - 1U] == ' ' || stem[trimmed - 1U] == '.' ||
                                    stem[trimmed - 1U] == '-' || stem[trimmed - 1U] == '_')) {
                --trimmed;
            }
            if (trimmed > 0U) {
                return stem.substr(0U, trimmed);
            }
        }
    }
    return stem;
}

std::vector<std::string> NfoNamingPolicy::resolveMoviePaths(const Movie& movie,
                                                            const NfoNamingPolicy& policy,
                                                            bool isMultiMovieDir) {
    std::vector<std::string> out{};
    const std::string_view primary{primaryRelPathOf(movie)};
    if (primary.empty()) {
        return out;
    }
    const std::optional<tfm::file::RelativePath> validPrimary{
        tfm::file::RelativePath::create(primary)};
    if (!validPrimary.has_value()) {
        return out;
    }
    const std::string& normPrimary{validPrimary->str()};
    const DiscLayoutKind discKind{detectDiscLayout(normPrimary)};
    const std::string movieRoot{movieRootDirOf(normPrimary)};
    const std::string fileDir{parentDirOf(normPrimary)};
    const std::string_view baseName{basenameOf(normPrimary)};
    const std::string_view rawStem{tfm::file::FileClassifier::stemOf(baseName)};
    const std::string_view cleanStem{stripStackingSuffix(rawStem)};

    const std::vector<MovieNfoFilename>& requested{policy.movieFilenames};
    const bool dropGeneric{isMultiMovieDir && policy.skipGenericForMultiMovieDir};

    std::size_t processed{0U};
    for (const MovieNfoFilename kind : requested) {
        if (processed >= kMaxFilenames) {
            break;
        }
        ++processed;
        if (dropGeneric &&
            ((kind == MovieNfoFilename::MovieNfo) || (kind == MovieNfoFilename::DirectoryNfo))) {
            continue;
        }
        const std::string candidate{resolveSingleTarget(
            kind, discKind, policy.discPlacement, movieRoot, fileDir, cleanStem)};
        if (!candidate.empty()) {
            appendUniqueValidated(out, candidate);
        }
    }

    // Guarantee at least one safe target when policy was empty or only had dropped generic entries.
    if (out.empty()) {
        const std::string fallback{resolveSingleTarget(
            MovieNfoFilename::FilenameNfo, discKind, policy.discPlacement,
            movieRoot, fileDir, cleanStem)};
        if (!fallback.empty()) {
            appendUniqueValidated(out, fallback);
        }
    }
    return out;
}

std::string NfoNamingPolicy::selectPrimaryNfo(const std::vector<std::string>& nfoRelPaths,
                                              const Movie& movie,
                                              const NfoNamingPolicy& policy) {
    if (nfoRelPaths.empty()) {
        return std::string{};
    }
    // 1. Prefer exact match to configured policy targets in priority order.
    const std::vector<std::string> preferred{resolveMoviePaths(movie, policy, false)};
    for (const std::string& target : preferred) {
        for (const std::string& cand : nfoRelPaths) {
            if (tfm::file::equalsIgnoreCase(cand, target)) {
                return cand;
            }
        }
    }
    // 2. Fallback hierarchy: disc NFOs -> <stem>.nfo -> movie.nfo -> first candidate.
    for (const std::string& cand : nfoRelPaths) {
        const std::string_view leaf{basenameOf(cand)};
        if (tfm::file::equalsIgnoreCase(leaf, "VIDEO_TS.nfo") ||
            tfm::file::equalsIgnoreCase(leaf, "index.nfo")) {
            return cand;
        }
    }
    NfoNamingPolicy stemOnly{};
    stemOnly.movieFilenames = {MovieNfoFilename::FilenameNfo};
    const std::vector<std::string> stemTargets{resolveMoviePaths(movie, stemOnly, false)};
    for (const std::string& target : stemTargets) {
        for (const std::string& cand : nfoRelPaths) {
            if (tfm::file::equalsIgnoreCase(cand, target)) {
                return cand;
            }
        }
    }
    for (const std::string& cand : nfoRelPaths) {
        if (tfm::file::equalsIgnoreCase(basenameOf(cand), "movie.nfo")) {
            return cand;
        }
    }
    return nfoRelPaths.front();
}

} // namespace tfm::media
