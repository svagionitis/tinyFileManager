/// @file RenamePreviewDialog.cpp
/// @brief Implementation of standalone Qt6 RenamePreviewDialog.
#include "RenamePreviewDialog.h"

#include <cstddef>
#include <memory>
#include <vector>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QStringList>
#include <QVBoxLayout>

#include "RenamerPresets.h"

namespace tfm::gui {

RenamePreviewDialog::RenamePreviewDialog(tfm::qt::FileManagerController& controller,
                                         const QString& rootDir,
                                         const QString& title,
                                         int year,
                                         QWidget* parent)
    : QDialog{parent}, controller_{controller}, rootDir_{rootDir} {
    setWindowTitle(QStringLiteral("Rename Preview"));
    resize(640, 440);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto presetRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* presetRow{presetRowOwner.release()};
    presetCombo_ = std::make_unique<QComboBox>(this).release();
    QPushButton* savePresetBtn{std::make_unique<QPushButton>(QStringLiteral("Save Preset..."), this).release()};
    deletePresetBtn_ = std::make_unique<QPushButton>(QStringLiteral("Delete"), this).release();
    presetRow->addWidget(presetCombo_, 1);
    presetRow->addWidget(savePresetBtn);
    presetRow->addWidget(deletePresetBtn_);
    root->addLayout(presetRow);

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

    cleanupCheck_ = std::make_unique<QCheckBox>(
        QStringLiteral("Remove empty source folders after rename"), this).release();
    form->addRow(QStringLiteral(""), cleanupCheck_);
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

    connect(presetCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &RenamePreviewDialog::onPresetChanged);
    connect(savePresetBtn, &QPushButton::clicked, this, &RenamePreviewDialog::onSavePreset);
    connect(deletePresetBtn_, &QPushButton::clicked, this, &RenamePreviewDialog::onDeletePreset);
    connect(templateEdit_, &QLineEdit::textChanged, this, &RenamePreviewDialog::refreshPreview);
    connect(titleEdit_, &QLineEdit::textChanged, this, &RenamePreviewDialog::refreshPreview);
    connect(yearSpin_, qOverload<int>(&QSpinBox::valueChanged),
            this, &RenamePreviewDialog::refreshPreview);
    connect(applyBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(applyRename());
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    reloadPresets();
    refreshPreview();
}

void RenamePreviewDialog::reloadPresets() {
    if (presetCombo_ == nullptr) {
        return;
    }
    const bool wasBlocked{presetCombo_->blockSignals(true)};
    presetCombo_->clear();
    presetCombo_->addItem(QStringLiteral("(Custom template)"), false);
    const std::vector<tfm::file::RenamerPreset> presets{controller_.renamePresets()};
    for (const tfm::file::RenamerPreset& p : presets) {
        const QString label{QString::fromUtf8(p.name.c_str(), static_cast<qsizetype>(p.name.size()))};
        presetCombo_->addItem(label, p.isBuiltIn);
    }
    presetCombo_->blockSignals(wasBlocked);
    if (deletePresetBtn_ != nullptr) {
        deletePresetBtn_->setEnabled(false);
    }
}

void RenamePreviewDialog::onPresetChanged(int index) {
    if (presetCombo_ == nullptr || index <= 0) {
        if (deletePresetBtn_ != nullptr) {
            deletePresetBtn_->setEnabled(false);
        }
        return;
    }
    const std::vector<tfm::file::RenamerPreset> presets{controller_.renamePresets()};
    const std::size_t pIdx{static_cast<std::size_t>(index - 1)};
    if (pIdx >= presets.size()) {
        return;
    }
    const tfm::file::RenamerPreset& p{presets[pIdx]};
    setTemplateText(QString::fromUtf8(p.fileTemplate.c_str(), static_cast<qsizetype>(p.fileTemplate.size())));
    setCleanupEmptyDirs(p.cleanupEmptyDirs);
    if (deletePresetBtn_ != nullptr) {
        deletePresetBtn_->setEnabled(!p.isBuiltIn);
    }
}

void RenamePreviewDialog::onSavePreset() {
    bool ok{false};
    const QString name{QInputDialog::getText(
        this, QStringLiteral("Save Rename Preset"), QStringLiteral("Preset name:"),
        QLineEdit::Normal, QString{}, &ok)};
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    tfm::file::RenamerPreset p{};
    p.name = name.trimmed().toUtf8().toStdString();
    p.fileTemplate = templateEdit_->text().trimmed().toUtf8().toStdString();
    p.cleanupEmptyDirs = cleanupEmptyDirs();
    if (controller_.saveRenamePreset(p)) {
        reloadPresets();
    }
}

void RenamePreviewDialog::onDeletePreset() {
    if (presetCombo_ == nullptr || presetCombo_->currentIndex() <= 0) {
        return;
    }
    const bool isBuiltIn{presetCombo_->currentData().toBool()};
    if (isBuiltIn) {
        return;
    }
    if (controller_.deleteRenamePreset(presetCombo_->currentText())) {
        reloadPresets();
    }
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

bool RenamePreviewDialog::cleanupEmptyDirs() const noexcept {
    return (cleanupCheck_ != nullptr) && cleanupCheck_->isChecked();
}

void RenamePreviewDialog::setCleanupEmptyDirs(bool enabled) {
    if (cleanupCheck_ != nullptr) {
        cleanupCheck_->setChecked(enabled);
    }
}

int RenamePreviewDialog::applyRename() {
    return controller_.applyRename(
        rootDir_, templateEdit_->text(), titleEdit_->text(), yearSpin_->value(), cleanupEmptyDirs());
}

} // namespace tfm::gui
