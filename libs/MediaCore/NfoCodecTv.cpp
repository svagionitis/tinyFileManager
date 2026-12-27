/// @file NfoCodecTv.cpp
/// @brief TvShow, Episode, and multi-episode NFO codec.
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

XmlError NfoCodec::parseTvShowNfo(std::string_view xml, TvShow& outShow) {
    XmlNode root{};
    const XmlError err{XmlLite::parse(xml, root)};
    if (err != XmlError::Ok) {
        return err;
    }
    if (root.tag != "tvshow") {
        return XmlError::MalformedSyntax;
    }

    outShow = TvShow{};
    for (const XmlNode& child : root.children) {
        if (child.tag == "title") {
            outShow.title = std::string{trimWs(child.text)};
        } else if (child.tag == "originaltitle") {
            outShow.originalTitle = std::string{trimWs(child.text)};
        } else if (child.tag == "plot") {
            outShow.plot = std::string{trimWs(child.text)};
        } else if (child.tag == "status") {
            outShow.status = std::string{trimWs(child.text)};
        } else if (child.tag == "year") {
            std::uint32_t yr{0U};
            if (parseU32(child.text, yr) && yr <= 0xFFFFU) {
                outShow.year = ReleaseYear::create(static_cast<std::uint16_t>(yr));
            }
        } else if (child.tag == "uniqueid") {
            parseUniqueId(child, outShow.externalIds);
        } else if (child.tag == "id") {
            parseLegacyId(child.text, true, outShow.externalIds);
        } else if ((child.tag == "imdbid") || (child.tag == "imdb")) {
            parseNamedId(child.text, ExternalProvider::Imdb, false, outShow.externalIds);
        } else if (child.tag == "tmdbid") {
            parseNamedId(child.text, ExternalProvider::Tmdb, false, outShow.externalIds);
        } else if (child.tag == "tvdbid") {
            parseNamedId(child.text, ExternalProvider::Tvdb, true, outShow.externalIds);
        } else if (child.tag == "genre") {
            const std::string_view g{trimWs(child.text)};
            if (!g.empty()) {
                outShow.genres.emplace_back(g);
            }
        } else if (child.tag == "actor") {
            parseActor(child, outShow.cast);
        } else if ((child.tag == "mpaa") || (child.tag == "certification")) {
            outShow.certification = std::string{trimWs(child.text)};
        } else if ((child.tag == "studio") || (child.tag == "network")) {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outShow.studios.emplace_back(v);
            }
        } else if (child.tag == "country") {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outShow.countries.emplace_back(v);
            }
        } else if (child.tag == "languages") {
            std::string_view rem{trimWs(child.text)};
            while (!rem.empty()) {
                const std::size_t comma{rem.find(',')};
                const std::string_view tok{
                    trimWs((comma == std::string_view::npos) ? rem : rem.substr(0U, comma))};
                if (!tok.empty()) {
                    outShow.spokenLanguages.emplace_back(tok);
                }
                if (comma == std::string_view::npos) {
                    break;
                }
                rem.remove_prefix(comma + 1U);
            }
        } else if (child.tag == "premiered") {
            outShow.premiered = std::string{trimWs(child.text)};
        } else if (child.tag == "dateadded") {
            outShow.dateAdded = std::string{trimWs(child.text)};
        } else if (child.tag == "trailer") {
            outShow.trailerUrl = std::string{trimWs(child.text)};
        } else if (child.tag == "note") {
            outShow.note = std::string{trimWs(child.text)};
        } else if (child.tag == "lockdata") {
            outShow.lockData = tfm::file::equalsIgnoreCase(trimWs(child.text), "true");
        }
    }
    return XmlError::Ok;
}

std::string NfoCodec::writeTvShowNfo(const TvShow& show) {
    return writeTvShowNfo(show, NfoWriteOpts{});
}

std::string NfoCodec::writeTvShowNfo(const TvShow& show, const NfoWriteOpts& opts) {
    XmlNode root{};
    root.tag = "tvshow";
    addTextIfNotEmpty(root, "title", show.title);
    addTextIfNotEmpty(root, "originaltitle", show.originalTitle);
    if (show.year.has_value()) {
        root.children.push_back(makeTextNode("year", std::to_string(show.year->value())));
    }
    addTextIfNotEmpty(root, "plot", show.plot);
    addTextIfNotEmpty(root, "status", show.status);
    writeExternalIds(root, show.externalIds, opts.dialect, true);
    for (const std::string& g : show.genres) {
        addTextIfNotEmpty(root, "genre", g);
    }
    writeActors(root, show.cast);
    addTextIfNotEmpty(root, "mpaa", show.certification);
    for (const std::string& st : show.studios) {
        addTextIfNotEmpty(root, "studio", st);
    }
    for (const std::string& co : show.countries) {
        addTextIfNotEmpty(root, "country", co);
    }
    if (!show.spokenLanguages.empty()) {
        std::string langs{};
        for (std::size_t i{0U}; i < show.spokenLanguages.size(); ++i) {
            if (i > 0U) {
                langs.append(", ");
            }
            langs.append(show.spokenLanguages[i]);
        }
        addTextIfNotEmpty(root, "languages", langs);
    }
    addTextIfNotEmpty(root, "premiered", show.premiered);
    addTextIfNotEmpty(root, "dateadded", show.dateAdded);
    addTextIfNotEmpty(root, "trailer", show.trailerUrl);
    addTextIfNotEmpty(root, "note", show.note);
    NfoWriteOpts effOpts{opts};
    if (show.lockData) {
        effOpts.lockData = true;
    }
    writeLockData(root, effOpts);
    return XmlLite::serialize(root);
}

XmlError NfoCodec::parseEpisodeNfo(std::string_view xml, Episode& outEp) {
    XmlNode root{};
    const XmlError err{XmlLite::parse(xml, root)};
    if (err != XmlError::Ok) {
        return err;
    }
    if (root.tag != "episodedetails") {
        return XmlError::MalformedSyntax;
    }

    outEp = Episode{};
    for (const XmlNode& child : root.children) {
        if (child.tag == "title") {
            outEp.title = std::string{trimWs(child.text)};
        } else if (child.tag == "aired") {
            outEp.aired = std::string{trimWs(child.text)};
        } else if (child.tag == "plot") {
            outEp.plot = std::string{trimWs(child.text)};
        } else if (child.tag == "season") {
            std::uint32_t s{0U};
            if (parseU32(child.text, s) && s <= 0xFFFFU) {
                outEp.seasonNumber = static_cast<std::uint16_t>(s);
            }
        } else if (child.tag == "episode") {
            std::uint32_t e{0U};
            if (parseU32(child.text, e) && e <= 0xFFFFU) {
                outEp.episodeNumber = static_cast<std::uint16_t>(e);
            }
        } else if (child.tag == "rating") {
            float val{0.0F};
            if (parseFloat(child.text, val)) {
                outEp.rating = RatingScore::create(val);
            }
        } else if (child.tag == "uniqueid") {
            parseUniqueId(child, outEp.externalIds);
        } else if (child.tag == "id") {
            parseLegacyId(child.text, true, outEp.externalIds);
        } else if ((child.tag == "imdbid") || (child.tag == "imdb")) {
            parseNamedId(child.text, ExternalProvider::Imdb, false, outEp.externalIds);
        } else if (child.tag == "tmdbid") {
            parseNamedId(child.text, ExternalProvider::Tmdb, false, outEp.externalIds);
        } else if (child.tag == "tvdbid") {
            parseNamedId(child.text, ExternalProvider::Tvdb, true, outEp.externalIds);
        } else if (child.tag == "director") {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outEp.directors.emplace_back(v);
            }
        } else if ((child.tag == "credits") || (child.tag == "writer")) {
            const std::string_view v{trimWs(child.text)};
            if (!v.empty()) {
                outEp.writers.emplace_back(v);
            }
        } else if (child.tag == "dateadded") {
            outEp.dateAdded = std::string{trimWs(child.text)};
        } else if (child.tag == "source") {
            outEp.mediaSource = parseMediaSource(trimWs(child.text));
        } else if (child.tag == "lockdata") {
            outEp.lockData = tfm::file::equalsIgnoreCase(trimWs(child.text), "true");
        } else if (child.tag == "fileinfo") {
            parseFileInfo(child, outEp.files);
        }
    }
    return XmlError::Ok;
}

std::string NfoCodec::writeEpisodeNfo(const Episode& ep) {
    return writeEpisodeNfo(ep, NfoWriteOpts{});
}

std::string NfoCodec::writeEpisodeNfo(const Episode& ep, const NfoWriteOpts& opts) {
    XmlNode root{};
    root.tag = "episodedetails";
    addTextIfNotEmpty(root, "title", ep.title);
    root.children.push_back(makeTextNode("season", std::to_string(ep.seasonNumber)));
    root.children.push_back(makeTextNode("episode", std::to_string(ep.episodeNumber)));
    addTextIfNotEmpty(root, "aired", ep.aired);
    addTextIfNotEmpty(root, "plot", ep.plot);
    if (ep.rating.has_value()) {
        root.children.push_back(makeTextNode("rating", formatFloat1(ep.rating->value())));
    }
    writeExternalIds(root, ep.externalIds, opts.dialect, true);
    for (const std::string& d : ep.directors) {
        addTextIfNotEmpty(root, "director", d);
    }
    for (const std::string& w : ep.writers) {
        addTextIfNotEmpty(root, "credits", w);
    }
    addTextIfNotEmpty(root, "dateadded", ep.dateAdded);
    if (ep.mediaSource != MediaSource::Unknown) {
        addTextIfNotEmpty(root, "source", std::string{mediaSourceSlug(ep.mediaSource)});
    }
    NfoWriteOpts effOpts{opts};
    if (ep.lockData) {
        effOpts.lockData = true;
    }
    writeLockData(root, effOpts);
    if (opts.includeStreamDetails) {
        writeFileInfo(root, ep.files, opts.dialect);
    }
    return XmlLite::serialize(root);
}

XmlError NfoCodec::parseMultiEpNfo(std::string_view xml, std::vector<Episode>& outEps) {
    outEps.clear();
    if (xml.empty()) {
        return XmlError::EmptyInput;
    }

    constexpr std::string_view kOpen{"<episodedetails"};
    constexpr std::string_view kClose{"</episodedetails>"};
    std::size_t pos{0U};

    while ((pos < xml.size()) && (outEps.size() < kMaxMultiEpBlocks)) {
        const std::size_t start{xml.find(kOpen, pos)};
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t endTag{xml.find(kClose, start + kOpen.size())};
        if (endTag == std::string_view::npos) {
            outEps.clear();
            return XmlError::MalformedSyntax;
        }
        const std::size_t blockEnd{endTag + kClose.size()};
        Episode ep{};
        const XmlError err{parseEpisodeNfo(xml.substr(start, blockEnd - start), ep)};
        if (err != XmlError::Ok) {
            outEps.clear();
            return err;
        }
        outEps.push_back(std::move(ep));
        pos = blockEnd;
    }

    return outEps.empty() ? XmlError::MalformedSyntax : XmlError::Ok;
}

std::string NfoCodec::writeMultiEpNfo(const std::vector<Episode>& eps, const NfoWriteOpts& opts) {
    if (eps.empty()) {
        return {};
    }
    std::string out{"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"};
    for (const Episode& ep : eps) {
        std::string block{writeEpisodeNfo(ep, opts)};
        // Strip per-block XML declaration so the multi-episode document has a single prolog.
        if (block.rfind("<?xml", 0U) == 0U) {
            const std::size_t declEnd{block.find("?>")};
            if (declEnd != std::string::npos) {
                std::size_t bodyStart{declEnd + 2U};
                while ((bodyStart < block.size()) &&
                       ((block[bodyStart] == '\n') || (block[bodyStart] == '\r'))) {
                    ++bodyStart;
                }
                block.erase(0U, bodyStart);
            }
        }
        out.append(block);
    }
    return out;
}

} // namespace tfm::media
