/// @file IconFactory.h
/// @brief Cached HiDPI theme-aware SVG icon loader for tfm-gui.
#pragma once

#include <cstddef>
#include <cstdint>

#include <QColor>
#include <QIcon>
#include <QPixmap>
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
    PlaceholderActor,
    Database,
    ScanRefresh,
    CloudSync,
    Terminal,
    Cast,
    Server,
    Filter,
    Edit,
    BulkEdit,
    Probe,
    AspectRatio,
    Camera
};

/// @enum IconTone
/// @brief Semantic tint applied to monochrome UI icons.
enum class IconTone : std::uint8_t {
    Normal = 0U,
    Active,
    Muted
};

/// @brief Maximum number of cached icon/pixmap entries before cache reset.
inline constexpr std::size_t kMaxIconCacheEntries{256U};

/// @brief Return the Qt resource path (`:/icons/...`) for an IconId.
/// @param[in] id Target icon identifier.
/// @return Resource path string.
[[nodiscard]] QString iconResourcePath(IconId id);

/// @brief Load a cached HiDPI QPixmap rendered at exact logical size and DPR.
/// @param[in] id Target icon identifier.
/// @param[in] logicalPx Logical width/height in pixels (clamped to [1, 1024]).
/// @param[in] dpr Device pixel ratio (clamped to [1.0, 4.0]).
/// @param[in] color Optional tint color for monochrome icons (ignored for multi-color SVGs).
/// @return Rendered QPixmap with devicePixelRatio set, or null QPixmap on error.
[[nodiscard]] QPixmap loadIconPixmap(IconId id,
                                     int logicalPx,
                                     qreal dpr,
                                     const QColor& color = QColor{});

/// @brief Load a cached, HiDPI, theme-tinted QIcon for an explicit size and DPR.
/// @param[in] id Target icon identifier.
/// @param[in] logicalPx Logical width/height in pixels (clamped to [1, 1024]).
/// @param[in] dpr Device pixel ratio (clamped to [1.0, 4.0]).
/// @param[in] darkTheme True for dark theme stroke palette, false for light theme.
/// @param[in] tone Semantic tint (`Normal`, `Active`, or `Muted`).
/// @return Non-null QIcon ready for QAction, QListWidgetItem, or QWidget::setWindowIcon().
[[nodiscard]] QIcon loadIconForDpr(IconId id,
                                   int logicalPx,
                                   qreal dpr,
                                   bool darkTheme = true,
                                   IconTone tone = IconTone::Normal);

/// @brief Load a cached, HiDPI, theme-tinted QIcon using default size and screen DPR.
/// @param[in] id Target icon identifier.
/// @param[in] darkTheme True for dark theme stroke palette, false for light theme.
/// @param[in] tone Semantic tint (`Normal`, `Active`, or `Muted`).
/// @return Non-null QIcon ready for QAction, QListWidgetItem, or QWidget::setWindowIcon().
[[nodiscard]] QIcon loadIcon(IconId id,
                             bool darkTheme = true,
                             IconTone tone = IconTone::Normal);

/// @brief Clear all cached SVG icon and pixmap entries.
void clearIconCache();

/// @brief Return total number of entries currently held in icon and pixmap caches.
/// @return Combined cache entry count.
[[nodiscard]] std::size_t iconCacheSize() noexcept;

} // namespace tfm::gui
