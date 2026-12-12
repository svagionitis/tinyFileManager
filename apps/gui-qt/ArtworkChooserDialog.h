/// @file ArtworkChooserDialog.h
/// @brief Modal Qt6 dialog for previewing, filtering, and saving artwork & trailers via templates.
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QObject>
#include <QPushButton>
#include <QString>
#include <QTabWidget>
#include <QTableView>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class ArtworkChooserDialog
/// @brief Tabbed Artwork & Trailer Chooser with live naming-template preview.
class ArtworkChooserDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct an ArtworkChooserDialog bound to FileManagerController.
    /// @param[in] controller Non-owning controller facade.
    /// @param[in] targetDir Destination media directory.
    /// @param[in] stem Primary media filename stem.
    /// @param[in] parent Optional parent widget.
    ArtworkChooserDialog(tfm::qt::FileManagerController& controller,
                         const QString& targetDir,
                         const QString& stem,
                         QWidget* parent = nullptr);

    /// @brief Return current rendered target filename preview from the template edit.
    [[nodiscard]] QString renderedPreview() const;

    /// @brief Set the naming template text and refresh the live filename preview.
    /// @param[in] tmpl Template string (e.g. "${stem}-${kind}.${ext}").
    void setTemplateText(const QString& tmpl);

private:
    void updateTemplatePreview();
    void onKindFilterChanged(int index);
    void onSaveTrailerClicked();

    tfm::qt::FileManagerController& controller_;
    QString targetDir_{};
    QString stem_{};
    QTabWidget* tabs_{nullptr};
    QComboBox* kindFilterCombo_{nullptr};
    QListView* artworkGrid_{nullptr};
    QTableView* trailerTable_{nullptr};
    QLineEdit* templateEdit_{nullptr};
    QLabel* previewLabel_{nullptr};
    QPushButton* saveTrailerBtn_{nullptr};
};

} // namespace tfm::gui
