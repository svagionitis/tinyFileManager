/// @file EditorDelegates.cpp
/// @brief Implementation of reusable on-demand SpinBoxDelegate and ComboBoxDelegate.
#include "EditorDelegates.h"

#include <memory>
#include <utility>
#include <vector>

#include <QAbstractItemModel>
#include <QComboBox>
#include <QSpinBox>
#include <QWidget>

namespace tfm::gui {

SpinBoxDelegate::SpinBoxDelegate(int minVal, int maxVal, QObject* parent)
    : QStyledItemDelegate{parent},
      minVal_{(minVal <= maxVal) ? minVal : maxVal},
      maxVal_{(minVal <= maxVal) ? maxVal : minVal} {}

QWidget* SpinBoxDelegate::createEditor(QWidget* parent,
                                       const QStyleOptionViewItem&,
                                       const QModelIndex&) const {
    auto owner{std::make_unique<QSpinBox>(parent)};
    QSpinBox* spin{owner.release()};
    spin->setRange(minVal_, maxVal_);
    spin->setFrame(false);
    return spin;
}

void SpinBoxDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
    auto* spin{qobject_cast<QSpinBox*>(editor)};
    if ((spin == nullptr) || !index.isValid()) {
        return;
    }
    bool ok{false};
    int val{index.data(Qt::EditRole).toInt(&ok)};
    if (!ok) {
        val = minVal_;
    }
    if (val < minVal_) {
        val = minVal_;
    } else if (val > maxVal_) {
        val = maxVal_;
    }
    spin->setValue(val);
}

void SpinBoxDelegate::setModelData(QWidget* editor,
                                   QAbstractItemModel* model,
                                   const QModelIndex& index) const {
    auto* spin{qobject_cast<QSpinBox*>(editor)};
    if ((spin == nullptr) || (model == nullptr) || !index.isValid()) {
        return;
    }
    spin->interpretText();
    const int val{spin->value()};
    model->setData(index, val, Qt::EditRole);
    model->setData(index, QString::number(val), Qt::DisplayRole);
}

void SpinBoxDelegate::updateEditorGeometry(QWidget* editor,
                                           const QStyleOptionViewItem& option,
                                           const QModelIndex&) const {
    if (editor != nullptr) {
        editor->setGeometry(option.rect);
    }
}

ComboBoxDelegate::ComboBoxDelegate(std::vector<ComboChoice> choices, QObject* parent)
    : QStyledItemDelegate{parent}, choices_{std::move(choices)} {}

QWidget* ComboBoxDelegate::createEditor(QWidget* parent,
                                        const QStyleOptionViewItem&,
                                        const QModelIndex&) const {
    auto owner{std::make_unique<QComboBox>(parent)};
    QComboBox* combo{owner.release()};
    for (const ComboChoice& c : choices_) {
        combo->addItem(c.label, c.value);
    }
    return combo;
}

void ComboBoxDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const {
    auto* combo{qobject_cast<QComboBox*>(editor)};
    if ((combo == nullptr) || !index.isValid()) {
        return;
    }
    const QVariant target{index.data(Qt::UserRole)};
    const int found{combo->findData(target)};
    if (found >= 0) {
        combo->setCurrentIndex(found);
    } else if (combo->count() > 0) {
        combo->setCurrentIndex(0);
    }
}

void ComboBoxDelegate::setModelData(QWidget* editor,
                                    QAbstractItemModel* model,
                                    const QModelIndex& index) const {
    const auto* combo{qobject_cast<const QComboBox*>(editor)};
    if ((combo == nullptr) || (model == nullptr) || !index.isValid() ||
        (combo->currentIndex() < 0)) {
        return;
    }
    model->setData(index, combo->currentText(), Qt::DisplayRole);
    model->setData(index, combo->currentData(), Qt::UserRole);
}

void ComboBoxDelegate::updateEditorGeometry(QWidget* editor,
                                            const QStyleOptionViewItem& option,
                                            const QModelIndex&) const {
    if (editor != nullptr) {
        editor->setGeometry(option.rect);
    }
}

} // namespace tfm::gui
