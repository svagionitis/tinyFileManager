/// @file NfoCodec.h
/// @brief Kodi/Jellyfin/Plex-compatible NFO XML reader and writer for Movies, TV Shows, and Episodes.
#pragma once

#include <string>
#include <string_view>

#include "MediaEntities.h"
#include "XmlLite.h"

namespace tfm::media {

/// @class NfoCodec
/// @brief Serializes and parses Kodi-compatible .nfo XML files per docs/protocols/nfo_schema.md.
class NfoCodec final {
public:
    /// @brief Parse a Kodi <movie> NFO XML document into a Movie entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outMovie Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on malformed/wrong-root input.
    [[nodiscard]] static XmlError parseMovieNfo(std::string_view xml, Movie& outMovie);

    /// @brief Serialize a Movie entity into a Kodi <movie> NFO XML document.
    /// @param[in] movie Source movie entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeMovieNfo(const Movie& movie);

    /// @brief Parse a Kodi <tvshow> NFO XML document into a TvShow entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outShow Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on failure.
    [[nodiscard]] static XmlError parseTvShowNfo(std::string_view xml, TvShow& outShow);

    /// @brief Serialize a TvShow entity into a Kodi <tvshow> NFO XML document.
    /// @param[in] show Source TV show entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeTvShowNfo(const TvShow& show);

    /// @brief Parse a Kodi <episodedetails> NFO XML document into an Episode entity.
    /// @param[in] xml UTF-8 NFO XML payload.
    /// @param[out] outEp Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on failure.
    [[nodiscard]] static XmlError parseEpisodeNfo(std::string_view xml, Episode& outEp);

    /// @brief Serialize an Episode entity into a Kodi <episodedetails> NFO XML document.
    /// @param[in] ep Source episode entity.
    /// @return UTF-8 XML string.
    [[nodiscard]] static std::string writeEpisodeNfo(const Episode& ep);
};

} // namespace tfm::media
