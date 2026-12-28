/// @file AppConfig.cpp
/// @brief Implementation of global JSON configuration (`config.json`) persistence.
#include "AppConfig.h"

#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include "CatalogExporter.h"
#include "ConfigJson.h"
#include "JsonLite.h"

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
    out.append("\",\n  \"httpProxyUrl\": \"");
    out.append(CatalogExporter::escapeJson(config.httpProxyUrl));
    out.append("\",\n  \"httpTimeoutMs\": ");
    out.append(std::to_string(config.httpTimeoutMs));
    out.append("\n}\n");
    return out;
}

bool AppConfig::fromJson(std::string_view jsonText, AppConfig& outConfig) {
    outConfig = AppConfig{};
    if (jsonText.empty() || (jsonText.size() > kMaxConfigBytes)) {
        return false;
    }

    tfm::file::JsonValue root{};
    if ((tfm::file::JsonLite::parse(jsonText, root) != tfm::file::JsonError::Ok) ||
        !root.isObject()) {
        return false;
    }

    std::uint32_t rawPort{outConfig.apiPort};
    if (!root.readU32("version", outConfig.version) ||
        !root.readStr("catalogDbPath", outConfig.catalogDbPath) ||
        !root.readStr("language", outConfig.language) ||
        !root.readStr("uiTheme", outConfig.uiTheme) ||
        !root.readStr("ffmpegPath", outConfig.ffmpegPath) ||
        !root.readStr("gstreamerPath", outConfig.gstreamerPath) ||
        !root.readStr("whisperPath", outConfig.whisperPath) ||
        !root.readStr("ytDlpPath", outConfig.ytDlpPath) ||
        !root.readStr("probeBackend", outConfig.probeBackend) ||
        !root.readStr("logLevel", outConfig.logLevel) ||
        !root.readBool("logFileEnabled", outConfig.logFileEnabled) ||
        !root.readU32("logMaxFileMb", outConfig.logMaxFileMb) ||
        !root.readU32("logMaxRotatedFiles", outConfig.logMaxRotatedFiles) ||
        !root.readStr("logOverflowPolicy", outConfig.logOverflowPolicy) ||
        !root.readBool("autoWatchEnabled", outConfig.autoWatchEnabled) ||
        !root.readU32("autoWatchDebounceMs", outConfig.autoWatchDebounceMs) ||
        !root.readBool("apiEnabled", outConfig.apiEnabled) ||
        !root.readStr("apiHost", outConfig.apiHost) ||
        !root.readU32("apiPort", rawPort) ||
        !root.readStr("apiKey", outConfig.apiKey) ||
        !root.readStr("httpProxyUrl", outConfig.httpProxyUrl) ||
        !root.readU32("httpTimeoutMs", outConfig.httpTimeoutMs)) {
        return false;
    }

    if (outConfig.httpTimeoutMs == 0U) {
        outConfig.httpTimeoutMs = 10000U;
    }

    outConfig.apiPort = ((rawPort > 0U) && (rawPort <= 65535U))
                            ? static_cast<std::uint16_t>(rawPort)
                            : 7878U;
    if (outConfig.apiHost.empty()) {
        outConfig.apiHost = "127.0.0.1";
    }
    if (outConfig.apiPort == 0U) {
        outConfig.apiPort = 7878U;
    }
    return true;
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
