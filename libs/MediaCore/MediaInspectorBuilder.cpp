/// @file MediaInspectorBuilder.cpp
/// @brief Implementation of zero-Qt MediaInspectorBuilder for Rich Visual Inspector Panel.
#include "MediaInspectorBuilder.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "FileTypes.h"
#include "IFileSystem.h"
#include "MediaInfoFormatter.h"
#include "MediaValueObjects.h"

namespace tfm::media {

namespace {

[[nodiscard]] bool isHttpUrl(std::string_view value) noexcept {
    if (value.size() >= 7U && tfm::file::equalsIgnoreCase(value.substr(0U, 7U), "http://")) {
        return true;
    }
    if (value.size() >= 8U && tfm::file::equalsIgnoreCase(value.substr(0U, 8U), "https://")) {
        return true;
    }
    return false;
}

[[nodiscard]] bool isDigitsOnly(std::string_view id, std::size_t maxLen) noexcept {
    if (id.empty() || (id.size() > maxLen)) {
        return false;
    }
    for (const char ch : id) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool isImdbIdValid(std::string_view id) noexcept {
    if ((id.size() < 4U) || (id.size() > 16U)) {
        return false;
    }
    if ((id[0U] != 't') || (id[1U] != 't')) {
        return false;
    }
    return isDigitsOnly(id.substr(2U), 14U);
}

[[nodiscard]] bool isTvdbSlugValid(std::string_view id) noexcept {
    if (id.empty() || (id.size() > MediaInspectorBuilder::kMaxIdLen)) {
        return false;
    }
    for (const char ch : id) {
        const bool ok{tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) || (ch == '-')};
        if (!ok) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool isAbsoluteLocalPath(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    if ((path[0U] == '/') || (path[0U] == '\\')) {
        return true;
    }
    return (path.size() >= 3U) && tfm::file::isAsciiAlpha(path[0U]) && (path[1U] == ':') &&
           ((path[2U] == '/') || (path[2U] == '\\'));
}

[[nodiscard]] std::string joinLocalPath(std::string_view root, std::string_view rel) {
    if (rel.empty()) {
        return {};
    }
    if (isAbsoluteLocalPath(rel) || root.empty()) {
        return std::string{rel};
    }
    std::string out{root};
    if ((out.back() != '/') && (out.back() != '\\')) {
        out.push_back('/');
    }
    out.append(rel);
    return out;
}

[[nodiscard]] std::string parentDirOf(std::string_view path) {
    const std::size_t slash{path.find_last_of("/\\")};
    if (slash == std::string_view::npos) {
        return {};
    }
    return std::string{path.substr(0U, slash)};
}

[[nodiscard]] std::string sanitizeActorStem(std::string_view rawName) {
    std::string out{};
    out.reserve(rawName.size());
    bool prevUnderscore{false};
    for (const char ch : rawName) {
        if ((ch == ' ') || (ch == '\t') || (ch == '_') || (ch == '/')) {
            if (!out.empty() && !prevUnderscore) {
                out.push_back('_');
                prevUnderscore = true;
            }
            continue;
        }
        const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
        if ((byte < 0x20U) || (ch == '<') || (ch == '>') || (ch == ':') || (ch == '"') ||
            (ch == '\\') || (ch == '|') || (ch == '?') || (ch == '*')) {
            continue;
        }
        out.push_back(ch);
        prevUnderscore = false;
    }
    while (!out.empty() && ((out.back() == '_') || (out.back() == '.'))) {
        out.pop_back();
    }
    return out;
}

[[nodiscard]] std::string resolveLocalArtwork(const std::vector<ArtworkRef>& artwork,
                                              ArtworkKind primary,
                                              ArtworkKind fallback,
                                              std::string_view root,
                                              const tfm::file::IFileSystem* fs) {
    auto tryKind = [&](ArtworkKind target) -> std::string {
        for (const ArtworkRef& ref : artwork) {
            if ((ref.kind != target) || ref.urlOrPath.empty() || isHttpUrl(ref.urlOrPath)) {
                continue;
            }
            const std::string full{joinLocalPath(root, ref.urlOrPath)};
            if ((fs == nullptr) || fs->exists(full)) {
                return full;
            }
        }
        return {};
    };

    std::string hit{tryKind(primary)};
    if (!hit.empty() || (fallback == primary)) {
        return hit;
    }
    return tryKind(fallback);
}

[[nodiscard]] std::vector<ExternalLink> collectLinks(const std::vector<ExternalId>& ids,
                                                     bool isTvShow) {
    std::vector<ExternalLink> out{};
    for (const ExternalId& ext : ids) {
        ExternalLink link{};
        if (MediaInspectorBuilder::buildExternalLink(ext, isTvShow, link)) {
            out.push_back(std::move(link));
        }
    }
    return out;
}

[[nodiscard]] std::vector<CastCard> collectCast(const std::vector<Person>& cast,
                                                std::string_view libraryRoot,
                                                std::string_view entityDir,
                                                const tfm::file::IFileSystem* fs) {
    static constexpr std::array<std::string_view, 4U> kExts{"jpg", "jpeg", "png", "webp"};
    std::vector<CastCard> out{};
    const std::size_t count{
        (cast.size() > MediaInspectorBuilder::kMaxCastCards)
            ? MediaInspectorBuilder::kMaxCastCards
            : cast.size()};
    out.reserve(count);

    for (std::size_t i{0U}; i < count; ++i) {
        const Person& p{cast[i]};
        CastCard card{};
        card.name = p.name;
        card.role = p.role;

        if (!p.thumbUrl.empty() && !isHttpUrl(p.thumbUrl)) {
            const std::string candidate{joinLocalPath(libraryRoot, p.thumbUrl)};
            if ((fs == nullptr) || fs->exists(candidate)) {
                card.thumbPath = candidate;
            }
        }

        if (card.thumbPath.empty() && (fs != nullptr) && !entityDir.empty()) {
            const std::string stem{sanitizeActorStem(p.name)};
            if (!stem.empty()) {
                for (const std::string_view ext : kExts) {
                    std::string probe{entityDir};
                    if ((probe.back() != '/') && (probe.back() != '\\')) {
                        probe.push_back('/');
                    }
                    probe.append(".actors/");
                    probe.append(stem);
                    probe.push_back('.');
                    probe.append(ext);
                    if (fs->exists(probe)) {
                        card.thumbPath = std::move(probe);
                        break;
                    }
                }
            }
        }

        out.push_back(std::move(card));
    }
    return out;
}

[[nodiscard]] std::string findPrimaryVideoPath(const std::vector<MediaFile>& files,
                                               std::string_view root) {
    for (const MediaFile& f : files) {
        if ((f.kind == tfm::file::MediaFileKind::Video) && !f.relativePath.empty()) {
            return joinLocalPath(root, f.relativePath);
        }
    }
    if (!files.empty() && !files[0U].relativePath.empty()) {
        return joinLocalPath(root, files[0U].relativePath);
    }
    return {};
}

} // namespace

bool MediaInspectorBuilder::buildExternalLink(const ExternalId& ext,
                                              bool isTvShow,
                                              ExternalLink& outLink) {
    outLink = {};
    if (ext.provider == ExternalProvider::Imdb) {
        if (!isImdbIdValid(ext.id)) {
            return false;
        }
        outLink.label = "IMDb";
        outLink.url = "https://www.imdb.com/title/" + ext.id + "/";
        return true;
    }
    if (ext.provider == ExternalProvider::Tmdb) {
        if (!isDigitsOnly(ext.id, 12U)) {
            return false;
        }
        outLink.label = "TMDb";
        outLink.url = isTvShow ? ("https://www.themoviedb.org/tv/" + ext.id)
                               : ("https://www.themoviedb.org/movie/" + ext.id);
        return true;
    }
    if (ext.provider == ExternalProvider::Tvdb) {
        if (!isTvdbSlugValid(ext.id)) {
            return false;
        }
        outLink.label = "TVDb";
        outLink.url = "https://thetvdb.com/series/" + ext.id;
        return true;
    }
    return false;
}

InspectorViewData MediaInspectorBuilder::fromMovie(const Movie& movie,
                                                   std::string_view libraryRoot,
                                                   const tfm::file::IFileSystem* fs) {
    InspectorViewData out{};
    out.heading = movie.title;

    if (movie.year.has_value()) {
        out.subheading = std::to_string(movie.year->value());
    }
    if (!movie.certification.empty()) {
        if (!out.subheading.empty()) {
            out.subheading.append(" | ");
        }
        out.subheading.append(movie.certification);
    }
    if (movie.runtime.has_value()) {
        if (!out.subheading.empty()) {
            out.subheading.append(" | ");
        }
        out.subheading.append(std::to_string(movie.runtime->value()));
        out.subheading.append(" min");
    }

    out.detailsText = MediaInfoFormatter::formatMovieDetails(movie);
    out.primaryMediaPath = findPrimaryVideoPath(movie.files, libraryRoot);
    out.mediaFolderPath = parentDirOf(out.primaryMediaPath);
    out.posterPath = resolveLocalArtwork(
        movie.artwork, ArtworkKind::Poster, ArtworkKind::KeyArt, libraryRoot, fs);
    out.fanartPath = resolveLocalArtwork(
        movie.artwork, ArtworkKind::Fanart, ArtworkKind::Thumb, libraryRoot, fs);
    out.externalLinks = collectLinks(movie.externalIds, false);
    out.castCards = collectCast(movie.cast, libraryRoot, out.mediaFolderPath, fs);
    return out;
}

InspectorViewData MediaInspectorBuilder::fromTvShow(const TvShow& show,
                                                    std::string_view libraryRoot,
                                                    const tfm::file::IFileSystem* fs) {
    InspectorViewData out{};
    out.heading = show.title;
    if (show.year.has_value()) {
        out.subheading = std::to_string(show.year->value());
    }
    if (!show.status.empty()) {
        if (!out.subheading.empty()) {
            out.subheading.append(" | ");
        }
        out.subheading.append(show.status);
    }
    if (!show.certification.empty()) {
        if (!out.subheading.empty()) {
            out.subheading.append(" | ");
        }
        out.subheading.append(show.certification);
    }

    out.detailsText = MediaInfoFormatter::formatShowDetails(show);

    for (const Season& season : show.seasons) {
        for (const Episode& ep : season.episodes) {
            const std::string epPath{findPrimaryVideoPath(ep.files, libraryRoot)};
            if (!epPath.empty()) {
                out.primaryMediaPath = epPath;
                out.mediaFolderPath = parentDirOf(epPath);
                break;
            }
        }
        if (!out.primaryMediaPath.empty()) {
            break;
        }
    }

    out.posterPath = resolveLocalArtwork(
        show.artwork, ArtworkKind::Poster, ArtworkKind::SeasonPoster, libraryRoot, fs);
    out.fanartPath = resolveLocalArtwork(
        show.artwork, ArtworkKind::Fanart, ArtworkKind::Banner, libraryRoot, fs);
    out.externalLinks = collectLinks(show.externalIds, true);
    out.castCards = collectCast(show.cast, libraryRoot, out.mediaFolderPath, fs);
    return out;
}

InspectorViewData MediaInspectorBuilder::fromSong(const Song& song,
                                                  std::string_view libraryRoot,
                                                  const tfm::file::IFileSystem* fs) {
    InspectorViewData out{};
    out.heading = song.title;
    if (!song.artistName.empty()) {
        out.subheading = song.artistName;
    }
    if (!song.albumTitle.empty()) {
        if (!out.subheading.empty()) {
            out.subheading.append(" - ");
        }
        out.subheading.append(song.albumTitle);
    }
    if (song.year.has_value()) {
        if (!out.subheading.empty()) {
            out.subheading.append(" (");
            out.subheading.append(std::to_string(song.year->value()));
            out.subheading.push_back(')');
        } else {
            out.subheading = std::to_string(song.year->value());
        }
    }

    out.detailsText = MediaInfoFormatter::formatSongDetails(song);
    if (!song.file.relativePath.empty()) {
        out.primaryMediaPath = joinLocalPath(libraryRoot, song.file.relativePath);
        out.mediaFolderPath = parentDirOf(out.primaryMediaPath);
    }
    if ((fs != nullptr) && !out.mediaFolderPath.empty()) {
        static constexpr std::array<std::string_view, 3U> kCovers{
            "cover.jpg", "cover.png", "folder.jpg"};
        for (const std::string_view name : kCovers) {
            std::string probe{out.mediaFolderPath};
            if ((probe.back() != '/') && (probe.back() != '\\')) {
                probe.push_back('/');
            }
            probe.append(name);
            if (fs->exists(probe)) {
                out.posterPath = std::move(probe);
                break;
            }
        }
    }
    return out;
}

} // namespace tfm::media
