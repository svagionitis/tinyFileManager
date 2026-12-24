/// @file RenamerPresets.h
/// @brief Persistent named renamer preset store (built-ins + bounded user presets).
#pragma once

#include <cstddef>

#include <string>
#include <string_view>
#include <vector>

#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::file {

/// @struct RenamerPreset
/// @brief Named combination of folder/file templates and empty-dir cleanup option.
struct RenamerPreset final {
    std::string name{};
    std::string dirTemplate{};
    std::string fileTemplate{};
    bool cleanupEmptyDirs{false};
    bool isBuiltIn{false};
};

/// @class RenamerPresets
/// @brief Zero-Qt, zero-regex store persisting user renamer presets at `<dataDir>/rename_presets.json`.
class RenamerPresets final {
public:
    static constexpr std::string_view kDefaultFileName{"rename_presets.json"};
    static constexpr std::size_t kMaxPresets{64U};
    static constexpr std::size_t kMaxFileBytes{128U * 1024U};
    static constexpr std::size_t kMaxNameLen{64U};

    /// @brief Build canonical `<dataDir>/rename_presets.json` path (empty if dataDir empty).
    [[nodiscard]] static std::string defaultPath(std::string_view dataDir);

    /// @brief Return read-only built-in default presets.
    [[nodiscard]] static std::vector<RenamerPreset> builtInPresets();

    /// @brief Load user presets from disk (missing file returns Ok with empty vector).
    [[nodiscard]] static FileError load(const IFileSystem& fs,
                                        std::string_view path,
                                        std::vector<RenamerPreset>& outUserPresets);

    /// @brief Save user presets durably via IFileSystem::writeAtomic() (auto-creating parent dir).
    [[nodiscard]] static FileError save(IFileSystem& fs,
                                        std::string_view path,
                                        const std::vector<RenamerPreset>& userPresets);

    /// @brief Insert or update a user preset (rejects empty/oversized name, empty template, or cap).
    [[nodiscard]] static bool upsertPreset(std::vector<RenamerPreset>& userPresets,
                                           const RenamerPreset& preset);

    /// @brief Remove a user preset by name (ASCII case-insensitive).
    [[nodiscard]] static bool removePreset(std::vector<RenamerPreset>& userPresets,
                                           std::string_view name);

    /// @brief Find a preset by name (ASCII case-insensitive) inside any preset vector.
    [[nodiscard]] static const RenamerPreset* findPreset(
        const std::vector<RenamerPreset>& presets,
        std::string_view name) noexcept;
};

} // namespace tfm::file
