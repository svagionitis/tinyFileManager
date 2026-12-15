/// @file CatalogExportDialog.h
/// @brief Modal Qt6 dialog for exporting Movies, TV Shows, Music, or Files catalogs.
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QObject>
#include <QPlainTextEdit>
#include <QString>
#include <QWidget>

#include "CatalogExporter.h"
#include "FileManagerController.h"

namespace tfm::gui {

/// @class CatalogExportDialog
/// @brief Interactive catalog export dialog supporting CSV, HTML, Markdown, JSON,
///        and custom `${token}` templates with live preview.
class CatalogExportDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a CatalogExportDialog bound to FileManagerController.
    /// @param[in] controller Non-owning Tier 2 controller facade.
    /// @param[in] initialKind Initially selected catalog kind.
    /// @param[in] parent Optional parent widget.
    explicit CatalogExportDialog(tfm::qt::FileManagerController& controller,
                                 tfm::media::ExportCatalogKind initialKind =
                                     tfm::media::ExportCatalogKind::Movies,
                                 QWidget* parent = nullptr);

    /// @brief Return the current rendered live preview text.
    [[nodiscard]] QString previewText() const;

    /// @brief Programmatically select format and custom row template for testing.
    void setFormatAndTemplate(tfm::media::ExportFormat format, const QString& customRowTpl);

private:
    void refreshPreview();
    void onExportClicked();

    tfm::qt::FileManagerController& controller_;
    QComboBox* catalogCombo_{nullptr};
    QComboBox* formatCombo_{nullptr};
    QLineEdit* templateEdit_{nullptr};
    QLineEdit* outPathEdit_{nullptr};
    QPlainTextEdit* previewEdit_{nullptr};
};

} // namespace tfm::gui
