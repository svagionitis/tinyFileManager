/// @file AppConfig.cpp
/// @brief Implementation of zero-Qt JSON configuration (`config.json`) persistence.
#include "AppConfig.h"

#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "CatalogExporter.h"

namespace tfm::media {

namespace {

constexpr std::size_t kMaxJsonDepth{16U};
constexpr std::size_t kMaxSources{4096U};

std::string_view kindToSlug(DataSourceKind kind) noexcept {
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

DataSourceKind slugToKind(std::string_view slug) noexcept {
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

class MiniJsonParser final {
public:
    explicit MiniJsonParser(std::string_view text) noexcept : text_{text} {}

    void skipWs() noexcept {
        while (pos_ < text_.size()) {
            const char ch{text_[pos_]};
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    [[nodiscard]] bool consumeChar(char expected) noexcept {
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    [[nodiscard]] bool peekChar(char expected) noexcept {
        skipWs();
        return (pos_ < text_.size()) && (text_[pos_] == expected);
    }

    [[nodiscard]] bool parseString(std::string& out) {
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

    [[nodiscard]] bool parseUint64(std::uint64_t& out) noexcept {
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

    [[nodiscard]] bool parseBool(bool& out) noexcept {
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

    [[nodiscard]] bool skipValue(std::size_t depth) {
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

    [[nodiscard]] bool atEnd() noexcept {
        skipWs();
        return pos_ >= text_.size();
    }

private:
    std::string_view text_{};
    std::size_t pos_{0U};
};

} // namespace

std::string AppConfig::toJson(const AppConfig& config) {
    std::string out{};
    out.reserve(256U + config.dataSources.size() * 128U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(config.version));
    out.append(",\n  \"catalogDbPath\": \"");
    out.append(CatalogExporter::escapeJson(config.catalogDbPath));
    out.append("\",\n  \"dataSources\": [");
    for (std::size_t i{0U}; i < config.dataSources.size(); ++i) {
        const ManagedDataSource& ms{config.dataSources[i]};
        if (i > 0U) {
            out.push_back(',');
        }
        out.append("\n    {\n      \"id\": ");
        out.append(std::to_string(ms.source.id.value()));
        out.append(",\n      \"name\": \"");
        out.append(CatalogExporter::escapeJson(ms.source.name));
        out.append("\",\n      \"rootPath\": \"");
        out.append(CatalogExporter::escapeJson(ms.source.rootPath));
        out.append("\",\n      \"kind\": \"");
        out.append(kindToSlug(ms.source.kind));
        out.append("\",\n      \"enabled\": ");
        out.append(ms.enabled ? "true" : "false");
        out.append(",\n      \"lastItemCount\": ");
        out.append(std::to_string(ms.lastItemCount));
        out.append("\n    }");
    }
    if (!config.dataSources.empty()) {
        out.append("\n  ");
    }
    out.append("]\n}\n");
    return out;
}

bool AppConfig::fromJson(std::string_view jsonText, AppConfig& outConfig) {
    outConfig = AppConfig{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }

    MiniJsonParser p{jsonText};
    if (!p.consumeChar('{')) {
        return false;
    }
    if (p.consumeChar('}')) {
        return p.atEnd();
    }

    for (;;) {
        std::string key{};
        if (!p.parseString(key) || !p.consumeChar(':')) {
            return false;
        }
        if (key == "version") {
            std::uint64_t v{0U};
            if (!p.parseUint64(v) || v > 0xFFFFFFFFULL) {
                return false;
            }
            outConfig.version = static_cast<std::uint32_t>(v);
        } else if (key == "catalogDbPath") {
            if (!p.parseString(outConfig.catalogDbPath)) {
                return false;
            }
        } else if (key == "dataSources") {
            if (!p.consumeChar('[')) {
                return false;
            }
            if (!p.consumeChar(']')) {
                for (;;) {
                    if (outConfig.dataSources.size() >= kMaxSources || !p.consumeChar('{')) {
                        return false;
                    }
                    ManagedDataSource ms{};
                    if (!p.consumeChar('}')) {
                        for (;;) {
                            std::string fKey{};
                            if (!p.parseString(fKey) || !p.consumeChar(':')) {
                                return false;
                            }
                            if (fKey == "id") {
                                std::uint64_t idVal{0U};
                                if (!p.parseUint64(idVal)) {
                                    return false;
                                }
                                ms.source.id = MediaId{idVal};
                            } else if (fKey == "name") {
                                if (!p.parseString(ms.source.name)) {
                                    return false;
                                }
                            } else if (fKey == "rootPath") {
                                if (!p.parseString(ms.source.rootPath)) {
                                    return false;
                                }
                            } else if (fKey == "kind") {
                                std::string kindStr{};
                                if (!p.parseString(kindStr)) {
                                    return false;
                                }
                                ms.source.kind = slugToKind(kindStr);
                            } else if (fKey == "enabled") {
                                if (!p.parseBool(ms.enabled)) {
                                    return false;
                                }
                            } else if (fKey == "lastItemCount") {
                                std::uint64_t cnt{0U};
                                if (!p.parseUint64(cnt)) {
                                    return false;
                                }
                                ms.lastItemCount = static_cast<std::size_t>(cnt);
                            } else {
                                if (!p.skipValue(3U)) {
                                    return false;
                                }
                            }
                            if (p.consumeChar('}')) {
                                break;
                            }
                            if (!p.consumeChar(',')) {
                                return false;
                            }
                        }
                    }
                    if (!ms.source.rootPath.empty()) {
                        outConfig.dataSources.push_back(std::move(ms));
                    }
                    if (p.consumeChar(']')) {
                        break;
                    }
                    if (!p.consumeChar(',')) {
                        return false;
                    }
                }
            }
        } else {
            if (!p.skipValue(1U)) {
                return false;
            }
        }

        if (p.consumeChar('}')) {
            break;
        }
        if (!p.consumeChar(',')) {
            return false;
        }
    }

    return p.atEnd();
}

tfm::file::FileError AppConfig::load(const tfm::file::IFileSystem& fs,
                                     std::string_view filePath,
                                     AppConfig& outConfig) {
    outConfig = AppConfig{};
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    if (!fs.exists(filePath)) {
        return tfm::file::FileError::Ok;
    }
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError readErr{fs.readBytes(filePath, bytes)};
    if (readErr != tfm::file::FileError::Ok) {
        return readErr;
    }
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    return fromJson(text, outConfig) ? tfm::file::FileError::Ok : tfm::file::FileError::IoError;
}

tfm::file::FileError AppConfig::save(tfm::file::IFileSystem& fs,
                                     std::string_view filePath,
                                     const AppConfig& config) {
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
    const std::string json{toJson(config)};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(json.size());
    for (const char ch : json) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return fs.writeAtomic(filePath, bytes);
}

} // namespace tfm::media
