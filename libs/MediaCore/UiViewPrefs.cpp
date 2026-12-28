/// @file UiViewPrefs.cpp
/// @brief Implementation of zero-Qt UiViewPrefs JSON persistence and MediaFilter DSL formatter.
#include "UiViewPrefs.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CatalogExporter.h"
#include "ConfigJson.h"
#include "JsonLite.h"
#include "MediaValueObjects.h"

namespace tfm::media {
namespace {

void appendToken(std::string& out, std::string_view tok) {
    if (tok.empty()) {
        return;
    }
    if (!out.empty()) {
        out.push_back(' ');
    }
    out.append(tok);
}

void appendKeyVal(std::string& out, std::string_view key, std::string_view val) {
    if (val.empty()) {
        return;
    }
    bool needsQuotes{false};
    for (const char ch : val) {
        if (ch == ' ' || ch == '\t') {
            needsQuotes = true;
            break;
        }
    }
    std::string tok{key};
    tok.push_back(':');
    if (needsQuotes) {
        tok.push_back('"');
    }
    for (const char ch : val) {
        if (ch != '"') {
            tok.push_back(ch);
        }
    }
    if (needsQuotes) {
        tok.push_back('"');
    }
    appendToken(out, tok);
}

[[nodiscard]] bool parseU16Array(const tfm::file::JsonValue& node,
                                 std::vector<std::uint16_t>& out,
                                 std::size_t maxItems) {
    out.clear();
    if (!node.isArray() || (node.arrayVal.size() > maxItems)) {
        return false;
    }
    for (const tfm::file::JsonValue& elem : node.arrayVal) {
        std::uint32_t v{0U};
        if (!elem.readUint32(v) || (v > 0xFFFFU)) {
            return false;
        }
        out.push_back(static_cast<std::uint16_t>(v));
    }
    return true;
}

void writeU16Array(std::string& out, const std::vector<std::uint16_t>& arr) {
    out.push_back('[');
    for (std::size_t i{0U}; i < arr.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.append(std::to_string(arr[i]));
    }
    out.push_back(']');
}

[[nodiscard]] bool parseTableObject(const tfm::file::JsonValue& node, TableColumnLayout& out) {
    out = TableColumnLayout{};
    if (!node.isObject()) {
        return false;
    }
    if (!node.readStr("tableKey", out.tableKey)) {
        return false;
    }
    if (const auto* n{node.find("visualOrder")}; n != nullptr) {
        if (!parseU16Array(*n, out.visualOrder, TableColumnLayout::kMaxColumns)) {
            return false;
        }
    }
    if (const auto* n{node.find("hiddenColumns")}; n != nullptr) {
        if (!parseU16Array(*n, out.hiddenColumns, TableColumnLayout::kMaxColumns)) {
            return false;
        }
    }
    if (const auto* n{node.find("columnWidths")}; n != nullptr) {
        if (!parseU16Array(*n, out.columnWidths, TableColumnLayout::kMaxColumns)) {
            return false;
        }
    }
    std::uint32_t sc{0U};
    if (!node.readU32("sortColumn", sc) || (sc > 0xFFFFU)) {
        return false;
    }
    out.sortColumn = static_cast<std::uint16_t>(sc);
    if (!node.readBool("sortDescending", out.sortDescending)) {
        return false;
    }
    return !out.tableKey.empty();
}

[[nodiscard]] bool parsePresetObject(const tfm::file::JsonValue& node, SavedFilterPreset& out) {
    out = SavedFilterPreset{};
    if (!node.isObject()) {
        return false;
    }
    if (!node.readStr("name", out.name) || !node.readStr("queryExpr", out.queryExpr)) {
        return false;
    }
    out.name = tfm::file::trimAscii(out.name);
    return !out.name.empty() && (out.name.size() <= SavedFilterPreset::kMaxNameLen) &&
           (out.queryExpr.size() <= SavedFilterPreset::kMaxExprLen);
}

} // namespace

bool TableColumnLayout::isHidden(std::uint16_t logicalCol) const noexcept {
    for (const std::uint16_t c : hiddenColumns) {
        if (c == logicalCol) {
            return true;
        }
    }
    return false;
}

void TableColumnLayout::normalize(std::uint16_t columnCount) {
    const std::uint16_t capped{(columnCount > kMaxColumns) ? kMaxColumns : columnCount};
    if (capped == 0U) {
        visualOrder.clear();
        hiddenColumns.clear();
        columnWidths.clear();
        sortColumn = 0U;
        return;
    }

    // Deduplicate and bound visualOrder, then append any missing columns in natural order.
    std::vector<std::uint16_t> cleanOrder{};
    cleanOrder.reserve(capped);
    for (const std::uint16_t c : visualOrder) {
        if ((c < capped) &&
            (std::find(cleanOrder.begin(), cleanOrder.end(), c) == cleanOrder.end())) {
            cleanOrder.push_back(c);
        }
    }
    for (std::uint16_t c{0U}; c < capped; ++c) {
        if (std::find(cleanOrder.begin(), cleanOrder.end(), c) == cleanOrder.end()) {
            cleanOrder.push_back(c);
        }
    }
    visualOrder = std::move(cleanOrder);

    // Deduplicate and bound hiddenColumns; guarantee at least 1 visible column.
    std::vector<std::uint16_t> cleanHidden{};
    for (const std::uint16_t c : hiddenColumns) {
        if ((c < capped) &&
            (std::find(cleanHidden.begin(), cleanHidden.end(), c) == cleanHidden.end())) {
            cleanHidden.push_back(c);
        }
    }
    if (cleanHidden.size() >= capped) {
        cleanHidden.erase(
            std::remove(cleanHidden.begin(), cleanHidden.end(), std::uint16_t{0U}),
            cleanHidden.end());
    }
    hiddenColumns = std::move(cleanHidden);

    if (columnWidths.size() != capped) {
        columnWidths.resize(capped, 0U);
    }
    if (sortColumn >= capped) {
        sortColumn = 0U;
    }
}

const TableColumnLayout* UiViewPrefs::findTable(std::string_view key) const noexcept {
    for (const TableColumnLayout& t : tables) {
        if (tfm::file::equalsIgnoreCase(t.tableKey, key)) {
            return &t;
        }
    }
    return nullptr;
}

void UiViewPrefs::upsertTable(TableColumnLayout layout) {
    if (layout.tableKey.empty()) {
        return;
    }
    for (TableColumnLayout& t : tables) {
        if (tfm::file::equalsIgnoreCase(t.tableKey, layout.tableKey)) {
            t = std::move(layout);
            return;
        }
    }
    if (tables.size() < kMaxTables) {
        tables.push_back(std::move(layout));
    }
}

bool UiViewPrefs::resetTable(std::string_view key) {
    for (auto it{tables.begin()}; it != tables.end(); ++it) {
        if (tfm::file::equalsIgnoreCase(it->tableKey, key)) {
            tables.erase(it);
            return true;
        }
    }
    return false;
}

const SavedFilterPreset* UiViewPrefs::findPreset(std::string_view name) const noexcept {
    for (const SavedFilterPreset& p : filterPresets) {
        if (tfm::file::equalsIgnoreCase(p.name, name)) {
            return &p;
        }
    }
    return nullptr;
}

bool UiViewPrefs::upsertPreset(std::string name, std::string queryExpr) {
    const std::string cleanName{tfm::file::trimAscii(name)};
    if (cleanName.empty() || (cleanName.size() > SavedFilterPreset::kMaxNameLen) ||
        (queryExpr.size() > SavedFilterPreset::kMaxExprLen)) {
        return false;
    }
    for (SavedFilterPreset& p : filterPresets) {
        if (tfm::file::equalsIgnoreCase(p.name, cleanName)) {
            p.name = cleanName;
            p.queryExpr = std::move(queryExpr);
            return true;
        }
    }
    if (filterPresets.size() >= kMaxPresets) {
        return false;
    }
    filterPresets.push_back(SavedFilterPreset{cleanName, std::move(queryExpr)});
    return true;
}

bool UiViewPrefs::removePreset(std::string_view name) {
    for (auto it{filterPresets.begin()}; it != filterPresets.end(); ++it) {
        if (tfm::file::equalsIgnoreCase(it->name, name)) {
            filterPresets.erase(it);
            return true;
        }
    }
    return false;
}

std::string UiViewPrefs::formatCriteriaQuery(const MediaFilterCriteria& crit) {
    std::string out{};
    if (crit.hasNfo == TriFilter::OnlyNo) {
        appendToken(out, "missing:nfo");
    } else if (crit.hasNfo == TriFilter::OnlyYes) {
        appendToken(out, "has:nfo");
    }
    if (crit.hasArtwork == TriFilter::OnlyNo) {
        appendToken(out, "missing:artwork");
    } else if (crit.hasArtwork == TriFilter::OnlyYes) {
        appendToken(out, "has:artwork");
    }
    if (crit.hasSubtitles == TriFilter::OnlyNo) {
        appendToken(out, "missing:subtitles");
    } else if (crit.hasSubtitles == TriFilter::OnlyYes) {
        appendToken(out, "has:subtitles");
    }
    if (crit.hasTrailer == TriFilter::OnlyNo) {
        appendToken(out, "missing:trailer");
    } else if (crit.hasTrailer == TriFilter::OnlyYes) {
        appendToken(out, "has:trailer");
    }
    if (crit.hasMovieSet == TriFilter::OnlyNo) {
        appendToken(out, "missing:set");
    } else if (crit.hasMovieSet == TriFilter::OnlyYes) {
        appendToken(out, "has:set");
    }
    if (crit.watched == TriFilter::OnlyYes) {
        appendToken(out, "watched:yes");
    } else if (crit.watched == TriFilter::OnlyNo) {
        appendToken(out, "watched:no");
    }
    if (crit.isDuplicate == TriFilter::OnlyYes) {
        appendToken(out, "dup:yes");
    } else if (crit.isDuplicate == TriFilter::OnlyNo) {
        appendToken(out, "dup:no");
    }
    if (crit.resolution == ResolutionFilter::Uhd4K) {
        appendToken(out, "res:4k");
    } else if (crit.resolution == ResolutionFilter::Qhd1440p) {
        appendToken(out, "res:1440p");
    } else if (crit.resolution == ResolutionFilter::Fhd1080p) {
        appendToken(out, "res:1080p");
    } else if (crit.resolution == ResolutionFilter::Hd720p) {
        appendToken(out, "res:720p");
    } else if (crit.resolution == ResolutionFilter::Sd) {
        appendToken(out, "res:sd");
    }
    if (crit.hdr == HdrFilter::AnyHdr) {
        appendToken(out, "hdr:hdr");
    } else if (crit.hdr == HdrFilter::SdrOnly) {
        appendToken(out, "hdr:sdr");
    } else if (crit.hdr == HdrFilter::Hdr10) {
        appendToken(out, "hdr:hdr10");
    } else if (crit.hdr == HdrFilter::Hlg) {
        appendToken(out, "hdr:hlg");
    } else if (crit.hdr == HdrFilter::DolbyVision) {
        appendToken(out, "hdr:dv");
    }
    if (!crit.videoCodec.empty()) {
        appendToken(out, "codec:" + crit.videoCodec);
    }
    if (!crit.audioCodec.empty()) {
        appendToken(out, "audio:" + crit.audioCodec);
    }
    if (crit.minYear > 0U || crit.maxYear > 0U) {
        if (crit.minYear == crit.maxYear) {
            appendToken(out, "year:" + std::to_string(crit.minYear));
        } else {
            const std::string lo{crit.minYear > 0U ? std::to_string(crit.minYear) : std::string{}};
            const std::string hi{crit.maxYear > 0U ? std::to_string(crit.maxYear) : std::string{}};
            appendToken(out, "year:" + lo + ".." + hi);
        }
    }
    if (crit.isLocked == TriFilter::OnlyYes) {
        appendToken(out, "locked:yes");
    } else if (crit.isLocked == TriFilter::OnlyNo) {
        appendToken(out, "locked:no");
    }
    if (crit.is3D == TriFilter::OnlyYes) {
        appendToken(out, "3d:yes");
    } else if (crit.is3D == TriFilter::OnlyNo) {
        appendToken(out, "3d:no");
    }
    if (crit.isOffline == TriFilter::OnlyYes) {
        appendToken(out, "offline:yes");
    } else if (crit.isOffline == TriFilter::OnlyNo) {
        appendToken(out, "offline:no");
    }
    if (!crit.certification.empty()) {
        appendKeyVal(out, "cert", crit.certification);
    }
    if (!crit.studio.empty()) {
        appendKeyVal(out, "studio", crit.studio);
    }
    if (!crit.genre.empty()) {
        appendKeyVal(out, "genre", crit.genre);
    }
    if (!crit.tag.empty()) {
        appendKeyVal(out, "tag", crit.tag);
    }
    if (!crit.movieSet.empty()) {
        appendKeyVal(out, "set", crit.movieSet);
    }
    if (crit.dataSourceId > 0U) {
        appendToken(out, "datasource:" + std::to_string(crit.dataSourceId));
    }
    if (crit.mediaSource != MediaSource::Unknown) {
        appendToken(out, "source:" + std::string{mediaSourceSlug(crit.mediaSource)});
    }
    if (crit.edition != MediaEdition::None) {
        appendToken(out, "edition:" + std::string{mediaEditionSlug(crit.edition)});
    }
    if (!crit.textQuery.empty()) {
        appendToken(out, crit.textQuery);
    }
    return out;
}

void WindowLayout::normalize() noexcept {
    width = std::clamp(width, kMinWidth, kMaxWidth);
    height = std::clamp(height, kMinHeight, kMaxHeight);
    navWidth = std::clamp(navWidth, kMinNavWidth, kMaxNavWidth);
    centerWidth = std::clamp(centerWidth, kMinCenterWidth, kMaxWidth);
    inspectorWidth = std::clamp(inspectorWidth, kMinInspectorWidth, kMaxInspectorWidth);
    if (trafficVisible) {
        inspectorVisible = true;
    }
}

namespace {

void parseWindowObject(const tfm::file::JsonValue& obj, WindowLayout& out) {
    if (!obj.isObject()) {
        return;
    }
    auto readU16Field = [&obj](std::string_view key, std::uint16_t& dst) {
        if (const auto* n{obj.find(key)}; n != nullptr) {
            std::uint32_t v{0U};
            if (n->readUint32(v)) {
                dst = (v <= 65535U) ? static_cast<std::uint16_t>(v) : static_cast<std::uint16_t>(65535U);
            }
        }
    };
    readU16Field("width", out.width);
    readU16Field("height", out.height);
    readU16Field("navWidth", out.navWidth);
    readU16Field("centerWidth", out.centerWidth);
    readU16Field("inspectorWidth", out.inspectorWidth);
    if (const auto* n{obj.find("inspectorVisible")}; n != nullptr && n->isBool()) {
        out.inspectorVisible = n->boolVal;
    }
    if (const auto* n{obj.find("trafficVisible")}; n != nullptr && n->isBool()) {
        out.trafficVisible = n->boolVal;
    }
    out.normalize();
}

} // namespace

std::string UiViewPrefs::toJson(const UiViewPrefs& prefs) {
    std::string out{"{\n  \"version\": "};
    out.append(std::to_string(prefs.version));
    out.append(",\n  \"tables\": [");
    for (std::size_t i{0U}; i < prefs.tables.size(); ++i) {
        const TableColumnLayout& t{prefs.tables[i]};
        if (i > 0U) {
            out.push_back(',');
        }
        out.append("\n    {\"tableKey\": \"");
        out.append(CatalogExporter::escapeJson(t.tableKey));
        out.append("\", \"visualOrder\": ");
        writeU16Array(out, t.visualOrder);
        out.append(", \"hiddenColumns\": ");
        writeU16Array(out, t.hiddenColumns);
        out.append(", \"columnWidths\": ");
        writeU16Array(out, t.columnWidths);
        out.append(", \"sortColumn\": ");
        out.append(std::to_string(t.sortColumn));
        out.append(", \"sortDescending\": ");
        out.append(t.sortDescending ? "true" : "false");
        out.push_back('}');
    }
    out.append("\n  ],\n  \"filterPresets\": [");
    for (std::size_t i{0U}; i < prefs.filterPresets.size(); ++i) {
        const SavedFilterPreset& p{prefs.filterPresets[i]};
        if (i > 0U) {
            out.push_back(',');
        }
        out.append("\n    {\"name\": \"");
        out.append(CatalogExporter::escapeJson(p.name));
        out.append("\", \"queryExpr\": \"");
        out.append(CatalogExporter::escapeJson(p.queryExpr));
        out.append("\"}");
    }
    WindowLayout win{prefs.window};
    win.normalize();
    out.append("\n  ],\n  \"window\": {");
    out.append("\n    \"width\": ");
    out.append(std::to_string(win.width));
    out.append(",\n    \"height\": ");
    out.append(std::to_string(win.height));
    out.append(",\n    \"navWidth\": ");
    out.append(std::to_string(win.navWidth));
    out.append(",\n    \"centerWidth\": ");
    out.append(std::to_string(win.centerWidth));
    out.append(",\n    \"inspectorWidth\": ");
    out.append(std::to_string(win.inspectorWidth));
    out.append(",\n    \"inspectorVisible\": ");
    out.append(win.inspectorVisible ? "true" : "false");
    out.append(",\n    \"trafficVisible\": ");
    out.append(win.trafficVisible ? "true" : "false");
    out.append("\n  }\n}\n");
    return out;
}

bool UiViewPrefs::fromJson(std::string_view jsonText, UiViewPrefs& outPrefs) {
    if (jsonText.size() > kMaxPrefsBytes) {
        return false;
    }
    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }
    UiViewPrefs parsed{};
    if (const auto* n{root.find("version")}; n != nullptr) {
        if (!n->readUint32(parsed.version)) {
            return false;
        }
    }
    if (const auto* n{root.find("tables")}; n != nullptr) {
        if (!n->isArray() || (n->arrayVal.size() > kMaxTables)) {
            return false;
        }
        for (const tfm::file::JsonValue& elem : n->arrayVal) {
            TableColumnLayout tbl{};
            if (!parseTableObject(elem, tbl)) {
                return false;
            }
            parsed.upsertTable(std::move(tbl));
        }
    }
    if (const auto* n{root.find("filterPresets")}; n != nullptr) {
        if (!n->isArray() || (n->arrayVal.size() > kMaxPresets)) {
            return false;
        }
        for (const tfm::file::JsonValue& elem : n->arrayVal) {
            SavedFilterPreset pr{};
            if (!parsePresetObject(elem, pr)) {
                return false;
            }
            static_cast<void>(parsed.upsertPreset(std::move(pr.name), std::move(pr.queryExpr)));
        }
    }
    if (const auto* n{root.find("window")}; n != nullptr) {
        parseWindowObject(*n, parsed.window);
    }
    parsed.window.normalize();
    outPrefs = std::move(parsed);
    return true;
}

tfm::file::FileError UiViewPrefs::load(const tfm::file::IFileSystem& fs,
                                       std::string_view filePath,
                                       UiViewPrefs& outPrefs) {
    outPrefs = UiViewPrefs{};
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> raw{};
    const tfm::file::FileError err{fs.readRange(filePath, 0U, kMaxPrefsBytes + 1U, raw)};
    if (err != tfm::file::FileError::Ok) {
        return err;
    }
    const std::string_view text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    if (!fromJson(text, outPrefs)) {
        outPrefs = UiViewPrefs{};
        return tfm::file::FileError::InvalidPath;
    }
    return tfm::file::FileError::Ok;
}

tfm::file::FileError UiViewPrefs::save(tfm::file::IFileSystem& fs,
                                       std::string_view filePath,
                                       const UiViewPrefs& prefs) {
    return ConfigJsonWriter::writeAtomicJson(fs, filePath, toJson(prefs));
}

} // namespace tfm::media
