/// @file NfoCodec.cpp
/// @brief Implementation of Kodi-compatible NFO XML parsing and serialization.
#include "NfoCodec.h"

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

namespace {

std::string_view trimWs(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1U);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1U);
    }
    return s;
}

bool parseU32(std::string_view raw, std::uint32_t& outVal) noexcept {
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

bool parseFloat(std::string_view raw, float& outVal) noexcept {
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

std::string formatFloat1(float val) {
    std::ostringstream oss{};
    oss << std::fixed << std::setprecision(1) << val;
    return oss.str();
}

XmlNode makeTextNode(std::string tag, std::string text) {
    XmlNode node{};
    node.tag = std::move(tag);
    node.text = std::move(text);
    return node;
}

void addTextIfNotEmpty(XmlNode& parent, const char* tag, const std::string& value) {
    if (!value.empty()) {
        parent.children.push_back(makeTextNode(tag, value));
    }
}

void addExternalIdUnique(std::vector<ExternalId>& outIds, ExternalId ext) {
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

void parseUniqueId(const XmlNode& child, std::vector<ExternalId>& outIds) {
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

void parseLegacyId(std::string_view raw, bool isTv, std::vector<ExternalId>& outIds) {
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

void parseNamedId(std::string_view raw,
                  ExternalProvider prov,
                  bool isDefault,
                  std::vector<ExternalId>& outIds) {
    const std::string_view idView{trimWs(raw)};
    if (idView.empty()) {
        return;
    }
    addExternalIdUnique(outIds, ExternalId{std::string{idView}, prov, isDefault});
}

std::string findIdByProvider(const std::vector<ExternalId>& ids, ExternalProvider prov) {
    for (const ExternalId& ext : ids) {
        if ((ext.provider == prov) && !ext.id.empty()) {
            return ext.id;
        }
    }
    return std::string{};
}

const RatingEntry* findPrimaryRating(const std::vector<RatingEntry>& ratings) noexcept {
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

void parseActor(const XmlNode& child, std::vector<Person>& outCast) {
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

void parseFileInfo(const XmlNode& fileInfoNode, std::vector<MediaFile>& outFiles) {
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

void writeFileInfo(XmlNode& root,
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

void writeUniqueIds(XmlNode& root, const std::vector<ExternalId>& ids) {
    for (const ExternalId& ext : ids) {
        XmlNode node{makeTextNode("uniqueid", ext.id)};
        node.attrs.emplace_back("type", std::string{providerSlug(ext.provider)});
        if (ext.isDefault) {
            node.attrs.emplace_back("default", "true");
        }
        root.children.push_back(std::move(node));
    }
}

void writeExternalIds(XmlNode& root,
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

void writeRatingsBlock(XmlNode& root,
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

void writeMovieSet(XmlNode& root, const std::string& setName, NfoDialect dialect) {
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

void writeLockData(XmlNode& root, const NfoWriteOpts& opts) {
    if (opts.dialect == NfoDialect::Jellyfin || opts.lockData) {
        root.children.push_back(makeTextNode("lockdata", opts.lockData ? "true" : "false"));
    }
}

void writeActors(XmlNode& root, const std::vector<Person>& cast) {
    for (const Person& p : cast) {
        XmlNode actor{};
        actor.tag = "actor";
        addTextIfNotEmpty(actor, "name", p.name);
        addTextIfNotEmpty(actor, "role", p.role);
        addTextIfNotEmpty(actor, "thumb", p.thumbUrl);
        root.children.push_back(std::move(actor));
    }
}

} // namespace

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
                outMovie.runtime = RuntimeMinutes::create(static_cast<std::uint16_t>(rt));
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
        root.children.push_back(makeTextNode("runtime", std::to_string(movie.runtime->value())));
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
