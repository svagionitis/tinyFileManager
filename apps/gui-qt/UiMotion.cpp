/// @file UiMotion.cpp
/// @brief Implementation of opt-out-safe QPropertyAnimation micro-feedback helpers.
#include "UiMotion.h"

#include <memory>

#include <QApplication>
#include <QEasingCurve>
#include <QGraphicsEffect>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>
#include <QVariant>
#include <QWidget>

namespace tfm::gui {
namespace {

bool gMotionEnabled{true};

constexpr const char* kActiveAnimProp{"tfm_active_anim"};
constexpr int kToastMargin{16};
constexpr int kToastPadX{12};
constexpr int kToastPadY{6};

void cancelActiveAnim(QWidget* widget) {
    if (widget == nullptr) {
        return;
    }
    const QVariant v{widget->property(kActiveAnimProp)};
    QObject* rawObj{v.value<QObject*>()};
    if (auto* anim{qobject_cast<QPropertyAnimation*>(rawObj)}; anim != nullptr) {
        anim->stop();
        anim->deleteLater();
    }
    widget->setProperty(kActiveAnimProp, QVariant{});
}

[[nodiscard]] QGraphicsOpacityEffect* ensureOpacityEffect(QWidget* widget) {
    if (widget == nullptr) {
        return nullptr;
    }
    QGraphicsEffect* existing{widget->graphicsEffect()};
    if (auto* opacity{qobject_cast<QGraphicsOpacityEffect*>(existing)}; opacity != nullptr) {
        return opacity;
    }
    if (existing != nullptr) {
        return nullptr;
    }
    auto effectOwner{std::make_unique<QGraphicsOpacityEffect>(widget)};
    QGraphicsOpacityEffect* effect{effectOwner.release()};
    effect->setOpacity(1.0);
    widget->setGraphicsEffect(effect);
    return effect;
}

} // namespace

void setMotionEnabled(bool enabled) noexcept {
    gMotionEnabled = enabled;
}

bool motionEnabled() noexcept {
    if (!gMotionEnabled) {
        return false;
    }
    if (qApp != nullptr) {
        return QApplication::isEffectEnabled(Qt::UI_General);
    }
    return true;
}

void animateReveal(QWidget* widget, bool visible, int durationMs) {
    if (widget == nullptr) {
        return;
    }
    cancelActiveAnim(widget);

    if (!motionEnabled() || (durationMs <= 0)) {
        widget->setVisible(visible);
        if (auto* opacity{qobject_cast<QGraphicsOpacityEffect*>(widget->graphicsEffect())};
            opacity != nullptr) {
            opacity->setOpacity(visible ? 1.0 : 0.0);
        }
        return;
    }

    QGraphicsOpacityEffect* effect{ensureOpacityEffect(widget)};
    if (effect == nullptr) {
        widget->setVisible(visible);
        return;
    }

    // Show synchronously so callers inspecting isVisible() immediately observe the new state.
    if (visible) {
        widget->setVisible(true);
    }

    auto animOwner{std::make_unique<QPropertyAnimation>(effect, "opacity", widget)};
    QPropertyAnimation* anim{animOwner.release()};
    anim->setDuration(durationMs);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->setStartValue(visible ? 0.0 : effect->opacity());
    anim->setEndValue(visible ? 1.0 : 0.0);
    widget->setProperty(kActiveAnimProp, QVariant::fromValue<QObject*>(anim));

    QPointer<QWidget> safeWidget{widget};
    QPointer<QPropertyAnimation> safeAnim{anim};
    QObject::connect(anim, &QPropertyAnimation::finished, widget,
                     [safeWidget, safeAnim, visible]() {
                         if (safeWidget != nullptr) {
                             const QVariant current{safeWidget->property(kActiveAnimProp)};
                             if (current.value<QObject*>() == safeAnim.data()) {
                                 safeWidget->setProperty(kActiveAnimProp, QVariant{});
                                 if (!visible) {
                                     safeWidget->setVisible(false);
                                 }
                             }
                         }
                         if (safeAnim != nullptr) {
                             safeAnim->deleteLater();
                         }
                     });
    anim->start();
}

void animateTabFade(QWidget* page, int durationMs) {
    if ((page == nullptr) || !motionEnabled() || (durationMs <= 0)) {
        return;
    }
    cancelActiveAnim(page);

    QGraphicsOpacityEffect* effect{ensureOpacityEffect(page)};
    if (effect == nullptr) {
        return;
    }

    auto animOwner{std::make_unique<QPropertyAnimation>(effect, "opacity", page)};
    QPropertyAnimation* anim{animOwner.release()};
    anim->setDuration(durationMs);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->setStartValue(0.72);
    anim->setEndValue(1.0);
    page->setProperty(kActiveAnimProp, QVariant::fromValue<QObject*>(anim));

    QPointer<QWidget> safePage{page};
    QPointer<QPropertyAnimation> safeAnim{anim};
    QObject::connect(anim, &QPropertyAnimation::finished, page, [safePage, safeAnim]() {
        if (safePage != nullptr) {
            const QVariant current{safePage->property(kActiveAnimProp)};
            if (current.value<QObject*>() == safeAnim.data()) {
                safePage->setProperty(kActiveAnimProp, QVariant{});
            }
        }
        if (safeAnim != nullptr) {
            safeAnim->deleteLater();
        }
    });
    anim->start();
}

void showToast(QWidget* parent, const QString& message, int holdMs) {
    if ((parent == nullptr) || message.isEmpty()) {
        return;
    }
    auto toastOwner{std::make_unique<QLabel>(message, parent)};
    QLabel* toast{toastOwner.release()};
    toast->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    toast->setAttribute(Qt::WA_ShowWithoutActivating, true);
    toast->setObjectName(QStringLiteral("tfmToast"));
    toast->setStyleSheet(
        QStringLiteral("QLabel#tfmToast { background-color: rgba(30, 41, 59, 235); "
                       "color: #f8fafc; border: 1px solid #475569; border-radius: 6px; "
                       "padding: %1px %2px; font-weight: 600; }")
            .arg(kToastPadY)
            .arg(kToastPadX));
    toast->adjustSize();
    const int x{parent->width() - toast->width() - kToastMargin};
    const int y{parent->height() - toast->height() - kToastMargin};
    toast->move((x > 0) ? x : 0, (y > 0) ? y : 0);
    toast->raise();

    animateReveal(toast, true, kToastFadeMs);
    QPointer<QLabel> safeToast{toast};
    const int safeHold{(holdMs > 0) ? holdMs : kToastHoldMs};
    QTimer::singleShot(safeHold, toast, [safeToast]() {
        if (safeToast == nullptr) {
            return;
        }
        animateReveal(safeToast.data(), false, kToastFadeMs);
        QTimer::singleShot(kToastFadeMs + 40, safeToast.data(), [safeToast]() {
            if (safeToast != nullptr) {
                safeToast->deleteLater();
            }
        });
    });
}

} // namespace tfm::gui
