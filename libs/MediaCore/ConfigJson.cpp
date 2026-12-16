/// @file ConfigJson.cpp
/// @brief Implementation of bounded RFC 8259 JSON reader and writer for configuration files.
#include "ConfigJson.h"

#include <cstddef>
#include <cstdint>

#include <functional>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CatalogExporter.h"

namespace tfm::media {

ConfigJsonReader::ConfigJsonReader(std::string_view text) noexcept
    : text_{text} {}

void ConfigJsonReader::skipWs() noexcept {
    while (pos_ < text_.size()) {
        const char ch{text_[pos_]};
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            ++pos_;
        } else {
            break;
        }
    }
}

bool ConfigJsonReader::consumeChar(char expected) noexcept {
    skipWs();
    if (pos_ < text_.size() && text_[pos_] == expected) {
        ++pos_;
        return true;
    }
    return false;
}

bool ConfigJsonReader::peekChar(char expected) noexcept {
    skipWs();
    return (pos_ < text_.size()) && (text_[pos_] == expected);
}

bool ConfigJsonReader::atEnd() noexcept {
    skipWs();
    return pos_ >= text_.size();
}

bool ConfigJsonReader::parseString(std::string& out) {
    skipWs();
    if (pos_ >= text_.size() || text_[pos_] != '"') {
        return false;
    }
    ++pos_;
    out.clear();
    while (pos_ < text_.size()) {
        const char ch{text_[pos_++]};
        if (ch == '"') {
            return true;
        }
        if (ch == '\\') {
            if (pos_ >= text_.size()) {
                return false;
            }
            const char esc{text_[pos_++]};
            switch (esc) {
                case '"':
                    out.push_back('"');
                    break;
                case '\\':
                    out.push_back('\\');
                    break;
                case '/':
                    out.push_back('/');
                    break;
                case 'b':
                    out.push_back('\b');
                    break;
                case 'f':
                    out.push_back('\f');
                    break;
                case 'n':
                    out.push_back('\n');
                    break;
                case 'r':
                    out.push_back('\r');
                    break;
                case 't':
                    out.push_back('\t');
                    break;
                case 'u': {
                    if (pos_ + 4U > text_.size()) {
                        return false;
                    }
                    std::uint16_t code{0U};
                    for (std::size_t i{0U}; i < 4U; ++i) {
                        std::uint8_t nib{0U};
                        if (!tfm::file::parseHexNibble(text_[pos_++], nib)) {
                            return false;
                        }
                        code = static_cast<std::uint16_t>((code << 4U) | nib);
                    }
                    if (code <= 0x7FU) {
                        out.push_back(static_cast<char>(code));
                    } else {
                        out.push_back('?');
                    }
                    break;
                }
                default:
                    return false;
            }
        } else {
            const std::uint8_t byte{static_cast<std::uint8_t>(static_cast<unsigned char>(ch))};
            if (byte < 0x20U) {
                return false;
            }
            out.push_back(ch);
        }
    }
    return false;
}

bool ConfigJsonReader::parseUint64(std::uint64_t& out) noexcept {
    skipWs();
    if (pos_ >= text_.size() || !tfm::file::isAsciiDigit(text_[pos_])) {
        return false;
    }
    std::uint64_t acc{0U};
    constexpr std::uint64_t kMax{std::numeric_limits<std::uint64_t>::max()};
    while (pos_ < text_.size() && tfm::file::isAsciiDigit(text_[pos_])) {
        const std::uint64_t d{static_cast<std::uint64_t>(text_[pos_++] - '0')};
        if (acc > (kMax - d) / 10ULL) {
            return false;
        }
        acc = (acc * 10ULL) + d;
    }
    out = acc;
    return true;
}

bool ConfigJsonReader::parseInt64(std::int64_t& out) noexcept {
    skipWs();
    if (pos_ >= text_.size()) {
        return false;
    }
    bool negative{false};
    if (text_[pos_] == '-') {
        negative = true;
        ++pos_;
    }
    std::uint64_t mag{0U};
    if (!parseUint64(mag)) {
        return false;
    }
    constexpr std::uint64_t kMaxPos{static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())};
    if (!negative) {
        if (mag > kMaxPos) {
            return false;
        }
        out = static_cast<std::int64_t>(mag);
        return true;
    }
    if (mag > kMaxPos + 1ULL) {
        return false;
    }
    if (mag == kMaxPos + 1ULL) {
        out = std::numeric_limits<std::int64_t>::min();
    } else {
        out = -static_cast<std::int64_t>(mag);
    }
    return true;
}

bool ConfigJsonReader::parseUint32(std::uint32_t& out) noexcept {
    std::uint64_t v{0U};
    if (!parseUint64(v) || v > 0xFFFFFFFFULL) {
        return false;
    }
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool ConfigJsonReader::parseBool(bool& out) noexcept {
    skipWs();
    if (text_.substr(pos_, 4U) == "true") {
        pos_ += 4U;
        out = true;
        return true;
    }
    if (text_.substr(pos_, 5U) == "false") {
        pos_ += 5U;
        out = false;
        return true;
    }
    return false;
}

bool ConfigJsonReader::parseStringArray(std::vector<std::string>& out) {
    out.clear();
    if (!consumeChar('[')) {
        return false;
    }
    if (consumeChar(']')) {
        return true;
    }
    for (;;) {
        if (out.size() >= kMaxArrayItems) {
            return false;
        }
        std::string item{};
        if (!parseString(item)) {
            return false;
        }
        out.push_back(std::move(item));
        if (consumeChar(']')) {
            return true;
        }
        if (!consumeChar(',')) {
            return false;
        }
    }
}

bool ConfigJsonReader::parseUintMap(std::map<std::string, std::uint32_t, std::less<>>& out) {
    out.clear();
    if (!consumeChar('{')) {
        return false;
    }
    if (consumeChar('}')) {
        return true;
    }
    for (;;) {
        if (out.size() >= kMaxArrayItems) {
            return false;
        }
        std::string key{};
        std::uint32_t val{0U};
        if (!parseString(key) || !consumeChar(':') || !parseUint32(val)) {
            return false;
        }
        if (!key.empty()) {
            out[std::move(key)] = val;
        }
        if (consumeChar('}')) {
            return true;
        }
        if (!consumeChar(',')) {
            return false;
        }
    }
}

bool ConfigJsonReader::parseSources(DataSourceKind defaultKind,
                                    std::vector<ManagedDataSource>& out) {
    out.clear();
    if (!consumeChar('[')) {
        return false;
    }
    if (consumeChar(']')) {
        return true;
    }
    for (;;) {
        if (out.size() >= kMaxArrayItems || !consumeChar('{')) {
            return false;
        }
        ManagedDataSource ms{};
        ms.source.kind = defaultKind;
        if (!consumeChar('}')) {
            for (;;) {
                std::string fKey{};
                if (!parseString(fKey) || !consumeChar(':')) {
                    return false;
                }
                if (fKey == "id") {
                    std::uint64_t idVal{0U};
                    if (!parseUint64(idVal)) {
                        return false;
                    }
                    ms.source.id = MediaId{idVal};
                } else if (fKey == "name") {
                    if (!parseString(ms.source.name)) {
                        return false;
                    }
                } else if (fKey == "rootPath") {
                    if (!parseString(ms.source.rootPath)) {
                        return false;
                    }
                } else if (fKey == "kind") {
                    std::string kindStr{};
                    if (!parseString(kindStr)) {
                        return false;
                    }
                    ms.source.kind = ConfigJsonWriter::slugToKind(kindStr);
                } else if (fKey == "enabled") {
                    if (!parseBool(ms.enabled)) {
                        return false;
                    }
                } else if (fKey == "lastItemCount") {
                    std::uint64_t cnt{0U};
                    if (!parseUint64(cnt)) {
                        return false;
                    }
                    ms.lastItemCount = static_cast<std::size_t>(cnt);
                } else {
                    if (!skipValue(3U)) {
                        return false;
                    }
                }
                if (consumeChar('}')) {
                    break;
                }
                if (!consumeChar(',')) {
                    return false;
                }
            }
        }
        if (!ms.source.rootPath.empty()) {
            out.push_back(std::move(ms));
        }
        if (consumeChar(']')) {
            return true;
        }
        if (!consumeChar(',')) {
            return false;
        }
    }
}

bool ConfigJsonReader::skipValue(std::size_t depth) {
    if (depth > kMaxJsonDepth) {
        return false;
    }
    skipWs();
    if (pos_ >= text_.size()) {
        return false;
    }
    const char ch{text_[pos_]};
    if (ch == '"') {
        std::string tmp{};
        return parseString(tmp);
    }
    if (ch == '{') {
        ++pos_;
        if (consumeChar('}')) {
            return true;
        }
        for (;;) {
            std::string k{};
            if (!parseString(k) || !consumeChar(':') || !skipValue(depth + 1U)) {
                return false;
            }
            if (consumeChar('}')) {
                return true;
            }
            if (!consumeChar(',')) {
                return false;
            }
        }
    }
    if (ch == '[') {
        ++pos_;
        if (consumeChar(']')) {
            return true;
        }
        for (;;) {
            if (!skipValue(depth + 1U)) {
                return false;
            }
            if (consumeChar(']')) {
                return true;
            }
            if (!consumeChar(',')) {
                return false;
            }
        }
    }
    if (text_.substr(pos_, 4U) == "true" || text_.substr(pos_, 4U) == "null") {
        pos_ += 4U;
        return true;
    }
    if (text_.substr(pos_, 5U) == "false") {
        pos_ += 5U;
        return true;
    }
    if (ch == '-' || tfm::file::isAsciiDigit(ch)) {
        if (ch == '-') {
            ++pos_;
        }
        std::size_t digits{0U};
        while (pos_ < text_.size() &&
               (tfm::file::isAsciiDigit(text_[pos_]) || text_[pos_] == '.' ||
                text_[pos_] == 'e' || text_[pos_] == 'E' || text_[pos_] == '+' ||
                text_[pos_] == '-')) {
            ++pos_;
            ++digits;
        }
        return digits > 0U;
    }
    return false;
}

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
    if (slash != std::string_view::npos && slash > 0U) {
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
