/// @file TaskPopupDialog.h
/// @brief Anchored popup dialog displaying remaining background jobs with per-job cancel.
#pragma once

#include <QDialog>
#include <QPushButton>
#include <QTableView>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class TaskPopupDialog
/// @brief tinyMediaManager-style job drawer listing active, queued, and completed jobs.
class TaskPopupDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a TaskPopupDialog bound to FileManagerController.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] parent Optional parent widget.
    explicit TaskPopupDialog(tfm::qt::FileManagerController& controller,
                             QWidget* parent = nullptr);

    /// @brief Access the jobs table view (for inspection/tests).
    [[nodiscard]] QTableView* tableView() noexcept { return tableView_; }

private:
    tfm::qt::FileManagerController& controller_;
    QTableView* tableView_{nullptr};
    QPushButton* cancelSelBtn_{nullptr};
    QPushButton* cancelAllBtn_{nullptr};
    QPushButton* clearBtn_{nullptr};
};

} // namespace tfm::gui
