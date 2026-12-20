/// @file TraktSyncDialog.h
/// @brief Modal Qt6 dialog for Trakt.tv OAuth 2.0 Device Flow and bi-directional library sync.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPlainTextEdit>
#include <QString>
#include <QWidget>

#include "FileManagerController.h"
#include "TraktAuth.h"
#include "TraktSyncClient.h"

namespace tfm::gui {

/// @class TraktSyncDialog
/// @brief Connects to Trakt.tv via Device Code flow and runs bi-directional collection/watched/ratings sync.
class TraktSyncDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a TraktSyncDialog bound to FileManagerController.
    explicit TraktSyncDialog(tfm::qt::FileManagerController& controller, QWidget* parent = nullptr);

    /// @brief Build TraktSyncOptions from current dialog controls.
    [[nodiscard]] tfm::scraper::TraktSyncOptions currentOptions() const;

    /// @brief Set dry-run checkbox programmatically.
    void setDryRun(bool dryRun);

    /// @brief Execute sync with currentOptions() and populate report output.
    [[nodiscard]] bool executeSync();

    /// @brief Return current report/status text displayed in the dialog.
    [[nodiscard]] QString reportText() const;

private:
    void refreshAuthUi();
    void onRequestCode();
    void onPollCode();
    void onDisconnect();

    tfm::qt::FileManagerController& controller_;
    QLabel* authStatusLabel_{nullptr};
    QLineEdit* clientIdEdit_{nullptr};
    QLineEdit* clientSecretEdit_{nullptr};
    QLabel* deviceCodeLabel_{nullptr};
    QString pendingDeviceCode_{};
    QComboBox* directionCombo_{nullptr};
    QComboBox* conflictCombo_{nullptr};
    QCheckBox* collectionCheck_{nullptr};
    QCheckBox* watchedCheck_{nullptr};
    QCheckBox* ratingsCheck_{nullptr};
    QCheckBox* dryRunCheck_{nullptr};
    QPlainTextEdit* reportEdit_{nullptr};
};

} // namespace tfm::gui
