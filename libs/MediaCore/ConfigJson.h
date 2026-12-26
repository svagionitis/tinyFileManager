/// @file ConfigJson.h
/// @brief Zero-Qt formatting and atomic persistence helpers for modular JSON configuration files.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "DataSourceRegistry.h"
#include "FileTypes.h"
#include "IFileSystem.h"

namespace tfm::media {

/// @class ConfigJsonWriter
/// @brief Formatting and atomic-persistence helpers for modular JSON configuration files.
class ConfigJsonWriter final {
public:
    /// @brief Convert DataSourceKind to its canonical JSON slug.
    /// @param[in] kind Data source category.
    /// @return Canonical lowercase slug.
    [[nodiscard]] static std::string_view kindToSlug(DataSourceKind kind) noexcept;

    /// @brief Parse DataSourceKind from a JSON slug (ASCII case-insensitive).
    /// @param[in] slug Input slug.
    /// @return Matching DataSourceKind (defaults to GenericFiles).
    [[nodiscard]] static DataSourceKind slugToKind(std::string_view slug) noexcept;

    /// @brief Append a formatted JSON string array.
    /// @param[in,out] out Output JSON buffer.
    /// @param[in] items String values to emit.
    static void appendStringArray(std::string& out, const std::vector<std::string>& items);

    /// @brief Append a formatted JSON object mapping strings to uint32 values.
    /// @param[in,out] out Output JSON buffer.
    /// @param[in] map Key-value map.
    /// @param[in] indent Space indentation for entries.
    static void appendUintMap(std::string& out,
                              const std::map<std::string, std::uint32_t, std::less<>>& map,
                              std::size_t indent);

    /// @brief Append a formatted JSON array of ManagedDataSource objects.
    /// @param[in,out] out Output JSON buffer.
    /// @param[in] sources Data sources to serialize.
    /// @param[in] indent Space indentation for array objects.
    static void appendSources(std::string& out,
                              const std::vector<ManagedDataSource>& sources,
                              std::size_t indent);

    /// @brief Create parent directories and atomically write UTF-8 JSON bytes via IFileSystem.
    /// @param[in,out] fs Filesystem seam.
    /// @param[in] filePath Destination file path.
    /// @param[in] jsonText Formatted UTF-8 JSON payload.
    /// @return FileError::Ok on success.
    [[nodiscard]] static tfm::file::FileError writeAtomicJson(tfm::file::IFileSystem& fs,
                                                              std::string_view filePath,
                                                              std::string_view jsonText);
};

} // namespace tfm::media
