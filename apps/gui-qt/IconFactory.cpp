/// @file IconFactory.cpp
/// @brief Implementation of cached HiDPI theme-aware SVG icon loader for tfm-gui.
#include "IconFactory.h"

#include <cstdint>

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QRectF>
#include <QSize>
#include <QString>

#if defined(TFM_HAS_QT_SVG)
#include <QSvgRenderer>
#endif

static void ensureGuiIconResources() {
    Q_INIT_RESOURCE(resources);
}

namespace tfm::gui {
namespace {

[[nodiscard]] bool isMultiColorIcon(IconId id) noexcept {
    return (id == IconId::AppGui) ||
           (id == IconId::PlaceholderPoster) ||
           (id == IconId::PlaceholderFanart) ||
           (id == IconId::PlaceholderActor);
}

[[nodiscard]] QColor toneColor(bool darkTheme, IconTone tone) noexcept {
    if (tone == IconTone::Active) {
        return QColor{0x38, 0xBD, 0xF8};
    }
    if (tone == IconTone::Muted) {
        return darkTheme ? QColor{0x94, 0xA3, 0xB8} : QColor{0x64, 0x74, 0x8B};
    }
    return darkTheme ? QColor{0xE2, 0xE8, 0xF0} : QColor{0x1E, 0x29, 0x3B};
}

[[nodiscard]] QPixmap renderSvgPixmap(const QString& path,
                                      int logicalPx,
                                      bool tint,
                                      const QColor& color) {
#if defined(TFM_HAS_QT_SVG)
    QSvgRenderer renderer{path};
    if (!renderer.isValid()) {
        return QPixmap{};
    }
    constexpr int kScale{2};
    QPixmap pm{logicalPx * kScale, logicalPx * kScale};
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(static_cast<qreal>(kScale));
    {
        QPainter painter{&pm};
        painter.setRenderHint(QPainter::Antialiasing, true);
        renderer.render(&painter, QRectF{0.0, 0.0,
                                         static_cast<qreal>(logicalPx),
                                         static_cast<qreal>(logicalPx)});
        if (tint) {
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(QRectF{0.0, 0.0,
                                    static_cast<qreal>(logicalPx),
                                    static_cast<qreal>(logicalPx)},
                             color);
        }
    }
    return pm;
#else
    static_cast<void>(path);
    static_cast<void>(logicalPx);
    static_cast<void>(tint);
    static_cast<void>(color);
    return QPixmap{};
#endif
}

} // namespace

QString iconResourcePath(IconId id) {
    switch (id) {
        case IconId::AppGui:
            return QStringLiteral(":/icons/tfm-gui.svg");
        case IconId::Folder:
            return QStringLiteral(":/icons/folder.svg");
        case IconId::Film:
            return QStringLiteral(":/icons/film.svg");
        case IconId::Tv:
            return QStringLiteral(":/icons/tv.svg");
        case IconId::Music:
            return QStringLiteral(":/icons/music.svg");
        case IconId::Sync:
            return QStringLiteral(":/icons/sync.svg");
        case IconId::Duplicates:
            return QStringLiteral(":/icons/duplicates.svg");
        case IconId::Storage:
            return QStringLiteral(":/icons/storage.svg");
        case IconId::Search:
            return QStringLiteral(":/icons/search.svg");
        case IconId::Image:
            return QStringLiteral(":/icons/image.svg");
        case IconId::Subtitles:
            return QStringLiteral(":/icons/subtitles.svg");
        case IconId::Rename:
            return QStringLiteral(":/icons/rename.svg");
        case IconId::Code:
            return QStringLiteral(":/icons/code.svg");
        case IconId::Sliders:
            return QStringLiteral(":/icons/sliders.svg");
        case IconId::Export:
            return QStringLiteral(":/icons/export.svg");
        case IconId::Wrench:
            return QStringLiteral(":/icons/wrench.svg");
        case IconId::Eye:
            return QStringLiteral(":/icons/status-eye.svg");
        case IconId::Lock:
            return QStringLiteral(":/icons/status-lock.svg");
        case IconId::Alert:
            return QStringLiteral(":/icons/status-alert.svg");
        case IconId::PlaceholderPoster:
            return QStringLiteral(":/icons/placeholder-poster.svg");
        case IconId::PlaceholderFanart:
            return QStringLiteral(":/icons/placeholder-fanart.svg");
        case IconId::PlaceholderActor:
            return QStringLiteral(":/icons/placeholder-actor.svg");
    }
    return QStringLiteral(":/icons/tfm-gui.svg");
}

QIcon loadIcon(IconId id, bool darkTheme, IconTone tone) {
    ensureGuiIconResources();
    static QHash<std::uint32_t, QIcon> cache{};
    const std::uint32_t key{(static_cast<std::uint32_t>(id) << 4U) |
                            (darkTheme ? 8U : 0U) |
                            static_cast<std::uint32_t>(tone)};
    const auto it{cache.constFind(key)};
    if (it != cache.constEnd()) {
        return it.value();
    }

    const QString path{iconResourcePath(id)};
    const bool multiColor{isMultiColorIcon(id)};
    const int px{(id == IconId::AppGui) ? 64 : 20};
    const QPixmap basePm{renderSvgPixmap(path, px, !multiColor, toneColor(darkTheme, tone))};

    QIcon icon{};
    if (!basePm.isNull()) {
        icon.addPixmap(basePm, QIcon::Normal, QIcon::Off);
        if (!multiColor && (tone == IconTone::Normal)) {
            const QPixmap activePm{
                renderSvgPixmap(path, px, true, toneColor(darkTheme, IconTone::Active))};
            if (!activePm.isNull()) {
                icon.addPixmap(activePm, QIcon::Selected, QIcon::Off);
                icon.addPixmap(activePm, QIcon::Active, QIcon::Off);
            }
        }
    } else {
        icon = QIcon{path};
    }

    cache.insert(key, icon);
    return icon;
}

} // namespace tfm::gui
