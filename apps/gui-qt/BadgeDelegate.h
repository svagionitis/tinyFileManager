/// @file BadgeDelegate.h
/// @brief Qt6 QStyledItemDelegate painting rounded color-coded media stream badge pills.
#pragma once

#include <QModelIndex>
#include <QObject>
#include <QSize>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>

class QPainter;

namespace tfm::gui {

/// @class BadgeDelegate
/// @brief Paints media stream badge pills from a model's kBadgesRole (QStringList).
class BadgeDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    /// @brief Construct a BadgeDelegate bound to a badge list role.
    /// @param[in] badgesRole Model data role returning QStringList of badge labels.
    /// @param[in] parent Optional Qt parent object.
    explicit BadgeDelegate(int badgesRole = Qt::UserRole + 1, QObject* parent = nullptr);

    /// @copydoc QStyledItemDelegate::paint
    void paint(QPainter* painter,
               const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::sizeHint
    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const override;

private:
    int badgesRole_{Qt::UserRole + 1};
};

} // namespace tfm::gui
