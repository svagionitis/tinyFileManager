/// @file NfoToolsDialog.h
/// @brief Modal Qt6 dialog for previewing and writing multi-dialect NFO XML via NfoCodec.
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QObject>
#include <QPlainTextEdit>
#include <QString>
#include <QWidget>

#include "FileManagerController.h"
#include "NfoCodec.h"

namespace tfm::gui {

/// @class NfoToolsDialog
/// @brief Preview and write Movie NFO XML in Kodi v17+, Kodi v16, Jellyfin, Plex, or MediaPortal.
class NfoToolsDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct an NfoToolsDialog for a selected Movie row.
    NfoToolsDialog(tfm::qt::FileManagerController& controller,
                   int movieRow,
                   QWidget* parent = nullptr);

    /// @brief Select an NfoDialect and refresh the XML preview.
    void setDialect(tfm::media::NfoDialect dialect);

    /// @brief Return currently selected NfoDialect.
    [[nodiscard]] tfm::media::NfoDialect selectedDialect() const;

    /// @brief Return current rendered NFO XML text.
    [[nodiscard]] QString previewXml() const;

    /// @brief Return resolved target NFO path(s) displayed in the dialog.
    [[nodiscard]] QString targetPathsText() const;

    /// @brief Write the previewed NFO XML atomically via FileManagerController.
    [[nodiscard]] bool writeNfo();

private:
    void refreshPreview();

    tfm::qt::FileManagerController& controller_;
    int movieRow_{-1};
    QComboBox* dialectCombo_{nullptr};
    QLabel* targetPathsLabel_{nullptr};
    QPlainTextEdit* xmlEdit_{nullptr};
};

} // namespace tfm::gui
