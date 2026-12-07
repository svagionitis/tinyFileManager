/// @file JsonLite.h
/// @brief Zero-dependency, bounded-depth RFC 8259 JSON parser for untrusted scraper payloads.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace tfm::scraper {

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

    /// @brief Extract a child number member, returning fallback if missing or wrong type.
    [[nodiscard]] double getNumber(std::string_view key, double fallback = 0.0) const noexcept;

    /// @brief Extract a child integer member, returning fallback if missing or wrong type.
    [[nodiscard]] std::int64_t getInt64(std::string_view key, std::int64_t fallback = 0) const noexcept;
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
    /// @return JsonError::Ok on success, or an error code on malformed/unsafe input.
    [[nodiscard]] static JsonError parse(std::string_view json, JsonValue& outValue);
};

} // namespace tfm::scraper
