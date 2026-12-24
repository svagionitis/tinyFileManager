/// @file RenamerRenderer.h
/// @brief Zero-regex chained token renderers for RenamerEngine JMTE templates.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>

namespace tfm::file {

/// @class RenamerRenderer
/// @brief Applies bounded, locale-independent JMTE-style renderer chains to token values.
class RenamerRenderer final {
public:
    static constexpr std::size_t kMaxRenderers{8U};
    static constexpr std::size_t kMaxOutputLen{1024U};

    /// @brief Apply a semicolon-separated renderer chain to a token value.
    /// @param[in,out] value Input value transformed in place.
    /// @param[in] chain Renderer list (e.g. "stripArticle;ascii;lower;underscore").
    /// @return True if all renderers were valid and within bounds; false otherwise.
    [[nodiscard]] static bool applyChain(std::string& value, std::string_view chain);
};

} // namespace tfm::file
