/// @file NfoCodecMusic.cpp
/// @brief Artist and Album NFO codec.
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

XmlError NfoCodec::parseArtistNfo(std::string_view xml, Artist& outArtist) {
    XmlNode root{};
    const XmlError err{XmlLite::parse(xml, root)};
    if (err != XmlError::Ok) {
        return err;
    }
    if (root.tag != "artist") {
        return XmlError::MalformedSyntax;
    }

    outArtist = Artist{};
    for (const XmlNode& child : root.children) {
        if (child.tag == "name") {
            outArtist.name = std::string{trimWs(child.text)};
        } else if (child.tag == "sortname") {
            outArtist.sortName = std::string{trimWs(child.text)};
        } else if (child.tag == "biography") {
            outArtist.biography = std::string{trimWs(child.text)};
        } else if (child.tag == "genre") {
            const std::string_view g{trimWs(child.text)};
            if (!g.empty()) {
                outArtist.genres.emplace_back(g);
            }
        } else if ((child.tag == "musicBrainzArtistID") || (child.tag == "musicbrainzartistid")) {
            parseNamedId(child.text, ExternalProvider::MusicBrainz, true, outArtist.externalIds);
        } else if (child.tag == "uniqueid") {
            parseUniqueId(child, outArtist.externalIds);
        }
    }
    return XmlError::Ok;
}

std::string NfoCodec::writeArtistNfo(const Artist& artist) {
    return writeArtistNfo(artist, NfoWriteOpts{});
}

std::string NfoCodec::writeArtistNfo(const Artist& artist, const NfoWriteOpts& opts) {
    XmlNode root{};
    root.tag = "artist";
    addTextIfNotEmpty(root, "name", artist.name);
    addTextIfNotEmpty(root, "sortname", artist.sortName);
    addTextIfNotEmpty(root, "biography", artist.biography);
    for (const std::string& g : artist.genres) {
        addTextIfNotEmpty(root, "genre", g);
    }
    const std::string mbid{findIdByProvider(artist.externalIds, ExternalProvider::MusicBrainz)};
    if (opts.dialect == NfoDialect::Jellyfin) {
        addTextIfNotEmpty(root, "musicbrainzartistid", mbid);
        writeUniqueIds(root, artist.externalIds);
    } else if ((opts.dialect == NfoDialect::KodiLegacy) ||
               (opts.dialect == NfoDialect::MediaPortal)) {
        addTextIfNotEmpty(root, "musicBrainzArtistID", mbid);
    } else {
        writeUniqueIds(root, artist.externalIds);
    }
    writeLockData(root, opts);
    return XmlLite::serialize(root);
}

XmlError NfoCodec::parseAlbumNfo(std::string_view xml, Album& outAlbum) {
    XmlNode root{};
    const XmlError err{XmlLite::parse(xml, root)};
    if (err != XmlError::Ok) {
        return err;
    }
    if (root.tag != "album") {
        return XmlError::MalformedSyntax;
    }

    outAlbum = Album{};
    for (const XmlNode& child : root.children) {
        if (child.tag == "title") {
            outAlbum.title = std::string{trimWs(child.text)};
        } else if (child.tag == "artist") {
            outAlbum.artistName = std::string{trimWs(child.text)};
        } else if (child.tag == "review") {
            outAlbum.review = std::string{trimWs(child.text)};
        } else if (child.tag == "year") {
            std::uint32_t yr{0U};
            if (parseU32(child.text, yr) && yr <= 0xFFFFU) {
                outAlbum.year = ReleaseYear::create(static_cast<std::uint16_t>(yr));
            }
        } else if (child.tag == "genre") {
            const std::string_view g{trimWs(child.text)};
            if (!g.empty()) {
                outAlbum.genres.emplace_back(g);
            }
        } else if ((child.tag == "musicBrainzAlbumID") || (child.tag == "musicbrainzalbumid")) {
            parseNamedId(child.text, ExternalProvider::MusicBrainz, true, outAlbum.externalIds);
        } else if (child.tag == "uniqueid") {
            parseUniqueId(child, outAlbum.externalIds);
        } else if (child.tag == "track") {
            Song song{};
            song.artistName = outAlbum.artistName;
            song.albumTitle = outAlbum.title;
            if (const XmlNode* t{child.findChild("title")}; t != nullptr) {
                song.title = std::string{trimWs(t->text)};
            }
            if (const XmlNode* p{child.findChild("position")}; p != nullptr) {
                std::uint32_t posVal{0U};
                if (parseU32(p->text, posVal) && posVal <= 0xFFFFU) {
                    song.trackNumber = TrackNumber::create(static_cast<std::uint16_t>(posVal));
                }
            }
            if (const XmlNode* d{child.findChild("duration")}; d != nullptr) {
                std::uint32_t durSec{0U};
                if (parseU32(d->text, durSec)) {
                    song.durationSec = durSec;
                }
            }
            if (!song.title.empty()) {
                outAlbum.songs.push_back(std::move(song));
            }
        }
    }
    return XmlError::Ok;
}

std::string NfoCodec::writeAlbumNfo(const Album& album) {
    return writeAlbumNfo(album, NfoWriteOpts{});
}

std::string NfoCodec::writeAlbumNfo(const Album& album, const NfoWriteOpts& opts) {
    XmlNode root{};
    root.tag = "album";
    addTextIfNotEmpty(root, "title", album.title);
    addTextIfNotEmpty(root, "artist", album.artistName);
    if (album.year.has_value()) {
        root.children.push_back(makeTextNode("year", std::to_string(album.year->value())));
    }
    addTextIfNotEmpty(root, "review", album.review);
    for (const std::string& g : album.genres) {
        addTextIfNotEmpty(root, "genre", g);
    }
    const std::string mbid{findIdByProvider(album.externalIds, ExternalProvider::MusicBrainz)};
    if (opts.dialect == NfoDialect::Jellyfin) {
        addTextIfNotEmpty(root, "musicbrainzalbumid", mbid);
        writeUniqueIds(root, album.externalIds);
    } else if ((opts.dialect == NfoDialect::KodiLegacy) ||
               (opts.dialect == NfoDialect::MediaPortal)) {
        addTextIfNotEmpty(root, "musicBrainzAlbumID", mbid);
    } else {
        writeUniqueIds(root, album.externalIds);
    }
    writeLockData(root, opts);
    for (const Song& s : album.songs) {
        XmlNode track{};
        track.tag = "track";
        if (s.trackNumber.has_value()) {
            track.children.push_back(makeTextNode("position", std::to_string(s.trackNumber->value())));
        }
        addTextIfNotEmpty(track, "title", s.title);
        if (s.durationSec > 0U) {
            track.children.push_back(makeTextNode("duration", std::to_string(s.durationSec)));
        }
        root.children.push_back(std::move(track));
    }
    return XmlLite::serialize(root);
}


} // namespace tfm::media
