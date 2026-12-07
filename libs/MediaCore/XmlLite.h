/// @file XmlLite.h
/// @brief Zero-dependency, bounded-depth XML DOM parser and serializer for Kodi NFO files.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tfm::media {

/// @enum XmlError
/// @brief Status codes returned by XmlLite::parse().
enum class XmlError : std::uint8_t {
    Ok = 0U,             ///< XML parsed cleanly.
    EmptyInput,          ///< Input buffer is empty or contains no root element.
    PayloadTooLarge,     ///< Input exceeds kMaxPayloadBytes (4 MiB).
    DepthLimitExceeded,  ///< Nesting depth exceeds kMaxDepth (32).
    ForbiddenConstruct,  ///< DTD or ENTITY declaration rejected (XXE defense).
    MalformedSyntax      ///< Unclosed tag, mismatched end tag, or invalid syntax.
};

/// @struct XmlNode
/// @brief Lightweight XML element node with attributes, text content, and child elements.
struct XmlNode final {
    std::string tag{};                                       ///< Element tag name.
    std::string text{};                                      ///< Concatenated text/CDATA content.
    std::vector<std::pair<std::string, std::string>> attrs{}; ///< Ordered attribute key/value pairs.
    std::vector<XmlNode> children{};                         ///< Ordered child elements.

    /// @brief Look up an attribute value by exact name.
    /// @param[in] name Attribute name.
    /// @return Attribute value view, or empty view if absent.
    [[nodiscard]] std::string_view attr(std::string_view name) const noexcept;

    /// @brief Find the first child element with a matching tag name.
    /// @param[in] childTag Tag name to search for.
    /// @return Pointer to child node, or nullptr if not found.
    [[nodiscard]] const XmlNode* findChild(std::string_view childTag) const noexcept;
};

/// @class XmlLite
/// @brief Safe, bounded-depth XML parser and serializer (zero external dependencies, zero std::regex).
class XmlLite final {
public:
    static constexpr std::size_t kMaxPayloadBytes{4U * 1024U * 1024U};
    static constexpr std::size_t kMaxDepth{32U};

    /// @brief Parse UTF-8 XML text into a root XmlNode tree.
    /// @param[in] xml Raw XML text.
    /// @param[out] outRoot Populated on XmlError::Ok.
    /// @return XmlError::Ok on success, or an error code on malformed/unsafe input.
    [[nodiscard]] static XmlError parse(std::string_view xml, XmlNode& outRoot);

    /// @brief Serialize an XmlNode tree to UTF-8 XML with an XML declaration header.
    /// @param[in] root Root element node.
    /// @return Formatted UTF-8 XML string.
    [[nodiscard]] static std::string serialize(const XmlNode& root);

    /// @brief Escape XML special characters (&, <, >, ", ').
    /// @param[in] text Raw text.
    /// @return XML-escaped string.
    [[nodiscard]] static std::string escapeXml(std::string_view text);

    /// @brief Unescape XML entities (&amp;, &lt;, &gt;, &quot;, &apos;, numeric refs).
    /// @param[in] text Escaped XML text.
    /// @return Unescaped UTF-8 string.
    [[nodiscard]] static std::string unescapeXml(std::string_view text);
};

} // namespace tfm::media
