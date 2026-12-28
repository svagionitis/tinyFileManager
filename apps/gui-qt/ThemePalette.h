/// @file ThemePalette.h
/// @brief Application-wide Fusion style, dark QPalette tokens, and lean QSS loader.
#pragma once

#include <QFont>
#include <QPalette>

class QAbstractItemView;
class QApplication;
class QTableView;

namespace tfm::gui {

inline constexpr int kTableRowHeight{26};
inline constexpr int kInspectorMargin{10};
inline constexpr int kInspectorSpacing{8};
inline constexpr double kBadgeRadius{4.0};
inline constexpr double kCardRadius{6.0};
inline constexpr int kStatusDotSize{7};
inline constexpr int kRowHoverAlpha{36};
inline constexpr int kBannerFadeMs{160};
inline constexpr int kTabFadeMs{120};
inline constexpr int kToastFadeMs{180};
inline constexpr int kToastHoldMs{2400};
inline constexpr int kHeaderSampleRows{50};
inline constexpr int kHeaderMinColWidth{56};
inline constexpr int kHeaderMaxColWidth{420};
inline constexpr int kFilterDebounceMs{150};

/// @brief Build a fixed-pitch font for aligned numeric table columns (size, duration, bitrate).
/// @return System fixed-pitch font sized to 11 px.
[[nodiscard]] QFont tabularFont();

/// @brief Build the dark QPalette covering Active, Inactive, and Disabled color groups.
/// @return Configured dark QPalette using the repository color tokens.
[[nodiscard]] QPalette makeDarkPalette();

/// @brief Apply Fusion base style, dark QPalette, base font, and lean ThemeDark.qss to app.
/// @param[in,out] app Target QApplication instance.
/// @return True if ThemeDark.qss loaded cleanly; palette/style are still applied on failure.
[[nodiscard]] bool applyDarkTheme(QApplication& app);

/// @brief Enable pixel-based vertical and horizontal scrolling on an item view.
/// @param[in,out] view Target item view (no-op if nullptr).
void enableSmoothScroll(QAbstractItemView* view);

/// @brief Resize table columns interactively using header text and a bounded row sample.
/// @param[in,out] view Target table view (no-op if nullptr or missing model/header).
/// @param[in] maxSampleRows Maximum number of rows inspected per column.
/// @param[in] minWidth Minimum clamped column width in pixels.
/// @param[in] maxWidth Maximum clamped column width in pixels.
void sampleResizeColumns(QTableView* view,
                         int maxSampleRows = kHeaderSampleRows,
                         int minWidth = kHeaderMinColWidth,
                         int maxWidth = kHeaderMaxColWidth);

} // namespace tfm::gui
