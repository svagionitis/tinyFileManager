/// @file BadgeDelegate.h
/// @brief Qt6 QStyledItemDelegate painting rounded badges, status dots, and poster cards.
#pragma once

#include <cstdint>

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QModelIndex>
#include <QObject>
#include <QSize>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>

class QPainter;

namespace tfm::gui {

/// @enum DelegateMode
/// @brief Selects which visual representation BadgeDelegate paints.
enum class DelegateMode : std::uint8_t {
    Badges = 0U,
    StatusDot,
    PosterCard
};

/// @class BadgeDelegate
/// @brief QPainter-only delegate for stream badge pills, status dots, and rounded poster cards.
class BadgeDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    /// @brief Construct a BadgeDelegate in Badges mode bound to a badge list role.
    /// @param[in] badgesRole Model data role returning QStringList of badge labels.
    /// @param[in] parent Optional Qt parent object.
    explicit BadgeDelegate(int badgesRole = Qt::UserRole + 1, QObject* parent = nullptr);

    /// @brief Construct a BadgeDelegate with an explicit paint mode and model role.
    /// @param[in] mode Visual representation to paint.
    /// @param[in] dataRole Model data role supplying QStringList, QString, or QPixmap.
    /// @param[in] parent Optional Qt parent object.
    explicit BadgeDelegate(DelegateMode mode, int dataRole, QObject* parent = nullptr);

    /// @brief Return the active painting mode.
    /// @return Configured DelegateMode value.
    [[nodiscard]] DelegateMode mode() const noexcept { return mode_; }

    /// @copydoc QStyledItemDelegate::paint
    void paint(QPainter* painter,
               const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::sizeHint
    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const override;

private:
    struct StyleCache final {
        bool valid{false};
        QFont baseFont{};
        QFont badgeFont{};
        QFontMetrics baseMetrics{QFont{}};
        QFontMetrics badgeMetrics{QFont{}};
        int pillHeight{16};
        QColor colorResolution{37, 99, 235};
        QColor colorDynamicRange{180, 83, 9};
        QColor colorVideoCodec{15, 118, 110};
        QColor colorAudio{126, 34, 206};
        QColor colorDefault{71, 85, 105};
        QColor colorPillText{248, 250, 252};
        QColor dotPositive{34, 197, 94};
        QColor dotActive{59, 130, 246};
        QColor dotNeutral{100, 116, 139};
    };

    void syncStyleCache(const QFont& baseFont) const;
    void paintHoverBg(QPainter* painter, const QStyleOptionViewItem& option) const;
    void paintBadges(QPainter* painter,
                     const QStyleOptionViewItem& option,
                     const QModelIndex& index) const;
    void paintStatusDot(QPainter* painter,
                        const QStyleOptionViewItem& option,
                        const QModelIndex& index) const;
    void paintPosterCard(QPainter* painter,
                         const QStyleOptionViewItem& option,
                         const QModelIndex& index) const;
    [[nodiscard]] QColor pillColorFor(const QString& label) const noexcept;
    [[nodiscard]] QColor dotColorFor(const QString& label) const noexcept;

    DelegateMode mode_{DelegateMode::Badges};
    int dataRole_{Qt::UserRole + 1};
    mutable StyleCache cache_{};
};

} // namespace tfm::gui
