/// @file BadgeDelegate.cpp
/// @brief Implementation of rounded color-coded media badge pill delegate for Qt6 views.
#include "BadgeDelegate.h"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QStyle>

namespace tfm::gui {

namespace {

[[nodiscard]] QColor pillColorFor(const QString& label) {
    if (label == QStringLiteral("4K") || label == QStringLiteral("8K") ||
        label == QStringLiteral("1080p") || label == QStringLiteral("1440p")) {
        return QColor{37, 99, 235}; // Resolution blue
    }
    if (label == QStringLiteral("DV") || label == QStringLiteral("HDR10+") ||
        label == QStringLiteral("HDR10") || label == QStringLiteral("HLG") ||
        label.endsWith(QStringLiteral("-bit"))) {
        return QColor{180, 83, 9}; // Dynamic range amber
    }
    if (label == QStringLiteral("HEVC") || label == QStringLiteral("AV1") ||
        label == QStringLiteral("AVC") || label == QStringLiteral("VP9")) {
        return QColor{15, 118, 110}; // Video codec teal
    }
    if (label == QStringLiteral("Atmos") || label == QStringLiteral("TrueHD") ||
        label == QStringLiteral("DTS-HD") || label == QStringLiteral("EAC3") ||
        label == QStringLiteral("7.1") || label == QStringLiteral("5.1")) {
        return QColor{126, 34, 206}; // Audio purple
    }
    return QColor{71, 85, 105}; // Languages / subtitles slate
}

} // namespace

BadgeDelegate::BadgeDelegate(int badgesRole, QObject* parent)
    : QStyledItemDelegate{parent}, badgesRole_{badgesRole} {}

void BadgeDelegate::paint(QPainter* painter,
                          const QStyleOptionViewItem& option,
                          const QModelIndex& index) const {
    if (painter == nullptr) {
        return;
    }
    const QStringList badges{index.data(badgesRole_).toStringList()};
    if (badges.isEmpty()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }

    painter->save();
    if ((option.state & QStyle::State_Selected) != 0) {
        painter->fillRect(option.rect, option.palette.highlight());
    }
    painter->setRenderHint(QPainter::Antialiasing, true);

    QFont badgeFont{option.font};
    badgeFont.setBold(true);
    if (badgeFont.pointSize() > 1) {
        badgeFont.setPointSize(badgeFont.pointSize() - 1);
    }
    painter->setFont(badgeFont);
    const QFontMetrics fm{badgeFont};

    constexpr int kPadX{6};
    constexpr int kGap{4};
    const int pillH{fm.height() + 4};
    const int y{option.rect.y() + ((option.rect.height() - pillH) / 2)};
    int x{option.rect.x() + 4};

    for (const QString& label : badges) {
        const int pillW{fm.horizontalAdvance(label) + (2 * kPadX)};
        if (x + pillW > option.rect.right()) {
            break;
        }
        const QRect pillRect{x, y, pillW, pillH};
        painter->setPen(Qt::NoPen);
        painter->setBrush(pillColorFor(label));
        painter->drawRoundedRect(pillRect, 4.0, 4.0);
        painter->setPen(QColor{248, 250, 252});
        painter->drawText(pillRect, Qt::AlignCenter, label);
        x += pillW + kGap;
    }
    painter->restore();
}

QSize BadgeDelegate::sizeHint(const QStyleOptionViewItem& option,
                              const QModelIndex& index) const {
    const QStringList badges{index.data(badgesRole_).toStringList()};
    if (badges.isEmpty()) {
        return QStyledItemDelegate::sizeHint(option, index);
    }
    const QFontMetrics fm{option.font};
    int totalW{8};
    for (const QString& label : badges) {
        totalW += fm.horizontalAdvance(label) + 16;
    }
    return QSize{totalW, fm.height() + 10};
}

} // namespace tfm::gui
