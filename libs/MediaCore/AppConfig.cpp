/// @file AppConfig.cpp
/// @brief Implementation of global JSON configuration (`config.json`) persistence.
#include "AppConfig.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CatalogExporter.h"
#include "ConfigJson.h"

namespace tfm::media {

std::string AppConfig::toJson(const AppConfig& config) {
    std::string out{};
    out.reserve(256U);
    out.append("{\n  \"version\": ");
    out.append(std::to_string(config.version));
    out.append(",\n  \"catalogDbPath\": \"");
    out.append(CatalogExporter::escapeJson(config.catalogDbPath));
    out.append("\",\n  \"language\": \"");
    out.append(CatalogExporter::escapeJson(config.language));
    out.append("\",\n  \"uiTheme\": \"");
    out.append(CatalogExporter::escapeJson(config.uiTheme));
    out.append("\",\n  \"ffmpegPath\": \"");
    out.append(CatalogExporter::escapeJson(config.ffmpegPath));
    out.append("\",\n  \"gstreamerPath\": \"");
    out.append(CatalogExporter::escapeJson(config.gstreamerPath));
    out.append("\",\n  \"whisperPath\": \"");
    out.append(CatalogExporter::escapeJson(config.whisperPath));
    out.append("\"\n}\n");
    return out;
}

bool AppConfig::fromJson(std::string_view jsonText, AppConfig& outConfig) {
    outConfig = AppConfig{};
    if (jsonText.empty() || jsonText.size() > kMaxConfigBytes) {
        return false;
    }

    ConfigJsonReader p{jsonText};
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
            if (!p.parseUint32(outConfig.version)) {
                return false;
            }
        } else if (key == "catalogDbPath") {
            if (!p.parseString(outConfig.catalogDbPath)) {
                return false;
            }
        } else if (key == "language") {
            if (!p.parseString(outConfig.language)) {
                return false;
            }
        } else if (key == "uiTheme") {
            if (!p.parseString(outConfig.uiTheme)) {
                return false;
            }
        } else if (key == "ffmpegPath") {
            if (!p.parseString(outConfig.ffmpegPath)) {
                return false;
            }
        } else if (key == "gstreamerPath") {
            if (!p.parseString(outConfig.gstreamerPath)) {
                return false;
            }
        } else if (key == "whisperPath") {
            if (!p.parseString(outConfig.whisperPath)) {
                return false;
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
    return ConfigJsonWriter::writeAtomicJson(fs, filePath, toJson(config));
}

} // namespace tfm::media
