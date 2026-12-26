/// @file MediaServerDialog.h
/// @brief Modal dialog to trigger Jellyfin, Emby, or Plex library refreshes.
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class MediaServerDialog
/// @brief Configures Jellyfin, Emby, or Plex settings and triggers remote refreshes.
class MediaServerDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct the Media Server Refresh dialog bound to controller.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] parent Optional parent widget.
    explicit MediaServerDialog(tfm::qt::FileManagerController& controller, QWidget* parent = nullptr);

private:
    tfm::qt::FileManagerController& controller_;
    QComboBox* kindCombo_{nullptr};
    QLineEdit* urlEdit_{nullptr};
    QLineEdit* keyEdit_{nullptr};
    QLineEdit* secEdit_{nullptr};
    QLabel* statusLbl_{nullptr};
};

} // namespace tfm::gui
