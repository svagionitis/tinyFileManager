/// @file ConfigJson.cpp
/// @brief Implementation of formatting and atomic-persistence helpers for JSON configs.
#include "ConfigJson.h"

#include <cstddef>
#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "AsciiUtils.h"
#include "CatalogExporter.h"

namespace tfm::media {

std::string_view ConfigJsonWriter::kindToSlug(DataSourceKind kind) noexcept {
    switch (kind) {
        case DataSourceKind::Movies:
            return "movies";
        case DataSourceKind::TvShows:
            return "tvshows";
        case DataSourceKind::Music:
            return "music";
        case DataSourceKind::GenericFiles:
        default:
            return "files";
    }
}

DataSourceKind ConfigJsonWriter::slugToKind(std::string_view slug) noexcept {
    if (tfm::file::equalsIgnoreCase(slug, "movies")) {
        return DataSourceKind::Movies;
    }
    if (tfm::file::equalsIgnoreCase(slug, "tvshows") || tfm::file::equalsIgnoreCase(slug, "tv")) {
        return DataSourceKind::TvShows;
    }
    if (tfm::file::equalsIgnoreCase(slug, "music")) {
        return DataSourceKind::Music;
    }
    return DataSourceKind::GenericFiles;
}

void ConfigJsonWriter::appendStringArray(std::string& out, const std::vector<std::string>& items) {
    out.push_back('[');
    for (std::size_t i{0U}; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(", ");
        }
        out.push_back('"');
        out.append(CatalogExporter::escapeJson(items[i]));
        out.push_back('"');
    }
    out.push_back(']');
}

void ConfigJsonWriter::appendUintMap(std::string& out,
                                     const std::map<std::string, std::uint32_t, std::less<>>& map,
                                     std::size_t indent) {
    out.push_back('{');
    if (map.empty()) {
        out.push_back('}');
        return;
    }
    const std::string pad(indent, ' ');
    std::size_t i{0U};
    for (const auto& kv : map) {
        if (i > 0U) {
            out.push_back(',');
        }
        out.push_back('\n');
        out.append(pad);
        out.push_back('"');
        out.append(CatalogExporter::escapeJson(kv.first));
        out.append("\": ");
        out.append(std::to_string(kv.second));
        ++i;
    }
    out.push_back('\n');
    if (indent >= 2U) {
        out.append(indent - 2U, ' ');
    }
    out.push_back('}');
}

void ConfigJsonWriter::appendSources(std::string& out,
                                     const std::vector<ManagedDataSource>& sources,
                                     std::size_t indent) {
    out.push_back('[');
    const std::string objPad(indent, ' ');
    const std::string fieldPad(indent + 2U, ' ');
    for (std::size_t i{0U}; i < sources.size(); ++i) {
        const ManagedDataSource& ms{sources[i]};
        if (i > 0U) {
            out.push_back(',');
        }
        out.push_back('\n');
        out.append(objPad);
        out.append("{\n");
        out.append(fieldPad);
        out.append("\"id\": ");
        out.append(std::to_string(ms.source.id.value()));
        out.append(",\n");
        out.append(fieldPad);
        out.append("\"name\": \"");
        out.append(CatalogExporter::escapeJson(ms.source.name));
        out.append("\",\n");
        out.append(fieldPad);
        out.append("\"rootPath\": \"");
        out.append(CatalogExporter::escapeJson(ms.source.rootPath));
        out.append("\",\n");
        out.append(fieldPad);
        out.append("\"kind\": \"");
        out.append(kindToSlug(ms.source.kind));
        out.append("\",\n");
        out.append(fieldPad);
        out.append("\"enabled\": ");
        out.append(ms.enabled ? "true" : "false");
        out.append(",\n");
        out.append(fieldPad);
        out.append("\"lastItemCount\": ");
        out.append(std::to_string(ms.lastItemCount));
        out.push_back('\n');
        out.append(objPad);
        out.push_back('}');
    }
    if (!sources.empty()) {
        out.push_back('\n');
        if (indent >= 2U) {
            out.append(indent - 2U, ' ');
        }
    }
    out.push_back(']');
}

tfm::file::FileError ConfigJsonWriter::writeAtomicJson(tfm::file::IFileSystem& fs,
                                                       std::string_view filePath,
                                                       std::string_view jsonText) {
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    const std::size_t slash{filePath.find_last_of("/\\")};
    if ((slash != std::string_view::npos) && (slash > 0U)) {
        const tfm::file::FileError dirErr{fs.createDirs(filePath.substr(0U, slash))};
        if (dirErr != tfm::file::FileError::Ok) {
            return dirErr;
        }
    }
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(jsonText.size());
    for (const char ch : jsonText) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(filePath, bytes);
}

} // namespace tfm::media
