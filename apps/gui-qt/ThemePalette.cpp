/// @file ThemePalette.cpp
/// @brief Implementation of Fusion base style, dark QPalette, and lean QSS loader.
#include "ThemePalette.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QIODevice>
#include <QString>
#include <QStyle>
#include <QStyleFactory>

static void initThemeResources() {
    Q_INIT_RESOURCE(resources);
}

namespace tfm::gui {

QFont tabularFont() {
    QFont font{QFontDatabase::systemFont(QFontDatabase::FixedFont)};
    font.setStyleHint(QFont::Monospace);
    font.setFixedPitch(true);
    font.setPixelSize(11);
    return font;
}

QPalette makeDarkPalette() {
    QPalette pal{};

    const QColor window{QStringLiteral("#1a1c1e")};
    const QColor base{QStringLiteral("#202327")};
    const QColor altBase{QStringLiteral("#24282d")};
    const QColor button{QStringLiteral("#262a2f")};
    const QColor dark{QStringLiteral("#141618")};
    const QColor mid{QStringLiteral("#2d3136")};
    const QColor text{QStringLiteral("#e2e4e7")};
    const QColor brightText{QStringLiteral("#ffffff")};
    const QColor disabledText{QStringLiteral("#6b7280")};
    const QColor placeholder{QStringLiteral("#7c8590")};
    const QColor highlight{QStringLiteral("#2b5b84")};
    const QColor link{QStringLiteral("#4da3ff")};

    pal.setColor(QPalette::Window, window);
    pal.setColor(QPalette::WindowText, text);
    pal.setColor(QPalette::Base, base);
    pal.setColor(QPalette::AlternateBase, altBase);
    pal.setColor(QPalette::ToolTipBase, button);
    pal.setColor(QPalette::ToolTipText, text);
    pal.setColor(QPalette::Text, text);
    pal.setColor(QPalette::Button, button);
    pal.setColor(QPalette::ButtonText, text);
    pal.setColor(QPalette::BrightText, brightText);
    pal.setColor(QPalette::Highlight, highlight);
    pal.setColor(QPalette::HighlightedText, brightText);
    pal.setColor(QPalette::Link, link);
    pal.setColor(QPalette::Mid, mid);
    pal.setColor(QPalette::Dark, dark);
    pal.setColor(QPalette::PlaceholderText, placeholder);

    pal.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::Text, disabledText);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    return pal;
}

bool applyDarkTheme(QApplication& app) {
    initThemeResources();

    if (QStyle* const fusion{QStyleFactory::create(QStringLiteral("Fusion"))};
        fusion != nullptr) {
        app.setStyle(fusion);
    }

    QFont font{app.font()};
    font.setPixelSize(12);
    app.setFont(font);
    app.setPalette(makeDarkPalette());

    QFile qss{QStringLiteral(":/themes/ThemeDark.qss")};
    if (!qss.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    app.setStyleSheet(QString::fromUtf8(qss.readAll()));
    return true;
}

void enableSmoothScroll(QAbstractItemView* view) {
    if (view == nullptr) {
        return;
    }
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
}

} // namespace tfm::gui
