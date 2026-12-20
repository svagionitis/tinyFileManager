/// @file PostProcessDialog.h
/// @brief Modal Qt6 dialog for managing and executing custom post-processing scripts.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QObject>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QString>
#include <QWidget>

#include "FileManagerController.h"
#include "PostProcessRunner.h"

namespace tfm::gui {

/// @class PostProcessDialog
/// @brief Configure, dry-run, and run custom post-processing commands or inline scripts.
class PostProcessDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a PostProcessDialog for a selected catalog scope and row.
    PostProcessDialog(tfm::qt::FileManagerController& controller,
                      tfm::media::PostProcessScope scope,
                      int row,
                      QWidget* parent = nullptr);

    /// @brief Build a PostProcessAction from current editor widgets.
    [[nodiscard]] tfm::media::PostProcessAction currentAction() const;

    /// @brief Load an action into the editor widgets.
    void loadAction(const tfm::media::PostProcessAction& action);

    /// @brief Save current editor action to FileManagerController and refresh list.
    [[nodiscard]] bool saveCurrent();

    /// @brief Execute (or dry-run) the currently edited/selected action.
    [[nodiscard]] bool runSelected(bool dryRun);

    /// @brief Return captured stdout/stderr or dry-run argv text.
    [[nodiscard]] QString outputText() const;

private:
    void refreshList();
    void onListSelectionChanged();

    tfm::qt::FileManagerController& controller_;
    tfm::media::PostProcessScope scope_{tfm::media::PostProcessScope::Movies};
    int row_{0};
    QListWidget* actionList_{nullptr};
    QLineEdit* nameEdit_{nullptr};
    QComboBox* modeCombo_{nullptr};
    QComboBox* triggerCombo_{nullptr};
    QComboBox* scopeCombo_{nullptr};
    QLineEdit* commandEdit_{nullptr};
    QPlainTextEdit* argsEdit_{nullptr};
    QSpinBox* timeoutSpin_{nullptr};
    QCheckBox* enabledCheck_{nullptr};
    QCheckBox* dryRunCheck_{nullptr};
    QPlainTextEdit* outputEdit_{nullptr};
};

} // namespace tfm::gui
