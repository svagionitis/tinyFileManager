/// @file KodiRpcDialog.h
/// @brief Modal dialog for Kodi JSON-RPC ping, scan, and clean actions.
#pragma once

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class KodiRpcDialog
/// @brief Configures Kodi JSON-RPC credentials and triggers remote library actions.
class KodiRpcDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct the Kodi JSON-RPC dialog bound to controller.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] parent Optional parent widget.
    explicit KodiRpcDialog(tfm::qt::FileManagerController& controller, QWidget* parent = nullptr);

private:
    void applyConfig();
    void showResult(const tfm::scraper::KodiRpcResult& res);

    tfm::qt::FileManagerController& controller_;
    QLineEdit* urlEdit_{nullptr};
    QLineEdit* userEdit_{nullptr};
    QLineEdit* passEdit_{nullptr};
    QLabel* statusLbl_{nullptr};
};

} // namespace tfm::gui
