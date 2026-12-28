/// @file BadgeDelegate.cpp
/// @brief Implementation of precomputed badges, status dots, and poster card delegate.
#include "BadgeDelegate.h"

#include <QBrush>
#include <QIcon>
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QStyle>
#include <QVariant>

#include "IconFactory.h"
#include "ThemePalette.h"

namespace tfm::gui {

namespace {

constexpr int kBadgePadX{6};
constexpr int kBadgeGap{4};
constexpr int kBadgeStartX{4};
constexpr int kDotPadX{8};
constexpr int kDotTextGap{6};
constexpr int kCardPad{4};
constexpr int kCardWidth{108};
constexpr int kCardHeight{156};

[[nodiscard]] bool isResolutionBadge(const QString& label) noexcept {
    return label == QStringLiteral("4K") || label == QStringLiteral("8K") ||
           label == QStringLiteral("1080p") || label == QStringLiteral("1440p");
}

[[nodiscard]] bool isDynamicRangeBadge(const QString& label) noexcept {
    return label == QStringLiteral("DV") || label == QStringLiteral("HDR10+") ||
           label == QStringLiteral("HDR10") || label == QStringLiteral("HLG") ||
           label.endsWith(QStringLiteral("-bit"));
}

[[nodiscard]] bool isVideoCodecBadge(const QString& label) noexcept {
    return label == QStringLiteral("HEVC") || label == QStringLiteral("AV1") ||
           label == QStringLiteral("AVC") || label == QStringLiteral("VP9");
}

[[nodiscard]] bool isAudioBadge(const QString& label) noexcept {
    return label == QStringLiteral("Atmos") || label == QStringLiteral("TrueHD") ||
           label == QStringLiteral("DTS-HD") || label == QStringLiteral("EAC3") ||
           label == QStringLiteral("7.1") || label == QStringLiteral("5.1");
}

} // namespace

BadgeDelegate::BadgeDelegate(int badgesRole, QObject* parent)
    : QStyledItemDelegate{parent}, mode_{DelegateMode::Badges}, dataRole_{badgesRole} {}

BadgeDelegate::BadgeDelegate(DelegateMode mode, int dataRole, QObject* parent)
    : QStyledItemDelegate{parent}, mode_{mode}, dataRole_{dataRole} {}

void BadgeDelegate::syncStyleCache(const QFont& baseFont) const {
    if (cache_.valid && (cache_.baseFont == baseFont)) {
        return;
    }
    cache_.baseFont = baseFont;
    cache_.badgeFont = baseFont;
    cache_.badgeFont.setBold(true);
    if (cache_.badgeFont.pixelSize() > 1) {
        cache_.badgeFont.setPixelSize(cache_.badgeFont.pixelSize() - 1);
    } else if (cache_.badgeFont.pointSize() > 1) {
        cache_.badgeFont.setPointSize(cache_.badgeFont.pointSize() - 1);
    }
    cache_.baseMetrics = QFontMetrics{cache_.baseFont};
    cache_.badgeMetrics = QFontMetrics{cache_.badgeFont};
    cache_.pillHeight = cache_.badgeMetrics.height() + 4;
    cache_.valid = true;
}

QColor BadgeDelegate::pillColorFor(const QString& label) const noexcept {
    if (isResolutionBadge(label)) {
        return cache_.colorResolution;
    }
    if (isDynamicRangeBadge(label)) {
        return cache_.colorDynamicRange;
    }
    if (isVideoCodecBadge(label)) {
        return cache_.colorVideoCodec;
    }
    if (isAudioBadge(label)) {
        return cache_.colorAudio;
    }
    return cache_.colorDefault;
}

QColor BadgeDelegate::dotColorFor(const QString& label) const noexcept {
    if (label.compare(QStringLiteral("Yes"), Qt::CaseInsensitive) == 0 ||
        label.compare(QStringLiteral("Ended"), Qt::CaseInsensitive) == 0 ||
        label.compare(QStringLiteral("Completed"), Qt::CaseInsensitive) == 0) {
        return cache_.dotPositive;
    }
    if (label.compare(QStringLiteral("Continuing"), Qt::CaseInsensitive) == 0 ||
        label.compare(QStringLiteral("Running"), Qt::CaseInsensitive) == 0) {
        return cache_.dotActive;
    }
    return cache_.dotNeutral;
}

void BadgeDelegate::paintHoverBg(QPainter* painter, const QStyleOptionViewItem& option) const {
    if ((option.state & QStyle::State_Selected) != 0) {
        painter->fillRect(option.rect, option.palette.highlight());
        return;
    }
    if ((option.state & QStyle::State_MouseOver) != 0) {
        QColor hover{option.palette.highlight().color()};
        hover.setAlpha(kRowHoverAlpha);
        painter->fillRect(option.rect, hover);
    }
}

void BadgeDelegate::paint(QPainter* painter,
                          const QStyleOptionViewItem& option,
                          const QModelIndex& index) const {
    if (painter == nullptr) {
        return;
    }
    if (!index.isValid()) {
        return;
    }
    syncStyleCache(option.font);

    switch (mode_) {
        case DelegateMode::Badges:
            paintBadges(painter, option, index);
            return;
        case DelegateMode::StatusDot:
            paintStatusDot(painter, option, index);
            return;
        case DelegateMode::PosterCard:
            paintPosterCard(painter, option, index);
            return;
    }
}

void BadgeDelegate::paintBadges(QPainter* painter,
                                const QStyleOptionViewItem& option,
                                const QModelIndex& index) const {
    const QStringList badges{index.data(dataRole_).toStringList()};
    if (badges.isEmpty()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    painter->save();
    paintHoverBg(painter, option);
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setFont(cache_.badgeFont);

    const int y{option.rect.y() + ((option.rect.height() - cache_.pillHeight) / 2)};
    int x{option.rect.x() + kBadgeStartX};

    for (const QString& label : badges) {
        if (label.isEmpty()) {
            continue;
        }
        const int pillW{cache_.badgeMetrics.horizontalAdvance(label) + (2 * kBadgePadX)};
        if (x + pillW > option.rect.right()) {
            break;
        }
        const QRect pillRect{x, y, pillW, cache_.pillHeight};
        painter->setPen(Qt::NoPen);
        painter->setBrush(pillColorFor(label));
        painter->drawRoundedRect(pillRect, kBadgeRadius, kBadgeRadius);
        painter->setPen(cache_.colorPillText);
        painter->drawText(pillRect, Qt::AlignCenter, label);
        x += pillW + kBadgeGap;
    }
    painter->restore();
}

void BadgeDelegate::paintStatusDot(QPainter* painter,
                                   const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const {
    const QString label{index.data(dataRole_).toString()};
    painter->save();
    paintHoverBg(painter, option);
    painter->setRenderHint(QPainter::Antialiasing, true);

    const int dotY{option.rect.y() + ((option.rect.height() - kStatusDotSize) / 2)};
    const QRectF dotRect{static_cast<double>(option.rect.x() + kDotPadX),
                         static_cast<double>(dotY),
                         static_cast<double>(kStatusDotSize),
                         static_cast<double>(kStatusDotSize)};
    painter->setPen(Qt::NoPen);
    painter->setBrush(dotColorFor(label));
    painter->drawEllipse(dotRect);

    const int textX{option.rect.x() + kDotPadX + kStatusDotSize + kDotTextGap};
    const int textW{option.rect.right() - textX + 1};
    if (textW > 0) {
        const QColor textColor{((option.state & QStyle::State_Selected) != 0)
                                   ? option.palette.highlightedText().color()
                                   : option.palette.text().color()};
        painter->setFont(cache_.baseFont);
        painter->setPen(textColor);
        const QRect textRect{textX, option.rect.y(), textW, option.rect.height()};
        painter->drawText(textRect,
                          Qt::AlignVCenter | Qt::AlignLeft,
                          cache_.baseMetrics.elidedText(label, Qt::ElideRight, textW));
    }
    painter->restore();
}

void BadgeDelegate::paintPosterCard(QPainter* painter,
                                    const QStyleOptionViewItem& option,
                                    const QModelIndex& index) const {
    painter->save();
    paintHoverBg(painter, option);
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRect cardRect{option.rect.adjusted(kCardPad, kCardPad, -kCardPad, -kCardPad)};
    if (cardRect.width() <= 0 || cardRect.height() <= 0) {
        painter->restore();
        return;
    }

    QPainterPath clipPath{};
    clipPath.addRoundedRect(QRectF{cardRect}, kCardRadius, kCardRadius);
    painter->save();
    painter->setClipPath(clipPath);

    const QVariant raw{index.data(dataRole_)};
    QPixmap pixmap{raw.canConvert<QPixmap>() ? raw.value<QPixmap>() : QPixmap{}};
    if (pixmap.isNull()) {
        const qreal dpr{painter->device() != nullptr ? painter->device()->devicePixelRatioF() : 1.0};
        const QSize targetSize{static_cast<int>(static_cast<qreal>(cardRect.width()) * dpr),
                               static_cast<int>(static_cast<qreal>(cardRect.height()) * dpr)};
        const QIcon fallback{loadIcon(IconId::PlaceholderPoster)};
        pixmap = fallback.pixmap(targetSize);
        pixmap.setDevicePixelRatio(dpr);
    }

    if (!pixmap.isNull()) {
        const QSize scaledSize{cardRect.size()};
        const QSize logical{pixmap.deviceIndependentSize().toSize()};
        if (logical.isValid() && !logical.isEmpty()) {
            const qreal sx{static_cast<qreal>(scaledSize.width()) / static_cast<qreal>(logical.width())};
            const qreal sy{static_cast<qreal>(scaledSize.height()) / static_cast<qreal>(logical.height())};
            const qreal scale{(sx > sy) ? sx : sy};
            const qreal drawW{static_cast<qreal>(logical.width()) * scale};
            const qreal drawH{static_cast<qreal>(logical.height()) * scale};
            const qreal drawX{static_cast<qreal>(cardRect.x()) + ((static_cast<qreal>(cardRect.width()) - drawW) / 2.0)};
            const qreal drawY{static_cast<qreal>(cardRect.y()) + ((static_cast<qreal>(cardRect.height()) - drawH) / 2.0)};
            painter->drawPixmap(QRectF{drawX, drawY, drawW, drawH}, pixmap, QRectF{pixmap.rect()});
        }
    }
    painter->restore();

    const QColor borderColor{((option.state & QStyle::State_Selected) != 0)
                                 ? option.palette.highlight().color()
                                 : option.palette.mid().color()};
    painter->setPen(QPen{borderColor, 1.0});
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(QRectF{cardRect}.adjusted(0.5, 0.5, -0.5, -0.5),
                             kCardRadius,
                             kCardRadius);
    painter->restore();
}

QSize BadgeDelegate::sizeHint(const QStyleOptionViewItem& option,
                              const QModelIndex& index) const {
    if (!index.isValid()) {
        return QSize{0, 0};
    }
    syncStyleCache(option.font);

    if (mode_ == DelegateMode::PosterCard) {
        return QSize{kCardWidth, kCardHeight};
    }
    if (mode_ == DelegateMode::StatusDot) {
        const QString label{index.data(dataRole_).toString()};
        const int w{(2 * kDotPadX) + kStatusDotSize + kDotTextGap +
                    cache_.baseMetrics.horizontalAdvance(label)};
        return QSize{w, cache_.baseMetrics.height() + 8};
    }

    const QStringList badges{index.data(dataRole_).toStringList()};
    if (badges.isEmpty()) {
        return QStyledItemDelegate::sizeHint(option, index);
    }
    int totalW{2 * kBadgeStartX};
    for (const QString& label : badges) {
        if (!label.isEmpty()) {
            totalW += cache_.badgeMetrics.horizontalAdvance(label) + (2 * kBadgePadX) + kBadgeGap;
        }
    }
    return QSize{totalW, cache_.pillHeight + 6};
}

} // namespace tfm::gui
