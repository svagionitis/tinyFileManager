/// @file IconFactory.h
/// @brief Cached HiDPI theme-aware SVG icon loader for tfm-gui.
#pragma once

#include <cstdint>

#include <QIcon>
#include <QString>

namespace tfm::gui {

/// @enum IconId
/// @brief Canonical identifier for embedded brand, navigation, toolbar, and status SVGs.
enum class IconId : std::uint8_t {
    AppGui = 0U,
    Folder,
    Film,
    Tv,
    Music,
    Sync,
    Duplicates,
    Storage,
    Search,
    Image,
    Subtitles,
    Rename,
    Code,
    Sliders,
    Export,
    Wrench,
    Eye,
    Lock,
    Alert,
    PlaceholderPoster,
    PlaceholderFanart,
    PlaceholderActor
};

/// @enum IconTone
/// @brief Semantic tint applied to monochrome UI icons.
enum class IconTone : std::uint8_t {
    Normal = 0U,
    Active,
    Muted
};

/// @brief Return the Qt resource path (`:/icons/...`) for an IconId.
/// @param[in] id Target icon identifier.
/// @return Resource path string.
[[nodiscard]] QString iconResourcePath(IconId id);

/// @brief Load a cached, HiDPI, theme-tinted QIcon for the requested IconId.
/// @param[in] id Target icon identifier.
/// @param[in] darkTheme True for dark theme stroke palette, false for light theme.
/// @param[in] tone Semantic tint (`Normal`, `Active`, or `Muted`).
/// @return Non-null QIcon ready for QAction, QListWidgetItem, or QWidget::setWindowIcon().
[[nodiscard]] QIcon loadIcon(IconId id,
                             bool darkTheme = true,
                             IconTone tone = IconTone::Normal);

} // namespace tfm::gui
