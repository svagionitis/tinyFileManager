/// @file NfoCodec.h
/// @brief Multi-dialect NFO XML reader/writer (Kodi v17+, Kodi v16, Jellyfin/Emby, Plex, MediaPortal).
#pragma once

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "MediaEntities.h"
#include "XmlLite.h"

namespace tfm::media {

/// @enum NfoDialect
/// @brief Supported media-server NFO XML dialects.
enum class NfoDialect : std::uint8_t {
    Kodi = 0U,   ///< Kodi v17+ (modern <uniqueid>, <ratings>, <set><name>, HDR streamdetails).
    KodiLegacy,  ///< Kodi v16 / XBMC legacy (<id>, flat <rating>/<votes>, flat <set>).
    Jellyfin,    ///< Jellyfin / Emby (<lockdata>, <imdbid>/<tmdbid>/<tvdbid>, <uniqueid>).
    Plex,        ///< Plex XBMCnfoImporter (<id> + <tmdbid> + <uniqueid>, flat <set>).
    MediaPortal  ///< MediaPortal MyVideos/MovingPictures (<id>/<imdb>, <sets><set>, flat <rating>).
};

/// @struct NfoWriteOpts
/// @brief Options controlling NFO XML serialization dialect and optional blocks.
struct NfoWriteOpts final {
    NfoDialect dialect{NfoDialect::Kodi};
    bool lockData{false};             ///< Emitted as <lockdata>true|false</lockdata> in Jellyfin dialect.
    bool includeStreamDetails{true};  ///< Emit <fileinfo><streamdetails> when probed TechInfo exists.
};

/// @class NfoCodec
/// @brief Serializes and parses multi-dialect .nfo XML files per docs/protocols/nfo_schema.md.
class NfoCodec final {
public:
    /// @brief Return canonical lowercase ASCII slug for an NfoDialect (zero-heap).
    /// @param[in] dialect Target NFO dialect.
    /// @return Static ASCII slug ("kodi", "kodi-legacy", "jellyfin", "plex", "mediaportal").
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view dialectSlug(NfoDialect dialect) noexcept;

    /// @brief Parse an NfoDialect from an ASCII slug case-insensitively (zero-heap).
    /// @param[in] text Input slug (e.g. "kodi", "kodi-v16", "xbmc", "jellyfin", "emby", "plex", "mp").
    /// @param[out] outDialect Populated on true return.
    /// @return True if recognized; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseDialect(std::string_view text, NfoDialect& outDialect) noexcept;

    /// @brief Heuristically detect the NFO dialect of an XML document within XmlLite safety bounds.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @return Detected NfoDialect (defaults to NfoDialect::Kodi if ambiguous or invalid).
    [[nodiscard]] static NfoDialect detectDialect(std::string_view xml);

    /// @brief Parse a <movie> NFO XML document (any supported dialect) into a Movie entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outMovie Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on malformed/wrong-root input.
    [[nodiscard]] static XmlError parseMovieNfo(std::string_view xml, Movie& outMovie);

    /// @brief Serialize a Movie entity into a Kodi v17+ <movie> NFO XML document.
    /// @param[in] movie Source movie entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeMovieNfo(const Movie& movie);

    /// @brief Serialize a Movie entity into a <movie> NFO XML document in the requested dialect.
    /// @param[in] movie Source movie entity.
    /// @param[in] opts Dialect and optional block controls.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeMovieNfo(const Movie& movie, const NfoWriteOpts& opts);

    /// @brief Parse a <tvshow> NFO XML document (any supported dialect) into a TvShow entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outShow Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on failure.
    [[nodiscard]] static XmlError parseTvShowNfo(std::string_view xml, TvShow& outShow);

    /// @brief Serialize a TvShow entity into a Kodi v17+ <tvshow> NFO XML document.
    /// @param[in] show Source TV show entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeTvShowNfo(const TvShow& show);

    /// @brief Serialize a TvShow entity into a <tvshow> NFO XML document in the requested dialect.
    /// @param[in] show Source TV show entity.
    /// @param[in] opts Dialect and optional block controls.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeTvShowNfo(const TvShow& show, const NfoWriteOpts& opts);

    /// @brief Parse an <episodedetails> NFO XML document (any supported dialect) into an Episode entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outEp Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on failure.
    [[nodiscard]] static XmlError parseEpisodeNfo(std::string_view xml, Episode& outEp);

    /// @brief Serialize an Episode entity into a Kodi v17+ <episodedetails> NFO XML document.
    /// @param[in] ep Source episode entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeEpisodeNfo(const Episode& ep);

    /// @brief Serialize an Episode entity into an <episodedetails> NFO XML document in the requested dialect.
    /// @param[in] ep Source episode entity.
    /// @param[in] opts Dialect and optional block controls.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeEpisodeNfo(const Episode& ep, const NfoWriteOpts& opts);

    static constexpr std::size_t kMaxMultiEpBlocks{64U};

    /// @brief Parse multiple consecutive <episodedetails> blocks from a single NFO XML file.
    [[nodiscard]] static XmlError parseMultiEpNfo(std::string_view xml,
                                                  std::vector<Episode>& outEps);

    /// @brief Serialize multiple Episode entities into one Kodi multi-block NFO XML string.
    [[nodiscard]] static std::string writeMultiEpNfo(const std::vector<Episode>& eps,
                                                     const NfoWriteOpts& opts = {});

    /// @brief Parse an <artist> NFO XML document (any supported dialect) into an Artist entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outArtist Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on failure.
    [[nodiscard]] static XmlError parseArtistNfo(std::string_view xml, Artist& outArtist);

    /// @brief Serialize an Artist entity into a Kodi v17+ <artist> NFO XML document.
    /// @param[in] artist Source artist entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeArtistNfo(const Artist& artist);

    /// @brief Serialize an Artist entity into an <artist> NFO XML document in the requested dialect.
    /// @param[in] artist Source artist entity.
    /// @param[in] opts Dialect and optional block controls.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeArtistNfo(const Artist& artist, const NfoWriteOpts& opts);

    /// @brief Parse an <album> NFO XML document (any supported dialect) into an Album entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outAlbum Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on failure.
    [[nodiscard]] static XmlError parseAlbumNfo(std::string_view xml, Album& outAlbum);

    /// @brief Serialize an Album entity into a Kodi v17+ <album> NFO XML document.
    /// @param[in] album Source album entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeAlbumNfo(const Album& album);

    /// @brief Serialize an Album entity into an <album> NFO XML document in the requested dialect.
    /// @param[in] album Source album entity.
    /// @param[in] opts Dialect and optional block controls.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeAlbumNfo(const Album& album, const NfoWriteOpts& opts);
};

} // namespace tfm::media
