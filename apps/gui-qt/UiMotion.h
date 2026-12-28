/// @file UiMotion.h
/// @brief Opt-out-safe QPropertyAnimation micro-feedback helpers for tfm-gui.
#pragma once

#include <QString>

#include "ThemePalette.h"

class QWidget;

namespace tfm::gui {

/// @brief Enable or disable subtle UI animations globally (useful for tests or reduced motion).
/// @param[in] enabled True to allow animations; false for instant state changes.
void setMotionEnabled(bool enabled) noexcept;

/// @brief Return whether subtle UI animations are currently allowed.
/// @return True when global flag and Qt UI_General effect are both enabled.
[[nodiscard]] bool motionEnabled() noexcept;

/// @brief Reveal or hide a widget with a short opacity fade, canceling any in-flight animation.
/// @param[in,out] widget Target widget (no-op if nullptr).
/// @param[in] visible True to show immediately and fade in; false to fade out then hide.
/// @param[in] durationMs Fade duration in milliseconds.
void animateReveal(QWidget* widget, bool visible, int durationMs = kBannerFadeMs);

/// @brief Apply a subtle opacity fade to a newly selected tab page.
/// @param[in,out] page Tab page widget (no-op if nullptr or motion disabled).
/// @param[in] durationMs Fade duration in milliseconds.
void animateTabFade(QWidget* page, int durationMs = kTabFadeMs);

/// @brief Display a non-focus-stealing transient toast message near parent's bottom-right corner.
/// @param[in] parent Parent window/widget (no-op if nullptr).
/// @param[in] message Message text to display.
/// @param[in] holdMs Duration in milliseconds before fading out.
void showToast(QWidget* parent, const QString& message, int holdMs = kToastHoldMs);

} // namespace tfm::gui
