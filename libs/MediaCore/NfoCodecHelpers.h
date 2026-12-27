/// @file NfoCodecHelpers.h
/// @brief Private inline XML helpers shared across NfoCodec translation units.
#pragma once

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
#include "NfoCodec.h"
#include "XmlLite.h"

namespace tfm::media {

inline std::string_view trimWs(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1U);
    }
    return s;
}

inline bool parseU32(std::string_view raw, std::uint32_t& outVal) noexcept {
    const std::string_view s{trimWs(raw)};
    if (s.empty() || s.size() > 10U) {
        return false;
    }
    std::uint64_t acc{0U};
    for (char ch : s) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return false;
        }
        acc = (acc * 10U) + static_cast<std::uint64_t>(ch - '0');
        if (acc > 0xFFFFFFFFULL) {
            return false;
        }
    }
    outVal = static_cast<std::uint32_t>(acc);
    return true;
}

inline bool parseFloat(std::string_view raw, float& outVal) noexcept {
    const std::string_view s{trimWs(raw)};
    if (s.empty() || s.size() > 16U) {
        return false;
    }
    try {
        std::size_t idx{0U};
        const std::string copy{s};
        const float parsed{std::stof(copy, &idx)};
        if (idx != copy.size()) {
            return false;
        }
        outVal = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

inline std::string formatFloat1(float val) {
    std::ostringstream oss{};
    oss << std::fixed << std::setprecision(1) << val;
    return oss.str();
}

inline XmlNode makeTextNode(std::string tag, std::string text) {
    XmlNode node{};
    node.tag = std::move(tag);
    node.text = std::move(text);
    return node;
}

inline void addTextIfNotEmpty(XmlNode& parent, const char* tag, const std::string& value) {
    if (!value.empty()) {
        parent.children.push_back(makeTextNode(tag, value));
    }
}

inline void addExternalIdUnique(std::vector<ExternalId>& outIds, ExternalId ext) {
    if (ext.id.empty()) {
        return;
    }
    for (ExternalId& existing : outIds) {
        if ((existing.provider == ext.provider) && (existing.id == ext.id)) {
            if (ext.isDefault) {
                existing.isDefault = true;
            }
            return;
        }
    }
    outIds.push_back(std::move(ext));
}

inline void parseUniqueId(const XmlNode& child, std::vector<ExternalId>& outIds) {
    const std::string_view idView{trimWs(child.text)};
    if (idView.empty()) {
        return;
    }
    ExternalId ext{};
    ext.provider = parseProvider(child.attr("type"));
    ext.id = std::string{idView};
    ext.isDefault = tfm::file::equalsIgnoreCase(child.attr("default"), "true");
    addExternalIdUnique(outIds, std::move(ext));
}

inline void parseLegacyId(std::string_view raw, bool isTv, std::vector<ExternalId>& outIds) {
    const std::string_view idView{trimWs(raw)};
    if (idView.empty()) {
        return;
    }
    ExternalProvider prov{isTv ? ExternalProvider::Tvdb : ExternalProvider::Tmdb};
    if ((idView.size() >= 2U) &&
        (tfm::file::toLowerAscii(idView[0U]) == 't') &&
        (tfm::file::toLowerAscii(idView[1U]) == 't')) {
        prov = ExternalProvider::Imdb;
    }
    addExternalIdUnique(outIds, ExternalId{std::string{idView}, prov, true});
}

inline void parseNamedId(std::string_view raw,
                  ExternalProvider prov,
                  bool isDefault,
                  std::vector<ExternalId>& outIds) {
    const std::string_view idView{trimWs(raw)};
    if (idView.empty()) {
        return;
    }
    addExternalIdUnique(outIds, ExternalId{std::string{idView}, prov, isDefault});
}

inline std::string findIdByProvider(const std::vector<ExternalId>& ids, ExternalProvider prov) {
    for (const ExternalId& ext : ids) {
        if ((ext.provider == prov) && !ext.id.empty()) {
            return ext.id;
        }
    }
    return std::string{};
}

inline const RatingEntry* findPrimaryRating(const std::vector<RatingEntry>& ratings) noexcept {
    const RatingEntry* first{nullptr};
    for (const RatingEntry& r : ratings) {
        if (!r.score.has_value()) {
            continue;
        }
        if (r.isDefault) {
            return &r;
        }
        if (first == nullptr) {
            first = &r;
        }
    }
    return first;
}

inline void parseActor(const XmlNode& child, std::vector<Person>& outCast) {
    Person person{};
    if (const XmlNode* n{child.findChild("name")}; n != nullptr) {
        person.name = std::string{trimWs(n->text)};
    }
    if (const XmlNode* r{child.findChild("role")}; r != nullptr) {
        person.role = std::string{trimWs(r->text)};
    }
    if (const XmlNode* t{child.findChild("thumb")}; t != nullptr) {
        person.thumbUrl = std::string{trimWs(t->text)};
    }
    if (!person.name.empty()) {
        outCast.push_back(std::move(person));
    }
}

inline void parseFileInfo(const XmlNode& fileInfoNode, std::vector<MediaFile>& outFiles) {
    const XmlNode* const sd{fileInfoNode.findChild("streamdetails")};
    if (sd == nullptr) {
        return;
    }
    TechInfo tech{};
    for (const XmlNode& child : sd->children) {
        if (child.tag == "video") {
            if (const XmlNode* c{child.findChild("codec")}; c != nullptr) {
                tech.videoCodec = std::string{trimWs(c->text)};
            }
            if (const XmlNode* w{child.findChild("width")}; w != nullptr) {
                (void)parseU32(w->text, tech.width);
            }
            if (const XmlNode* h{child.findChild("height")}; h != nullptr) {
                (void)parseU32(h->text, tech.height);
            }
            if (const XmlNode* d{child.findChild("durationinseconds")}; d != nullptr) {
                std::uint32_t secs{0U};
                if (parseU32(d->text, secs)) {
                    tech.durationMs = static_cast<std::uint64_t>(secs) * 1000ULL;
                }
            }
            if (const XmlNode* hdr{child.findChild("hdrtype")}; hdr != nullptr) {
                tech.hdrFormat = parseHdrFormat(trimWs(hdr->text));
            }
            if (const XmlNode* bd{child.findChild("bitdepth")}; bd != nullptr) {
                std::uint32_t bits{0U};
                if (parseU32(bd->text, bits) && bits <= 16U) {
                    tech.videoBitDepth = static_cast<std::uint8_t>(bits);
                }
            }
        } else if (child.tag == "audio" && tech.audioStreams.size() < 64U) {
            AudioStreamInfo a{};
            if (const XmlNode* c{child.findChild("codec")}; c != nullptr) {
                a.codec = std::string{trimWs(c->text)};
            }
            if (const XmlNode* l{child.findChild("language")}; l != nullptr) {
                a.language = std::string{trimWs(l->text)};
            }
            if (const XmlNode* ch{child.findChild("channels")}; ch != nullptr) {
                std::uint32_t cnt{0U};
                if (parseU32(ch->text, cnt) && cnt <= 16U) {
                    a.channels = static_cast<std::uint8_t>(cnt);
                }
            }
            if (tech.audioStreams.empty()) {
                a.isDefault = true;
                tech.audioCodec = a.codec;
                tech.audioChannels = a.channels;
            }
            tech.audioStreams.push_back(std::move(a));
        } else if (child.tag == "subtitle" && tech.subtitleStreams.size() < 64U) {
            SubtitleStreamInfo s{};
            if (const XmlNode* l{child.findChild("language")}; l != nullptr) {
                s.language = std::string{trimWs(l->text)};
            }
            if (const XmlNode* c{child.findChild("codec")}; c != nullptr) {
                s.codec = std::string{trimWs(c->text)};
            }
            tech.subtitleStreams.push_back(std::move(s));
        }
    }

    const bool hasTech{tech.width > 0U || !tech.videoCodec.empty() ||
                       !tech.audioStreams.empty() || !tech.subtitleStreams.empty()};
    if (!hasTech) {
        return;
    }
    if (outFiles.empty()) {
        MediaFile mf{};
        mf.kind = tfm::file::MediaFileKind::Video;
        mf.tech = std::move(tech);
        outFiles.push_back(std::move(mf));
    } else {
        outFiles.front().tech = std::move(tech);
    }
}

inline void writeFileInfo(XmlNode& root,
                   const std::vector<MediaFile>& files,
                   NfoDialect dialect) {
    const TechInfo* tech{nullptr};
    for (const MediaFile& mf : files) {
        if (mf.tech.width > 0U || !mf.tech.videoCodec.empty() ||
            !mf.tech.audioStreams.empty() || !mf.tech.subtitleStreams.empty()) {
            tech = &mf.tech;
            break;
        }
    }
    if (tech == nullptr) {
        return;
    }

    const bool modernVideoTags{
        (dialect != NfoDialect::KodiLegacy) && (dialect != NfoDialect::MediaPortal)};

    XmlNode sd{};
    sd.tag = "streamdetails";

    if (tech->width > 0U || !tech->videoCodec.empty()) {
        XmlNode v{};
        v.tag = "video";
        addTextIfNotEmpty(v, "codec", tech->videoCodec);
        if (tech->width > 0U) {
            v.children.push_back(makeTextNode("width", std::to_string(tech->width)));
        }
        if (tech->height > 0U) {
            v.children.push_back(makeTextNode("height", std::to_string(tech->height)));
        }
        if (tech->durationMs > 0U) {
            v.children.push_back(
                makeTextNode("durationinseconds", std::to_string(tech->durationMs / 1000ULL)));
        }
        if (modernVideoTags && (tech->hdrFormat != HdrFormat::Sdr)) {
            v.children.push_back(
                makeTextNode("hdrtype", std::string{hdrFormatSlug(tech->hdrFormat)}));
        }
        if (modernVideoTags && (tech->videoBitDepth > 0U)) {
            v.children.push_back(
                makeTextNode("bitdepth", std::to_string(static_cast<unsigned>(tech->videoBitDepth))));
        }
        sd.children.push_back(std::move(v));
    }

    for (const AudioStreamInfo& a : tech->audioStreams) {
        XmlNode an{};
        an.tag = "audio";
        addTextIfNotEmpty(an, "codec", a.codec);
        addTextIfNotEmpty(an, "language", a.language);
        if (a.channels > 0U) {
            an.children.push_back(
                makeTextNode("channels", std::to_string(static_cast<unsigned>(a.channels))));
        }
        sd.children.push_back(std::move(an));
    }

    for (const SubtitleStreamInfo& s : tech->subtitleStreams) {
        XmlNode sn{};
        sn.tag = "subtitle";
        addTextIfNotEmpty(sn, "language", s.language);
        addTextIfNotEmpty(sn, "codec", s.codec);
        sd.children.push_back(std::move(sn));
    }

    if (!sd.children.empty()) {
        XmlNode fi{};
        fi.tag = "fileinfo";
        fi.children.push_back(std::move(sd));
        root.children.push_back(std::move(fi));
    }
}

inline void writeUniqueIds(XmlNode& root, const std::vector<ExternalId>& ids) {
    for (const ExternalId& ext : ids) {
        XmlNode node{makeTextNode("uniqueid", ext.id)};
        node.attrs.emplace_back("type", std::string{providerSlug(ext.provider)});
        if (ext.isDefault) {
            node.attrs.emplace_back("default", "true");
        }
        root.children.push_back(std::move(node));
    }
}

inline void writeExternalIds(XmlNode& root,
                      const std::vector<ExternalId>& ids,
                      NfoDialect dialect,
                      bool isTv) {
    const std::string imdb{findIdByProvider(ids, ExternalProvider::Imdb)};
    const std::string tmdb{findIdByProvider(ids, ExternalProvider::Tmdb)};
    const std::string tvdb{findIdByProvider(ids, ExternalProvider::Tvdb)};
    const std::string primaryLegacy{isTv ? (!tvdb.empty() ? tvdb : imdb) : (!imdb.empty() ? imdb : tmdb)};

    if (dialect == NfoDialect::Kodi) {
        writeUniqueIds(root, ids);
        return;
    }
    if (dialect == NfoDialect::KodiLegacy) {
        addTextIfNotEmpty(root, "id", primaryLegacy);
        if (!tmdb.empty() && (tmdb != primaryLegacy)) {
            addTextIfNotEmpty(root, "tmdbid", tmdb);
        }
        return;
    }
    if (dialect == NfoDialect::Jellyfin) {
        writeUniqueIds(root, ids);
        addTextIfNotEmpty(root, "imdbid", imdb);
        addTextIfNotEmpty(root, "tmdbid", tmdb);
        addTextIfNotEmpty(root, "tvdbid", tvdb);
        return;
    }
    if (dialect == NfoDialect::Plex) {
        addTextIfNotEmpty(root, "id", primaryLegacy);
        addTextIfNotEmpty(root, "tmdbid", tmdb);
        writeUniqueIds(root, ids);
        return;
    }
    // MediaPortal MyVideos / MovingPictures.
    addTextIfNotEmpty(root, "id", primaryLegacy);
    addTextIfNotEmpty(root, "imdb", imdb);
    addTextIfNotEmpty(root, "tmdbid", tmdb);
}

inline void writeRatingsBlock(XmlNode& root,
                       const std::vector<RatingEntry>& ratings,
                       NfoDialect dialect) {
    if (ratings.empty()) {
        return;
    }
    const bool writeNested{(dialect == NfoDialect::Kodi) || (dialect == NfoDialect::Jellyfin) ||
                           (dialect == NfoDialect::Plex)};
    const bool writeFlat{(dialect == NfoDialect::KodiLegacy) || (dialect == NfoDialect::Jellyfin) ||
                         (dialect == NfoDialect::Plex) || (dialect == NfoDialect::MediaPortal)};

    if (writeNested) {
        XmlNode ratingsNode{};
        ratingsNode.tag = "ratings";
        for (const RatingEntry& r : ratings) {
            if (!r.score.has_value()) {
                continue;
            }
            XmlNode rNode{};
            rNode.tag = "rating";
            rNode.attrs.emplace_back("name", r.source.empty() ? "default" : r.source);
            if (r.isDefault) {
                rNode.attrs.emplace_back("default", "true");
            }
            rNode.children.push_back(makeTextNode("value", formatFloat1(r.score->value())));
            if (r.votes > 0U) {
                rNode.children.push_back(makeTextNode("votes", std::to_string(r.votes)));
            }
            ratingsNode.children.push_back(std::move(rNode));
        }
        if (!ratingsNode.children.empty()) {
            root.children.push_back(std::move(ratingsNode));
        }
    }

    if (writeFlat) {
        const RatingEntry* primary{findPrimaryRating(ratings)};
        if (primary != nullptr && primary->score.has_value()) {
            root.children.push_back(makeTextNode("rating", formatFloat1(primary->score->value())));
            if (primary->votes > 0U) {
                root.children.push_back(makeTextNode("votes", std::to_string(primary->votes)));
            }
        }
    }
}

inline void writeMovieSet(XmlNode& root, const std::string& setName, NfoDialect dialect) {
    if (setName.empty()) {
        return;
    }
    if ((dialect == NfoDialect::Kodi) || (dialect == NfoDialect::Jellyfin)) {
        XmlNode setNode{};
        setNode.tag = "set";
        setNode.children.push_back(makeTextNode("name", setName));
        root.children.push_back(std::move(setNode));
        return;
    }
    if (dialect == NfoDialect::MediaPortal) {
        XmlNode setsNode{};
        setsNode.tag = "sets";
        setsNode.children.push_back(makeTextNode("set", setName));
        root.children.push_back(std::move(setsNode));
        return;
    }
    // KodiLegacy and Plex use flat <set>Collection Name</set>.
    root.children.push_back(makeTextNode("set", setName));
}

inline void writeLockData(XmlNode& root, const NfoWriteOpts& opts) {
    if (opts.dialect == NfoDialect::Jellyfin || opts.lockData) {
        root.children.push_back(makeTextNode("lockdata", opts.lockData ? "true" : "false"));
    }
}

inline void writeActors(XmlNode& root, const std::vector<Person>& cast) {
    for (const Person& p : cast) {
        XmlNode actor{};
        actor.tag = "actor";
        addTextIfNotEmpty(actor, "name", p.name);
        addTextIfNotEmpty(actor, "role", p.role);
        addTextIfNotEmpty(actor, "thumb", p.thumbUrl);
        root.children.push_back(std::move(actor));
    }
}


} // namespace tfm::media
