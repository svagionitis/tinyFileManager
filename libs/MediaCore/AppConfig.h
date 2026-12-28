/// @file AppConfig.h
/// @brief Global JSON application configuration (`config.json`) for tinyFileManager.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

/// @struct AppConfig
/// @brief Global persistent application configuration stored as UTF-8 JSON (`config.json`).
struct AppConfig final {
    static constexpr std::uint32_t kCurrentVersion{1U};
    static constexpr std::size_t kMaxConfigBytes{1024U * 1024U};

    std::uint32_t version{kCurrentVersion};
    std::string catalogDbPath{"data/catalog.sqlite"};
    std::string language{"en"};
    std::string uiTheme{"system"};
    std::string ffmpegPath{};
    std::string gstreamerPath{};
    std::string whisperPath{};
    std::string ytDlpPath{};
    std::string probeBackend{"auto"};
    std::string logLevel{"info"};
    bool logFileEnabled{true};
    std::uint32_t logMaxFileMb{5U};
    std::uint32_t logMaxRotatedFiles{5U};
    std::string logOverflowPolicy{"preserve_critical"};
    bool autoWatchEnabled{false};
    std::uint32_t autoWatchDebounceMs{3000U};
    bool apiEnabled{false};
    std::string apiHost{"127.0.0.1"};
    std::uint16_t apiPort{7878U};
    std::string apiKey{};
    std::string httpProxyUrl{};
    std::uint32_t httpTimeoutMs{10000U};

    /// @brief Serialize AppConfig into formatted RFC 8259 UTF-8 JSON.
    /// @param[in] config Configuration to serialize.
    /// @return Formatted JSON string.
    [[nodiscard]] static std::string toJson(const AppConfig& config);

    /// @brief Parse AppConfig from UTF-8 JSON text with strict bounds & depth checks.
    /// @param[in] jsonText Raw JSON document.
    /// @param[out] outConfig Populated on success.
    /// @return True on valid JSON config; false on syntax or bounds errors.
    [[nodiscard]] static bool fromJson(std::string_view jsonText, AppConfig& outConfig);

    /// @brief Load AppConfig from filePath via IFileSystem (missing file -> default Ok).
    /// @param[in] fs Filesystem seam.
    /// @param[in] filePath Path to `config.json`.
    /// @param[out] outConfig Populated on FileError::Ok.
    /// @return FileError::Ok on success (or missing file), or an error on corrupt JSON/I/O.
    [[nodiscard]] static tfm::file::FileError load(const tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   AppConfig& outConfig);

    /// @brief Atomically persist AppConfig as JSON via IFileSystem::writeAtomic().
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] filePath Destination `config.json` path.
    /// @param[in] config Configuration to save.
    /// @return FileError::Ok on success, or an error code on failure.
    [[nodiscard]] static tfm::file::FileError save(tfm::file::IFileSystem& fs,
                                                   std::string_view filePath,
                                                   const AppConfig& config);
};

} // namespace tfm::media
