/// @file ThemePalette.h
/// @brief Application-wide Fusion style, dark QPalette tokens, and lean QSS loader.
#pragma once

#include <QPalette>

class QApplication;

namespace tfm::gui {

/// @brief Build the dark QPalette covering Active, Inactive, and Disabled color groups.
/// @return Configured dark QPalette using the repository color tokens.
[[nodiscard]] QPalette makeDarkPalette();

/// @brief Apply Fusion base style, dark QPalette, base font, and lean ThemeDark.qss to app.
/// @param[in,out] app Target QApplication instance.
/// @return True if ThemeDark.qss loaded cleanly; palette/style are still applied on failure.
[[nodiscard]] bool applyDarkTheme(QApplication& app);

} // namespace tfm::gui
