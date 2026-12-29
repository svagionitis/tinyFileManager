/// @file ImGuiTheme.h
/// @brief Dark/Light theme switching, DPI scaling, and Unicode TTF font loading for tfm-scraper-gui.
#pragma once

#include <cstdint>

struct ImGuiIO;

namespace tfm::scraperui {

/// @enum UiTheme
/// @brief Visual color palette selectable at runtime in tfm-scraper-gui.
enum class UiTheme : std::uint8_t {
    Dark = 0U,
    Light
};

/// @brief Apply Dark or Light ImGui style with DPI-scaled spacing and rounding.
void applyTheme(UiTheme theme, float dpiScale);

/// @brief Attempt to load a system Unicode TTF covering Latin, Greek, and Cyrillic.
/// @return True when a system TTF was loaded; false if falling back to default bitmap font.
[[nodiscard]] bool loadUnicodeFont(ImGuiIO& io, float dpiScale);

} // namespace tfm::scraperui
