/// @file IconFactory.cpp
/// @brief Implementation of cached HiDPI theme-aware SVG icon loader for tfm-gui.
#include "IconFactory.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QRectF>

#if defined(TFM_HAS_QT_SVG)
#include <QSvgRenderer>
#endif

static void ensureGuiIconResources() {
    Q_INIT_RESOURCE(resources);
}

namespace tfm::gui {
namespace {

constexpr int kMinLogicalPx{1};
constexpr int kMaxLogicalPx{1024};
constexpr qreal kMinDpr{1.0};
constexpr qreal kMaxDpr{4.0};

struct IconCacheKey final {
    std::uint8_t id{0U};
    std::int32_t logicalPx{20};
    std::int32_t dprHundred{100};
    std::uint32_t colorRgba{0U};

    [[nodiscard]] bool operator==(const IconCacheKey& other) const noexcept {
        return (id == other.id) &&
               (logicalPx == other.logicalPx) &&
               (dprHundred == other.dprHundred) &&
               (colorRgba == other.colorRgba);
    }
};

[[nodiscard]] std::size_t qHash(const IconCacheKey& key, std::size_t seed = 0U) noexcept {
    std::size_t h{seed ^ static_cast<std::size_t>(key.id)};
    h = (h * 131U) ^ static_cast<std::size_t>(key.logicalPx);
    h = (h * 131U) ^ static_cast<std::size_t>(key.dprHundred);
    h = (h * 131U) ^ static_cast<std::size_t>(key.colorRgba);
    return h;
}

[[nodiscard]] QHash<IconCacheKey, QPixmap>& pixmapCache() {
    static QHash<IconCacheKey, QPixmap> cache{};
    return cache;
}

[[nodiscard]] QHash<IconCacheKey, QIcon>& iconCache() {
    static QHash<IconCacheKey, QIcon> cache{};
    return cache;
}

[[nodiscard]] int clampLogicalPx(int logicalPx) noexcept {
    if (logicalPx < kMinLogicalPx) {
        return kMinLogicalPx;
    }
    if (logicalPx > kMaxLogicalPx) {
        return kMaxLogicalPx;
    }
    return logicalPx;
}

[[nodiscard]] qreal clampDpr(qreal dpr) noexcept {
    if (!std::isfinite(dpr) || (dpr < kMinDpr)) {
        return kMinDpr;
    }
    if (dpr > kMaxDpr) {
        return kMaxDpr;
    }
    return dpr;
}

[[nodiscard]] std::int32_t quantizeDpr(qreal dpr) noexcept {
    return static_cast<std::int32_t>(std::lround(clampDpr(dpr) * 100.0));
}

[[nodiscard]] qreal defaultDpr() noexcept {
    if (qGuiApp != nullptr) {
        return clampDpr(qGuiApp->devicePixelRatio());
    }
    return kMinDpr;
}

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
                                      qreal dpr,
                                      bool tint,
                                      const QColor& color) {
#if defined(TFM_HAS_QT_SVG)
    QSvgRenderer renderer{path};
    if (!renderer.isValid()) {
        return QPixmap{};
    }
    const int safePx{clampLogicalPx(logicalPx)};
    const qreal safeDpr{clampDpr(dpr)};
    const int physPx{static_cast<int>(std::lround(static_cast<double>(safePx) * safeDpr))};
    QPixmap pm{physPx, physPx};
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(safeDpr);
    {
        QPainter painter{&pm};
        painter.setRenderHint(QPainter::Antialiasing, true);
        renderer.render(&painter, QRectF{0.0, 0.0,
                                         static_cast<qreal>(safePx),
                                         static_cast<qreal>(safePx)});
        if (tint) {
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(QRectF{0.0, 0.0,
                                    static_cast<qreal>(safePx),
                                    static_cast<qreal>(safePx)},
                             color);
        }
    }
    return pm;
#else
    static_cast<void>(path);
    static_cast<void>(logicalPx);
    static_cast<void>(dpr);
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
        case IconId::Database:
            return QStringLiteral(":/icons/database.svg");
        case IconId::ScanRefresh:
            return QStringLiteral(":/icons/scan-refresh.svg");
        case IconId::CloudSync:
            return QStringLiteral(":/icons/cloud-sync.svg");
        case IconId::Terminal:
            return QStringLiteral(":/icons/terminal.svg");
        case IconId::Cast:
            return QStringLiteral(":/icons/cast.svg");
        case IconId::Server:
            return QStringLiteral(":/icons/server.svg");
        case IconId::Filter:
            return QStringLiteral(":/icons/filter.svg");
        case IconId::Edit:
            return QStringLiteral(":/icons/edit.svg");
        case IconId::BulkEdit:
            return QStringLiteral(":/icons/bulk-edit.svg");
        case IconId::Probe:
            return QStringLiteral(":/icons/probe.svg");
        case IconId::AspectRatio:
            return QStringLiteral(":/icons/aspect-ratio.svg");
        case IconId::Camera:
            return QStringLiteral(":/icons/camera.svg");
    }
    return QStringLiteral(":/icons/tfm-gui.svg");
}

QPixmap loadIconPixmap(IconId id, int logicalPx, qreal dpr, const QColor& color) {
    ensureGuiIconResources();
    const int safePx{clampLogicalPx(logicalPx)};
    const qreal safeDpr{clampDpr(dpr)};
    const bool multiColor{isMultiColorIcon(id)};
    const bool shouldTint{!multiColor && color.isValid()};
    const std::uint32_t rgba{shouldTint ? static_cast<std::uint32_t>(color.rgba()) : 0U};

    const IconCacheKey key{static_cast<std::uint8_t>(id), safePx, quantizeDpr(safeDpr), rgba};
    auto& cache{pixmapCache()};
    const auto it{cache.constFind(key)};
    if (it != cache.constEnd()) {
        return it.value();
    }

    if (iconCacheSize() >= kMaxIconCacheEntries) {
        clearIconCache();
    }
    const QPixmap pm{renderSvgPixmap(iconResourcePath(id), safePx, safeDpr, shouldTint, color)};
    cache.insert(key, pm);
    return pm;
}

QIcon loadIconForDpr(IconId id, int logicalPx, qreal dpr, bool darkTheme, IconTone tone) {
    ensureGuiIconResources();
    const int safePx{clampLogicalPx(logicalPx)};
    const qreal safeDpr{clampDpr(dpr)};
    const bool multiColor{isMultiColorIcon(id)};
    const QColor baseColor{multiColor ? QColor{} : toneColor(darkTheme, tone)};
    const std::uint32_t rgba{multiColor ? 0U : static_cast<std::uint32_t>(baseColor.rgba())};

    const IconCacheKey key{static_cast<std::uint8_t>(id), safePx, quantizeDpr(safeDpr), rgba};
    auto& cache{iconCache()};
    const auto it{cache.constFind(key)};
    if (it != cache.constEnd()) {
        return it.value();
    }

    const QPixmap basePm{loadIconPixmap(id, safePx, safeDpr, baseColor)};
    QIcon icon{};
    if (!basePm.isNull()) {
        icon.addPixmap(basePm, QIcon::Normal, QIcon::Off);
        if (!multiColor && (tone == IconTone::Normal)) {
            const QPixmap activePm{
                loadIconPixmap(id, safePx, safeDpr, toneColor(darkTheme, IconTone::Active))};
            if (!activePm.isNull()) {
                icon.addPixmap(activePm, QIcon::Selected, QIcon::Off);
                icon.addPixmap(activePm, QIcon::Active, QIcon::Off);
            }
        }
    } else {
        icon = QIcon{iconResourcePath(id)};
    }

    if (iconCacheSize() >= kMaxIconCacheEntries) {
        clearIconCache();
    }
    cache.insert(key, icon);
    return icon;
}

QIcon loadIcon(IconId id, bool darkTheme, IconTone tone) {
    const int px{(id == IconId::AppGui) ? 64 : 20};
    return loadIconForDpr(id, px, defaultDpr(), darkTheme, tone);
}

void clearIconCache() {
    pixmapCache().clear();
    iconCache().clear();
}

std::size_t iconCacheSize() noexcept {
    return static_cast<std::size_t>(pixmapCache().size()) +
           static_cast<std::size_t>(iconCache().size());
}

} // namespace tfm::gui
