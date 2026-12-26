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
    out.append("\",\n  \"ytDlpPath\": \"");
    out.append(CatalogExporter::escapeJson(config.ytDlpPath));
    out.append("\",\n  \"probeBackend\": \"");
    out.append(CatalogExporter::escapeJson(config.probeBackend));
    out.append("\",\n  \"logLevel\": \"");
    out.append(CatalogExporter::escapeJson(config.logLevel));
    out.append("\",\n  \"logFileEnabled\": ");
    out.append(config.logFileEnabled ? "true" : "false");
    out.append(",\n  \"logMaxFileMb\": ");
    out.append(std::to_string(config.logMaxFileMb));
    out.append(",\n  \"logMaxRotatedFiles\": ");
    out.append(std::to_string(config.logMaxRotatedFiles));
    out.append(",\n  \"logOverflowPolicy\": \"");
    out.append(CatalogExporter::escapeJson(config.logOverflowPolicy));
    out.append("\",\n  \"autoWatchEnabled\": ");
    out.append(config.autoWatchEnabled ? "true" : "false");
    out.append(",\n  \"autoWatchDebounceMs\": ");
    out.append(std::to_string(config.autoWatchDebounceMs));
    out.append(",\n  \"apiEnabled\": ");
    out.append(config.apiEnabled ? "true" : "false");
    out.append(",\n  \"apiHost\": \"");
    out.append(CatalogExporter::escapeJson(config.apiHost));
    out.append("\",\n  \"apiPort\": ");
    out.append(std::to_string(config.apiPort));
    out.append(",\n  \"apiKey\": \"");
    out.append(CatalogExporter::escapeJson(config.apiKey));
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
        } else if (key == "ytDlpPath") {
            if (!p.parseString(outConfig.ytDlpPath)) {
                return false;
            }
        } else if (key == "probeBackend") {
            if (!p.parseString(outConfig.probeBackend)) {
                return false;
            }
        } else if (key == "logLevel") {
            if (!p.parseString(outConfig.logLevel)) {
                return false;
            }
        } else if (key == "logFileEnabled") {
            if (!p.parseBool(outConfig.logFileEnabled)) {
                return false;
            }
        } else if (key == "logMaxFileMb") {
            if (!p.parseUint32(outConfig.logMaxFileMb)) {
                return false;
            }
        } else if (key == "logMaxRotatedFiles") {
            if (!p.parseUint32(outConfig.logMaxRotatedFiles)) {
                return false;
            }
        } else if (key == "logOverflowPolicy") {
            if (!p.parseString(outConfig.logOverflowPolicy)) {
                return false;
            }
        } else if (key == "autoWatchEnabled") {
            if (!p.parseBool(outConfig.autoWatchEnabled)) {
                return false;
            }
        } else if (key == "autoWatchDebounceMs") {
            if (!p.parseUint32(outConfig.autoWatchDebounceMs)) {
                return false;
            }
        } else if (key == "apiEnabled") {
            if (!p.parseBool(outConfig.apiEnabled)) {
                return false;
            }
        } else if (key == "apiHost") {
            if (!p.parseString(outConfig.apiHost)) {
                return false;
            }
        } else if (key == "apiPort") {
            std::uint32_t rawPort{7878U};
            if (!p.parseUint32(rawPort)) {
                return false;
            }
            outConfig.apiPort = (rawPort > 0U && rawPort <= 65535U)
                                    ? static_cast<std::uint16_t>(rawPort)
                                    : 7878U;
        } else if (key == "apiKey") {
            if (!p.parseString(outConfig.apiKey)) {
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

    if (outConfig.apiHost.empty()) {
        outConfig.apiHost = "127.0.0.1";
    }
    if (outConfig.apiPort == 0U) {
        outConfig.apiPort = 7878U;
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
