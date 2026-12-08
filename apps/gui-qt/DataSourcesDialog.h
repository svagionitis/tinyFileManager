/// @file DataSourcesDialog.h
/// @brief Dialog for managing multiple scan source directories per library kind.
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>
#include <QWidget>

#include "FileManagerController.h"

namespace tfm::gui {

/// @class DataSourcesDialog
/// @brief Allows users to add, remove, and scan multiple configured root folders.
class DataSourcesDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a DataSourcesDialog bound to FileManagerController.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] parent Optional parent widget.
    explicit DataSourcesDialog(tfm::qt::FileManagerController& controller,
                               QWidget* parent = nullptr);

private:
    tfm::qt::FileManagerController& controller_;
    QTableView* tableView_{nullptr};
    QLineEdit* pathEdit_{nullptr};
    QComboBox* kindCombo_{nullptr};
    QPushButton* browseBtn_{nullptr};
    QPushButton* addBtn_{nullptr};
    QPushButton* removeBtn_{nullptr};
    QPushButton* scanAllBtn_{nullptr};
};

} // namespace tfm::gui
