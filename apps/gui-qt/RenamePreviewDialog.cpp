/// @file RenamePreviewDialog.cpp
/// @brief Implementation of standalone Qt6 RenamePreviewDialog.
#include "RenamePreviewDialog.h"

#include <memory>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

namespace tfm::gui {

RenamePreviewDialog::RenamePreviewDialog(tfm::qt::FileManagerController& controller,
                                         const QString& rootDir,
                                         const QString& title,
                                         int year,
                                         QWidget* parent)
    : QDialog{parent}, controller_{controller}, rootDir_{rootDir} {
    setWindowTitle(QStringLiteral("Rename Preview"));
    resize(620, 400);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};

    auto tplOwner{std::make_unique<QLineEdit>(QStringLiteral("${title} (${year})"), this)};
    templateEdit_ = tplOwner.release();
    form->addRow(QStringLiteral("Template:"), templateEdit_);

    auto titleOwner{std::make_unique<QLineEdit>(title, this)};
    titleEdit_ = titleOwner.release();
    form->addRow(QStringLiteral("Title:"), titleEdit_);

    auto yearOwner{std::make_unique<QSpinBox>(this)};
    yearSpin_ = yearOwner.release();
    yearSpin_->setRange(0, 2150);
    yearSpin_->setValue(year);
    form->addRow(QStringLiteral("Year:"), yearSpin_);
    root->addLayout(form);

    auto prevOwner{std::make_unique<QPlainTextEdit>(this)};
    previewEdit_ = prevOwner.release();
    previewEdit_->setReadOnly(true);
    root->addWidget(previewEdit_, 1);

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    btnRow->addStretch(1);

    auto applyOwner{std::make_unique<QPushButton>(QStringLiteral("Apply Rename"), this)};
    QPushButton* applyBtn{applyOwner.release()};
    auto cancelOwner{std::make_unique<QPushButton>(QStringLiteral("Cancel"), this)};
    QPushButton* cancelBtn{cancelOwner.release()};
    btnRow->addWidget(applyBtn);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    connect(templateEdit_, &QLineEdit::textChanged, this, &RenamePreviewDialog::refreshPreview);
    connect(titleEdit_, &QLineEdit::textChanged, this, &RenamePreviewDialog::refreshPreview);
    connect(yearSpin_, qOverload<int>(&QSpinBox::valueChanged),
            this, &RenamePreviewDialog::refreshPreview);
    connect(applyBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(applyRename());
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    refreshPreview();
}

void RenamePreviewDialog::refreshPreview() {
    if (previewEdit_ == nullptr) {
        return;
    }
    const QStringList lines{controller_.previewRename(
        rootDir_, templateEdit_->text(), titleEdit_->text(), yearSpin_->value())};
    previewEdit_->setPlainText(lines.isEmpty() ? QStringLiteral("(No rename preview lines)")
                                               : lines.join(QStringLiteral("\n")));
}

QString RenamePreviewDialog::previewText() const {
    return previewEdit_ != nullptr ? previewEdit_->toPlainText() : QString{};
}

void RenamePreviewDialog::setTemplateText(const QString& tmpl) {
    if (templateEdit_ != nullptr) {
        templateEdit_->setText(tmpl);
    }
}

int RenamePreviewDialog::applyRename() {
    return controller_.applyRename(
        rootDir_, templateEdit_->text(), titleEdit_->text(), yearSpin_->value());
}

} // namespace tfm::gui
