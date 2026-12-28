/// @file EditorDelegates.h
/// @brief Reusable on-demand QStyledItemDelegate editors replacing persistent setCellWidget() calls.
#pragma once

#include <vector>

#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QVariant>

class QAbstractItemModel;
class QWidget;

namespace tfm::gui {

/// @struct ComboChoice
/// @brief Display label and model UserRole payload for a ComboBoxDelegate option.
struct ComboChoice final {
    QString label{};
    QVariant value{};
};

/// @class SpinBoxDelegate
/// @brief Spawns a bounded QSpinBox only while editing a table cell.
class SpinBoxDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    /// @brief Construct a SpinBoxDelegate with inclusive integer bounds.
    /// @param[in] minVal Minimum allowed integer value.
    /// @param[in] maxVal Maximum allowed integer value.
    /// @param[in] parent Optional Qt parent object.
    explicit SpinBoxDelegate(int minVal, int maxVal, QObject* parent = nullptr);

    /// @copydoc QStyledItemDelegate::createEditor
    [[nodiscard]] QWidget* createEditor(QWidget* parent,
                                        const QStyleOptionViewItem& option,
                                        const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::setEditorData
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::setModelData
    void setModelData(QWidget* editor,
                      QAbstractItemModel* model,
                      const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::updateEditorGeometry
    void updateEditorGeometry(QWidget* editor,
                              const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override;

private:
    int minVal_{0};
    int maxVal_{100};
};

/// @class ComboBoxDelegate
/// @brief Spawns a QComboBox only while editing a cell, storing label in DisplayRole and payload in UserRole.
class ComboBoxDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    /// @brief Construct a ComboBoxDelegate with an ordered list of choices.
    /// @param[in] choices Label/value pairs shown in the dropdown editor.
    /// @param[in] parent Optional Qt parent object.
    explicit ComboBoxDelegate(std::vector<ComboChoice> choices, QObject* parent = nullptr);

    /// @copydoc QStyledItemDelegate::createEditor
    [[nodiscard]] QWidget* createEditor(QWidget* parent,
                                        const QStyleOptionViewItem& option,
                                        const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::setEditorData
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::setModelData
    void setModelData(QWidget* editor,
                      QAbstractItemModel* model,
                      const QModelIndex& index) const override;

    /// @copydoc QStyledItemDelegate::updateEditorGeometry
    void updateEditorGeometry(QWidget* editor,
                              const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override;

private:
    std::vector<ComboChoice> choices_{};
};

} // namespace tfm::gui
