/// @file MovieSetArtwork.cpp
/// @brief Implementation of zero-Qt MovieSetArtwork path resolver and local asset discovery.
#include "MovieSetArtwork.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "IFileSystem.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool isIllegalPathChar(char ch) noexcept {
    const auto u{static_cast<unsigned char>(ch)};
    if (u < 0x20U) {
        return true;
    }
    switch (ch) {
        case '<':
        case '>':
        case ':':
        case '"':
        case '/':
        case '\\':
        case '|':
        case '?':
        case '*':
            return true;
        default:
            return false;
    }
}

[[nodiscard]] bool isSafeRelFolder(std::string_view folder) noexcept {
    if (folder.empty() || folder.front() == '/' || folder.front() == '\\') {
        return false;
    }
    if (folder.find('\0') != std::string_view::npos ||
        folder.find('\\') != std::string_view::npos) {
        return false;
    }
    std::size_t pos{0U};
    while (pos <= folder.size()) {
        const std::size_t slash{folder.find('/', pos)};
        const std::size_t end{(slash == std::string_view::npos) ? folder.size() : slash};
        const std::string_view seg{folder.substr(pos, end - pos)};
        if (seg == ".." || seg == ".") {
            return false;
        }
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1U;
    }
    return true;
}

[[nodiscard]] bool isAllAsciiDigits(std::string_view sv) noexcept {
    if (sv.empty()) {
        return false;
    }
    for (const char ch : sv) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string findTmdbDigits(const MovieSet& set) {
    for (const ExternalId& eid : set.externalIds) {
        if (eid.provider == ExternalProvider::Tmdb && isAllAsciiDigits(eid.id)) {
            return eid.id;
        }
    }
    return {};
}

[[nodiscard]] std::string_view setKindSlug(ArtworkKind kind) noexcept {
    switch (kind) {
        case ArtworkKind::Poster:
            return "poster";
        case ArtworkKind::Fanart:
            return "fanart";
        case ArtworkKind::Banner:
            return "banner";
        case ArtworkKind::ClearLogo:
            return "clearlogo";
        case ArtworkKind::ClearArt:
            return "clearart";
        case ArtworkKind::DiscArt:
            return "discart";
        case ArtworkKind::Thumb:
            return "thumb";
        case ArtworkKind::KeyArt:
            return "keyart";
        default:
            return {};
    }
}

[[nodiscard]] std::string normalizeExt(std::string_view ext) {
    if (!ext.empty() && ext.front() == '.') {
        ext.remove_prefix(1U);
    }
    std::string low{};
    low.reserve(ext.size());
    for (const char ch : ext) {
        low.push_back(tfm::file::toLowerAscii(ch));
    }
    if (low == "jpg" || low == "jpeg" || low == "png" || low == "webp") {
        return low;
    }
    return {};
}

} // namespace

std::string MovieSetArtwork::sanitizeName(std::string_view name) {
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t' ||
                             name.front() == '\r' || name.front() == '\n')) {
        name.remove_prefix(1U);
    }
    std::string out{};
    out.reserve(name.size());
    for (const char ch : name) {
        out.push_back(isIllegalPathChar(ch) ? '_' : ch);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.' ||
                            out.back() == '\t' || out.back() == '\r' ||
                            out.back() == '\n')) {
        out.pop_back();
    }
    if (out.empty() || out == "." || out == "..") {
        return {};
    }
    return out;
}

std::string MovieSetArtwork::resolveFolderName(const MovieSet& set,
                                               SetIdSuffix idSuffix) {
    std::string base{sanitizeName(set.name)};
    if (base.empty()) {
        return {};
    }
    if (idSuffix == SetIdSuffix::None) {
        return base;
    }
    const std::string tmdbId{findTmdbDigits(set)};
    if (tmdbId.empty()) {
        return base;
    }
    if (idSuffix == SetIdSuffix::TmdbCurly) {
        return base + " {tmdb-" + tmdbId + "}";
    }
    return base + " [tmdbid=" + tmdbId + "]";
}

std::string MovieSetArtwork::resolvePath(const SetArtworkPolicy& policy,
                                         const MovieSet& set,
                                         ArtworkKind kind,
                                         std::string_view ext) {
    if (!isSafeRelFolder(policy.artworkFolder)) {
        return {};
    }
    const std::string_view slug{setKindSlug(kind)};
    const std::string normExt{normalizeExt(ext)};
    const std::string folderName{resolveFolderName(set, policy.idSuffix)};
    if (slug.empty() || normExt.empty() || folderName.empty()) {
        return {};
    }

    std::string root{policy.artworkFolder};
    while (!root.empty() && root.back() == '/') {
        root.pop_back();
    }
    if (root.empty()) {
        return {};
    }
    if (policy.layout == SetArtworkLayout::KodiSubfolder) {
        return root + "/" + folderName + "/" + std::string{slug} + "." + normExt;
    }
    return root + "/" + folderName + "-" + std::string{slug} + "." + normExt;
}

std::vector<ArtworkRef> MovieSetArtwork::discoverLocal(
    const tfm::file::IFileSystem& fs,
    std::string_view rootDir,
    const SetArtworkPolicy& policy,
    const MovieSet& set) {
    std::vector<ArtworkRef> found{};
    const ArtworkKind kKinds[]{
        ArtworkKind::Poster, ArtworkKind::Fanart, ArtworkKind::Banner,
        ArtworkKind::ClearLogo, ArtworkKind::ClearArt, ArtworkKind::DiscArt,
        ArtworkKind::Thumb, ArtworkKind::KeyArt};
    const std::string_view kExts[]{"jpg", "png", "webp"};

    std::string prefix{rootDir};
    while (!prefix.empty() && (prefix.back() == '/' || prefix.back() == '\\')) {
        prefix.pop_back();
    }

    for (const ArtworkKind kind : kKinds) {
        for (const std::string_view ext : kExts) {
            const std::string rel{resolvePath(policy, set, kind, ext)};
            if (rel.empty()) {
                continue;
            }
            const std::string full{prefix.empty() ? rel : (prefix + "/" + rel)};
            if (fs.exists(full)) {
                found.push_back({full, kind});
                break;
            }
        }
    }
    return found;
}

} // namespace tfm::media
