/// @file NfoCodec.cpp
/// @brief Dialect detection and Movie NFO codec.
#include "NfoCodec.h"
#include "NfoCodecHelpers.h"

#include <cstddef>
#include <cstdint>

#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "XmlLite.h"

namespace tfm::media {

std::string_view NfoCodec::dialectSlug(NfoDialect dialect) noexcept {
    switch (dialect) {
        case NfoDialect::Kodi:
            return "kodi";
        case NfoDialect::KodiLegacy:
            return "kodi-legacy";
        case NfoDialect::Jellyfin:
            return "jellyfin";
        case NfoDialect::Plex:
            return "plex";
        case NfoDialect::MediaPortal:
            return "mediaportal";
    }
    return "kodi";
}

bool NfoCodec::parseDialect(std::string_view text, NfoDialect& outDialect) noexcept {
    const std::string_view t{trimWs(text)};
    if (tfm::file::equalsIgnoreCase(t, "kodi") || tfm::file::equalsIgnoreCase(t, "kodi-v17") ||
        tfm::file::equalsIgnoreCase(t, "kodi17")) {
        outDialect = NfoDialect::Kodi;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(t, "kodi-legacy") ||
        tfm::file::equalsIgnoreCase(t, "kodi-v16") ||
        tfm::file::equalsIgnoreCase(t, "kodi16") ||
        tfm::file::equalsIgnoreCase(t, "xbmc")) {
        outDialect = NfoDialect::KodiLegacy;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(t, "jellyfin") || tfm::file::equalsIgnoreCase(t, "emby")) {
        outDialect = NfoDialect::Jellyfin;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(t, "plex")) {
        outDialect = NfoDialect::Plex;
        return true;
    }
    if (tfm::file::equalsIgnoreCase(t, "mediaportal") || tfm::file::equalsIgnoreCase(t, "mp")) {
        outDialect = NfoDialect::MediaPortal;
        return true;
    }
    return false;
}

NfoDialect NfoCodec::detectDialect(std::string_view xml) {
    XmlNode root{};
    if (XmlLite::parse(xml, root) != XmlError::Ok) {
        return NfoDialect::Kodi;
    }

    bool hasUniqueId{false};
    bool hasLegacyId{false};
    bool hasFlatSet{false};
    bool hasFlatRating{false};
    bool hasRatings{false};

    for (const XmlNode& child : root.children) {
        if ((child.tag == "lockdata") || (child.tag == "imdbid") || (child.tag == "tvdbid") ||
            (child.tag == "musicbrainzartistid") || (child.tag == "musicbrainzalbumid")) {
            return NfoDialect::Jellyfin;
        }
        if ((child.tag == "sets") || (child.tag == "imdb")) {
            return NfoDialect::MediaPortal;
        }
        if (child.tag == "uniqueid") {
            hasUniqueId = true;
        } else if (child.tag == "id") {
            hasLegacyId = true;
        } else if (child.tag == "ratings") {
            hasRatings = true;
        } else if (child.tag == "rating") {
            hasFlatRating = true;
        } else if ((child.tag == "set") && (child.findChild("name") == nullptr) &&
                   !trimWs(child.text).empty()) {
            hasFlatSet = true;
        }
    }

    if (hasUniqueId && (hasLegacyId || hasFlatSet)) {
        return NfoDialect::Plex;
    }
    if (!hasUniqueId && (hasLegacyId || hasFlatSet || (hasFlatRating && !hasRatings))) {
        return NfoDialect::KodiLegacy;
    }
    return NfoDialect::Kodi;
}

XmlError NfoCodec::parseMovieNfo(std::string_view xml, Movie& outMovie) {
    XmlNode root{};
    const XmlError err{XmlLite::parse(xml, root)};
    if (err != XmlError::Ok) {
        return err;
    }
    if (root.tag != "movie") {
        return XmlError::MalformedSyntax;
    }

    outMovie = Movie{};
    std::optional<RatingEntry> legacyRating{};
    std::uint32_t legacyVotes{0U};
    for (const XmlNode& child : root.children) {
        if (child.tag == "title") {
            outMovie.title = std::string{trimWs(child.text)};
        } else if (child.tag == "originaltitle") {
            outMovie.originalTitle = std::string{trimWs(child.text)};
        } else if (child.tag == "sorttitle") {
            outMovie.sortTitle = std::string{trimWs(child.text)};
        } else if (child.tag == "tagline") {
            outMovie.tagline = std::string{trimWs(child.text)};
        } else if (child.tag == "plot") {
            outMovie.plot = std::string{trimWs(child.text)};
        } else if (child.tag == "year") {
            std::uint32_t yr{0U};
            if (parseU32(child.text, yr) && yr <= 0xFFFFU) {
                outMovie.year = ReleaseYear::create(static_cast<std::uint16_t>(yr));
            }
        } else if (child.tag == "runtime") {
            std::uint32_t rt{0U};
            if (parseU32(child.text, rt) && rt <= 0xFFFFU) {
                outMovie.runtime = RuntimeSeconds::fromMinutes(static_cast<std::uint16_t>(rt));
            }
        } else if (child.tag == "rating") {
            float val{0.0F};
            if (parseFloat(child.text, val)) {
                const auto score{RatingScore::create(val)};
                if (score.has_value()) {
                    RatingEntry entry{};
                    entry.source = "default";
                    entry.score = score;
                    entry.isDefault = true;
                    legacyRating = std::move(entry);
                }
            }
        } else if (child.tag == "votes") {
            (void)parseU32(child.text, legacyVotes);
        } else if (child.tag == "ratings") {
            for (const XmlNode& rNode : child.children) {
                if (rNode.tag != "rating") {
                    continue;
                }
                RatingEntry entry{};
                entry.source = std::string{rNode.attr("name")};
                entry.isDefault = tfm::file::equalsIgnoreCase(rNode.attr("default"), "true");
                if (const XmlNode* v{rNode.findChild("value")}; v != nullptr) {
                    float val{0.0F};
                    if (parseFloat(v->text, val)) {
                        entry.score = RatingScore::create(val);
                    }
                }
                if (const XmlNode* vt{rNode.findChild("votes")}; vt != nullptr) {
                    (void)parseU32(vt->text, entry.votes);
                }
                if (entry.score.has_value()) {
                    outMovie.ratings.push_back(std::move(entry));
                }
            }
        } else if (child.tag == "uniqueid") {
            parseUniqueId(child, outMovie.externalIds);
        } else if (child.tag == "id") {
            parseLegacyId(child.text, false, outMovie.externalIds);
        } else if ((child.tag == "imdbid") || (child.tag == "imdb")) {
            parseNamedId(child.text, ExternalProvider::Imdb, true, outMovie.externalIds);
        } else if (child.tag == "tmdbid") {
            parseNamedId(child.text, ExternalProvider::Tmdb, false, outMovie.externalIds);
        } else if (child.tag == "tvdbid") {
            parseNamedId(child.text, ExternalProvider::Tvdb, false, outMovie.externalIds);
        } else if (child.tag == "genre") {
            const std::string_view g{trimWs(child.text)};
            if (!g.empty()) {
                outMovie.genres.emplace_back(g);
            }
        } else if (child.tag == "tag") {
            const std::string_view t{trimWs(child.text)};
            if (!t.empty()) {
                outMovie.tags.emplace_back(t);
            }
        } else if (child.tag == "director") {
            const std::string_view d{trimWs(child.text)};
            if (!d.empty()) {
                outMovie.directors.emplace_back(d);
            }
        } else if (child.tag == "actor") {
            parseActor(child, outMovie.cast);
        } else if (child.tag == "set") {
            if (const XmlNode* n{child.findChild("name")}; n != nullptr) {
                outMovie.setName = std::string{trimWs(n->text)};
            } else {
                const std::string_view flatSet{trimWs(child.text)};
                if (!flatSet.empty()) {
                    outMovie.setName = std::string{flatSet};
                }
            }
        } else if (child.tag == "sets") {
            if (const XmlNode* s{child.findChild("set")}; s != nullptr) {
                const std::string_view mpSet{trimWs(s->text)};
                if (!mpSet.empty()) {
                    outMovie.setName = std::string{mpSet};
                }
            }
        } else if (child.tag == "playcount") {
            (void)parseU32(child.text, outMovie.playCount);
            if (outMovie.playCount > 0U) {
                outMovie.watched = true;
            }
        } else if (child.tag == "watched") {
            outMovie.watched = tfm::file::equalsIgnoreCase(trimWs(child.text), "true");
        } else if ((child.tag == "mpaa") || (child.tag == "certification")) {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outMovie.certification = std::string{v};
            }
        } else if (child.tag == "studio") {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outMovie.studios.emplace_back(v);
            }
        } else if (child.tag == "country") {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outMovie.countries.emplace_back(v);
            }
        } else if (child.tag == "languages") {
            std::string_view rem{trimWs(child.text)};
            while (!rem.empty()) {
                const std::size_t comma{rem.find(',')};
                const std::string_view tok{
                    trimWs((comma == std::string_view::npos) ? rem : rem.substr(0U, comma))};
                if (!tok.empty()) {
                    outMovie.spokenLanguages.emplace_back(tok);
                }
                if (comma == std::string_view::npos) {
                    break;
                }
                rem.remove_prefix(comma + 1U);
            }
        } else if (child.tag == "premiered") {
            outMovie.premiered = std::string{trimWs(child.text)};
        } else if (child.tag == "dateadded") {
            outMovie.dateAdded = std::string{trimWs(child.text)};
        } else if (child.tag == "edition") {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outMovie.edition = parseMediaEdition(v);
                if (outMovie.edition == MediaEdition::Custom) {
                    outMovie.customEdition = std::string{v};
                }
            }
        } else if (child.tag == "source") {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outMovie.mediaSource = parseMediaSource(v);
            }
        } else if ((child.tag == "credits") || (child.tag == "writer")) {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outMovie.writers.emplace_back(v);
            }
        } else if (child.tag == "producer") {
            if (const XmlNode* n{child.findChild("name")}; n != nullptr) {
                const std::string_view v{trimWs(n->text)};
                if (!v.empty()) {
                    outMovie.producers.emplace_back(v);
                }
            } else {
                const std::string_view v{trimWs(child.text)};
                if (!v.empty()) {
                    outMovie.producers.emplace_back(v);
                }
            }
        } else if (child.tag == "trailer") {
            outMovie.trailerUrl = std::string{trimWs(child.text)};
        } else if (child.tag == "top250") {
            std::uint32_t rank{0U};
            if (parseU32(child.text, rank) && (rank <= 250U)) {
                outMovie.top250 = static_cast<std::uint16_t>(rank);
            }
        } else if (child.tag == "lockdata") {
            outMovie.lockData = tfm::file::equalsIgnoreCase(trimWs(child.text), "true");
        } else if (child.tag == "is3d") {
            outMovie.is3D = tfm::file::equalsIgnoreCase(trimWs(child.text), "true");
        } else if (child.tag == "note") {
            outMovie.note = std::string{trimWs(child.text)};
        } else if (child.tag == "offline") {
            outMovie.isOffline = tfm::file::equalsIgnoreCase(trimWs(child.text), "true");
        } else if (child.tag == "fileinfo") {
            parseFileInfo(child, outMovie.files);
        }
    }

    if (outMovie.ratings.empty() && legacyRating.has_value()) {
        legacyRating->votes = legacyVotes;
        outMovie.ratings.push_back(std::move(*legacyRating));
    }
    return XmlError::Ok;
}

std::string NfoCodec::writeMovieNfo(const Movie& movie) {
    return writeMovieNfo(movie, NfoWriteOpts{});
}

std::string NfoCodec::writeMovieNfo(const Movie& movie, const NfoWriteOpts& opts) {
    XmlNode root{};
    root.tag = "movie";

    addTextIfNotEmpty(root, "title", movie.title);
    addTextIfNotEmpty(root, "originaltitle", movie.originalTitle);
    addTextIfNotEmpty(root, "sorttitle", movie.sortTitle);
    if (movie.year.has_value()) {
        root.children.push_back(makeTextNode("year", std::to_string(movie.year->value())));
    }
    addTextIfNotEmpty(root, "tagline", movie.tagline);
    addTextIfNotEmpty(root, "plot", movie.plot);
    if (movie.runtime.has_value()) {
        root.children.push_back(makeTextNode("runtime", std::to_string(movie.runtime->toMinutes())));
    }

    writeRatingsBlock(root, movie.ratings, opts.dialect);
    writeExternalIds(root, movie.externalIds, opts.dialect, false);
    for (const std::string& g : movie.genres) {
        addTextIfNotEmpty(root, "genre", g);
    }
    for (const std::string& t : movie.tags) {
        addTextIfNotEmpty(root, "tag", t);
    }
    for (const std::string& d : movie.directors) {
        addTextIfNotEmpty(root, "director", d);
    }
    for (const std::string& w : movie.writers) {
        addTextIfNotEmpty(root, "credits", w);
    }
    for (const std::string& p : movie.producers) {
        if (!p.empty()) {
            XmlNode prodNode{};
            prodNode.tag = "producer";
            prodNode.children.push_back(makeTextNode("name", p));
            root.children.push_back(std::move(prodNode));
        }
    }
    addTextIfNotEmpty(root, "mpaa", movie.certification);
    for (const std::string& st : movie.studios) {
        addTextIfNotEmpty(root, "studio", st);
    }
    for (const std::string& co : movie.countries) {
        addTextIfNotEmpty(root, "country", co);
    }
    if (!movie.spokenLanguages.empty()) {
        std::string langs{};
        for (std::size_t i{0U}; i < movie.spokenLanguages.size(); ++i) {
            if (i > 0U) {
                langs.append(", ");
            }
            langs.append(movie.spokenLanguages[i]);
        }
        addTextIfNotEmpty(root, "languages", langs);
    }
    addTextIfNotEmpty(root, "premiered", movie.premiered);
    addTextIfNotEmpty(root, "dateadded", movie.dateAdded);
    if (movie.edition != MediaEdition::None) {
        const std::string edStr{
            (movie.edition == MediaEdition::Custom && !movie.customEdition.empty())
                ? movie.customEdition
                : std::string{mediaEditionSlug(movie.edition)}};
        addTextIfNotEmpty(root, "edition", edStr);
    }
    if (movie.mediaSource != MediaSource::Unknown) {
        addTextIfNotEmpty(root, "source", std::string{mediaSourceSlug(movie.mediaSource)});
    }
    addTextIfNotEmpty(root, "trailer", movie.trailerUrl);
    if ((movie.top250 > 0U) && (movie.top250 <= 250U)) {
        root.children.push_back(makeTextNode("top250", std::to_string(movie.top250)));
    }
    addTextIfNotEmpty(root, "note", movie.note);
    if (movie.is3D) {
        root.children.push_back(makeTextNode("is3d", "true"));
    }
    if (movie.isOffline) {
        root.children.push_back(makeTextNode("offline", "true"));
    }
    writeMovieSet(root, movie.setName, opts.dialect);
    writeActors(root, movie.cast);
    NfoWriteOpts effOpts{opts};
    if (movie.lockData) {
        effOpts.lockData = true;
    }
    writeLockData(root, effOpts);
    root.children.push_back(makeTextNode("playcount", std::to_string(movie.playCount)));
    root.children.push_back(makeTextNode("watched", movie.watched ? "true" : "false"));
    if (opts.includeStreamDetails) {
        writeFileInfo(root, movie.files, opts.dialect);
    }

    return XmlLite::serialize(root);
}


} // namespace tfm::media
