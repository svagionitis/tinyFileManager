/// @file JsonLite.h
/// @brief Zero-dependency, bounded-depth RFC 8259 JSON parser for untrusted payloads.
#pragma once

#include <cstddef>
#include <cstdint>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace tfm::file {

/// @enum JsonError
/// @brief Status codes returned by JsonLite::parse().
enum class JsonError : std::uint8_t {
    Ok = 0U,             ///< JSON parsed cleanly.
    EmptyInput,          ///< Input is empty or whitespace-only.
    PayloadTooLarge,     ///< Input exceeds kMaxPayloadBytes (16 MiB).
    DepthLimitExceeded,  ///< Nesting depth exceeds kMaxDepth (32).
    MalformedSyntax      ///< Invalid token, unterminated string, or trailing garbage.
};

/// @enum JsonKind
/// @brief Discriminator tag for JsonValue.
enum class JsonKind : std::uint8_t {
    Null = 0U,
    Bool,
    Number,
    String,
    Array,
    Object
};

/// @struct JsonValue
/// @brief Lightweight value tree node representing any RFC 8259 JSON value.
struct JsonValue final {
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;

    double numberVal{0.0};
    std::string stringVal{};
    Array arrayVal{};
    Object objectVal{};
    JsonKind kind{JsonKind::Null};
    bool boolVal{false};

    /// @brief Check if this value is a JSON object.
    [[nodiscard]] bool isObject() const noexcept { return kind == JsonKind::Object; }

    /// @brief Check if this value is a JSON array.
    [[nodiscard]] bool isArray() const noexcept { return kind == JsonKind::Array; }

    /// @brief Check if this value is a JSON string.
    [[nodiscard]] bool isString() const noexcept { return kind == JsonKind::String; }

    /// @brief Check if this value is a JSON number.
    [[nodiscard]] bool isNumber() const noexcept { return kind == JsonKind::Number; }

    /// @brief Check if this value is a JSON boolean.
    [[nodiscard]] bool isBool() const noexcept { return kind == JsonKind::Bool; }

    /// @brief Look up a child member in an Object node.
    /// @param[in] key Member key.
    /// @return Pointer to child JsonValue, or nullptr if not an object or key absent.
    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;

    /// @brief Extract a child string member, returning empty view if missing or wrong type.
    [[nodiscard]] std::string_view getString(std::string_view key) const noexcept;

    /// @brief Extract a child boolean member, returning fallback if missing or wrong type.
    [[nodiscard]] bool getBool(std::string_view key, bool fallback = false) const noexcept;

    /// @brief Extract a child number member, returning fallback if missing or wrong type.
    [[nodiscard]] double getNumber(std::string_view key, double fallback = 0.0) const noexcept;

    /// @brief Extract a child integer member, returning fallback if missing or wrong type.
    [[nodiscard]] std::int64_t getInt64(std::string_view key, std::int64_t fallback = 0) const noexcept;

    /// @brief Strictly read this number node as an unsigned 64-bit integer.
    /// @param[out] out Populated on success.
    /// @return True if node is a finite, non-negative, integral number in uint64 range.
    [[nodiscard]] bool readUint64(std::uint64_t& out) const noexcept;

    /// @brief Strictly read this number node as a signed 64-bit integer.
    /// @param[out] out Populated on success.
    /// @return True if node is a finite, integral number in int64 range.
    [[nodiscard]] bool readInt64(std::int64_t& out) const noexcept;

    /// @brief Strictly read this number node as an unsigned 32-bit integer.
    /// @param[out] out Populated on success.
    /// @return True if node is a finite, non-negative, integral number in uint32 range.
    [[nodiscard]] bool readUint32(std::uint32_t& out) const noexcept;

    /// @brief Read an optional string field from this object node.
    /// @return True if key is absent (dst unchanged) or holds a string; false on wrong type.
    [[nodiscard]] bool readStr(std::string_view key, std::string& dst) const;

    /// @brief Read an optional boolean field from this object node.
    /// @return True if key is absent (dst unchanged) or holds a bool; false on wrong type.
    [[nodiscard]] bool readBool(std::string_view key, bool& dst) const noexcept;

    /// @brief Read an optional uint32 field from this object node.
    /// @return True if key is absent (dst unchanged) or holds a valid uint32; false otherwise.
    [[nodiscard]] bool readU32(std::string_view key, std::uint32_t& dst) const noexcept;

    /// @brief Read an optional uint64 field from this object node.
    /// @return True if key is absent (dst unchanged) or holds a valid uint64; false otherwise.
    [[nodiscard]] bool readU64(std::string_view key, std::uint64_t& dst) const noexcept;

    /// @brief Read an optional int64 field from this object node.
    /// @return True if key is absent (dst unchanged) or holds a valid int64; false otherwise.
    [[nodiscard]] bool readI64(std::string_view key, std::int64_t& dst) const noexcept;

    /// @brief Read an optional string-array field from this object node.
    /// @param[in] key Member key.
    /// @param[out] dst Replaced with array strings when key is present.
    /// @param[in] maxItems Maximum permitted element count.
    /// @return True if key is absent or holds a bounded array of strings; false otherwise.
    [[nodiscard]] bool readStrArr(std::string_view key,
                                  std::vector<std::string>& dst,
                                  std::size_t maxItems = 4096U) const;
};

/// @class JsonLite
/// @brief Bounded-depth JSON parser with strict size and recursion caps (zero std::regex).
class JsonLite final {
public:
    static constexpr std::size_t kMaxPayloadBytes{16U * 1024U * 1024U};
    static constexpr std::size_t kMaxDepth{32U};

    /// @brief Parse a UTF-8 JSON payload into a JsonValue tree.
    /// @param[in] json Raw UTF-8 JSON text.
    /// @param[out] outValue Populated on JsonError::Ok.
    /// @param[in] maxDepth Maximum nesting depth (capped at kMaxDepth).
    /// @return JsonError::Ok on success, or an error code on malformed/unsafe input.
    [[nodiscard]] static JsonError parse(std::string_view json,
                                         JsonValue& outValue,
                                         std::size_t maxDepth = kMaxDepth);
};

} // namespace tfm::file
