/// @file ConfigJson.h
/// @brief Bounded, zero-Qt RFC 8259 JSON reader and writer for configuration files.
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

/// @class ConfigJsonReader
/// @brief Strict, bounded JSON pull parser with internal recursion depth limits and zero std::regex.
class ConfigJsonReader final {
public:
    static constexpr std::size_t kMaxJsonDepth{16U};
    static constexpr std::size_t kMaxArrayItems{4096U};

    /// @brief Construct reader over a UTF-8 JSON buffer.
    /// @param[in] text Input JSON text.
    explicit ConfigJsonReader(std::string_view text) noexcept;

    /// @brief Advance past JSON whitespace characters.
    void skipWs() noexcept;

    /// @brief Consume a specific delimiter if present after whitespace.
    /// @param[in] expected Expected ASCII delimiter.
    /// @return True if consumed.
    [[nodiscard]] bool consumeChar(char expected) noexcept;

    /// @brief Peek whether the next non-whitespace character matches expected.
    /// @param[in] expected Expected ASCII character.
    /// @return True if matched.
    [[nodiscard]] bool peekChar(char expected) noexcept;

    /// @brief Return true if all remaining bytes are whitespace.
    [[nodiscard]] bool atEnd() noexcept;

    /// @brief Parse a quoted JSON string with standard escapes.
    /// @param[out] out Decoded UTF-8 string.
    /// @return True on valid string.
    [[nodiscard]] bool parseString(std::string& out);

    /// @brief Parse an unsigned 64-bit integer with overflow checking.
    /// @param[out] out Parsed integer.
    /// @return True on valid uint64.
    [[nodiscard]] bool parseUint64(std::uint64_t& out) noexcept;

    /// @brief Parse a signed 64-bit integer with overflow checking.
    /// @param[out] out Parsed integer.
    /// @return True on valid int64.
    [[nodiscard]] bool parseInt64(std::int64_t& out) noexcept;

    /// @brief Parse an unsigned 32-bit integer with range checking.
    /// @param[out] out Parsed integer.
    /// @return True on valid uint32.
    [[nodiscard]] bool parseUint32(std::uint32_t& out) noexcept;

    /// @brief Parse a JSON boolean literal (`true` or `false`).
    /// @param[out] out Parsed boolean.
    /// @return True on valid boolean.
    [[nodiscard]] bool parseBool(bool& out) noexcept;

    /// @brief Parse a JSON array of strings (bounded by kMaxArrayItems).
    /// @param[out] out Populated string vector.
    /// @return True on valid string array.
    [[nodiscard]] bool parseStringArray(std::vector<std::string>& out);

    /// @brief Parse a JSON object mapping string keys to uint32 values.
    /// @param[out] out Populated map.
    /// @return True on valid map object.
    [[nodiscard]] bool parseUintMap(std::map<std::string, std::uint32_t, std::less<>>& out);

    /// @brief Parse a JSON array of ManagedDataSource objects.
    /// @param[in] defaultKind Default DataSourceKind when omitted.
    /// @param[out] out Populated list of non-empty data sources.
    /// @return True on valid array.
    [[nodiscard]] bool parseSources(DataSourceKind defaultKind,
                                    std::vector<ManagedDataSource>& out);

    /// @brief Skip any JSON value while enforcing kMaxJsonDepth.
    /// @param[in] depth Current nesting depth.
    /// @return True on valid JSON value within depth bounds.
    [[nodiscard]] bool skipValue(std::size_t depth);

private:
    std::string_view text_{};
    std::size_t pos_{0U};
};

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
