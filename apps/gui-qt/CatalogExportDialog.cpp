/// @file CatalogExportDialog.cpp
/// @brief Implementation of modal Qt6 CatalogExportDialog with live preview.
#include "CatalogExportDialog.h"

#include <memory>

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace tfm::gui {

CatalogExportDialog::CatalogExportDialog(tfm::qt::FileManagerController& controller,
                                         tfm::media::ExportCatalogKind initialKind,
                                         QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Export Catalog (CSV / HTML / Markdown / JSON / Template)"));
    resize(620, 440);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};

    auto catOwner{std::make_unique<QComboBox>(this)};
    catalogCombo_ = catOwner.release();
    catalogCombo_->addItem(QStringLiteral("Movies"),
                           static_cast<int>(tfm::media::ExportCatalogKind::Movies));
    catalogCombo_->addItem(QStringLiteral("TV Shows"),
                           static_cast<int>(tfm::media::ExportCatalogKind::TvShows));
    catalogCombo_->addItem(QStringLiteral("Music"),
                           static_cast<int>(tfm::media::ExportCatalogKind::Music));
    catalogCombo_->addItem(QStringLiteral("Files"),
                           static_cast<int>(tfm::media::ExportCatalogKind::Files));
    catalogCombo_->setCurrentIndex(static_cast<int>(initialKind));
    form->addRow(QStringLiteral("Catalog:"), catalogCombo_);

    auto fmtOwner{std::make_unique<QComboBox>(this)};
    formatCombo_ = fmtOwner.release();
    formatCombo_->addItem(QStringLiteral("CSV (RFC 4180)"),
                          static_cast<int>(tfm::media::ExportFormat::Csv));
    formatCombo_->addItem(QStringLiteral("HTML Table"),
                          static_cast<int>(tfm::media::ExportFormat::Html));
    formatCombo_->addItem(QStringLiteral("Markdown Table"),
                          static_cast<int>(tfm::media::ExportFormat::Markdown));
    formatCombo_->addItem(QStringLiteral("JSON"),
                          static_cast<int>(tfm::media::ExportFormat::Json));
    formatCombo_->addItem(QStringLiteral("Custom Template"),
                          static_cast<int>(tfm::media::ExportFormat::CustomTemplate));
    form->addRow(QStringLiteral("Format:"), formatCombo_);

    auto tplOwner{std::make_unique<QLineEdit>(
        QStringLiteral("- **${title}** (${year}) - ${rating} [${genres}]"), this)};
    templateEdit_ = tplOwner.release();
    templateEdit_->setEnabled(false);
    form->addRow(QStringLiteral("Row Template:"), templateEdit_);

    auto pathOwner{std::make_unique<QLineEdit>(QStringLiteral("catalog.csv"), this)};
    outPathEdit_ = pathOwner.release();
    form->addRow(QStringLiteral("Output File:"), outPathEdit_);

    root->addLayout(form);

    auto prevLbl{std::make_unique<QLabel>(QStringLiteral("Live Preview (up to 10 rows):"), this)};
    root->addWidget(prevLbl.release());

    auto prevOwner{std::make_unique<QPlainTextEdit>(this)};
    previewEdit_ = prevOwner.release();
    previewEdit_->setReadOnly(true);
    root->addWidget(previewEdit_, 1);

    auto buttonsOwner{std::make_unique<QDialogButtonBox>(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, this)};
    QDialogButtonBox* buttons{buttonsOwner.release()};
    root->addWidget(buttons);

    connect(catalogCombo_, &QComboBox::currentIndexChanged, this,
            [this](int) { refreshPreview(); });
    connect(formatCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (templateEdit_ != nullptr && formatCombo_ != nullptr) {
            const auto fmt{static_cast<tfm::media::ExportFormat>(formatCombo_->currentData().toInt())};
            templateEdit_->setEnabled(fmt == tfm::media::ExportFormat::CustomTemplate);
        }
        refreshPreview();
    });
    connect(templateEdit_, &QLineEdit::textChanged, this,
            [this](const QString&) { refreshPreview(); });
    connect(buttons, &QDialogButtonBox::accepted, this, &CatalogExportDialog::onExportClicked);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    refreshPreview();
}

QString CatalogExportDialog::previewText() const {
    return (previewEdit_ != nullptr) ? previewEdit_->toPlainText() : QString{};
}

void CatalogExportDialog::setFormatAndTemplate(tfm::media::ExportFormat format,
                                               const QString& customRowTpl) {
    if (formatCombo_ != nullptr) {
        formatCombo_->setCurrentIndex(static_cast<int>(format));
    }
    if (templateEdit_ != nullptr) {
        templateEdit_->setText(customRowTpl);
        templateEdit_->setEnabled(format == tfm::media::ExportFormat::CustomTemplate);
    }
    refreshPreview();
}

void CatalogExportDialog::refreshPreview() {
    if (catalogCombo_ == nullptr || formatCombo_ == nullptr || previewEdit_ == nullptr) {
        return;
    }
    const auto kind{static_cast<tfm::media::ExportCatalogKind>(catalogCombo_->currentData().toInt())};
    const auto fmt{static_cast<tfm::media::ExportFormat>(formatCombo_->currentData().toInt())};
    const QString tpl{(templateEdit_ != nullptr) ? templateEdit_->text() : QString{}};
    previewEdit_->setPlainText(controller_.previewExport(kind, fmt, tpl, 10));
}

void CatalogExportDialog::onExportClicked() {
    if (catalogCombo_ == nullptr || formatCombo_ == nullptr || outPathEdit_ == nullptr) {
        return;
    }
    const auto kind{static_cast<tfm::media::ExportCatalogKind>(catalogCombo_->currentData().toInt())};
    const auto fmt{static_cast<tfm::media::ExportFormat>(formatCombo_->currentData().toInt())};
    const QString tpl{(templateEdit_ != nullptr) ? templateEdit_->text() : QString{}};
    if (controller_.exportCatalog(kind, fmt, outPathEdit_->text(), tpl)) {
        accept();
    }
}

} // namespace tfm::gui
