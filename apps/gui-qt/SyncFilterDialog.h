/// @file SyncFilterDialog.h
/// @brief Modal Qt6 dialog for configuring Sync Include/Exclude globs, size, and time-span filters.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QString>
#include <QWidget>

#include "FileManagerController.h"
#include "SyncFilter.h"

namespace tfm::gui {

/// @class SyncFilterDialog
/// @brief FreeFileSync-style Sync Filter editor with live path inclusion preview.
class SyncFilterDialog final : public QDialog {
    Q_OBJECT

public:
    /// @brief Construct a SyncFilterDialog bound to FileManagerController.
    /// @param[in] controller Non-owning controller facade.
    /// @param[in] parent Optional parent widget.
    explicit SyncFilterDialog(tfm::qt::FileManagerController& controller,
                              QWidget* parent = nullptr);

    /// @brief Build a SyncFilterSet from the current dialog controls.
    [[nodiscard]] tfm::sync::SyncFilterSet buildFilterSet() const;

    /// @brief Evaluate a test relative path against the current dialog filter and return status text.
    /// @param[in] relPath Relative POSIX path to test.
    /// @return "Included" or "Excluded".
    [[nodiscard]] QString testPathStatus(const QString& relPath) const;

private:
    void loadFromFilter(const tfm::sync::SyncFilterSet& filter);
    void updateTestPreview();
    void onApplyClicked();

    tfm::qt::FileManagerController& controller_;
    QPlainTextEdit* includeEdit_{nullptr};
    QPlainTextEdit* excludeEdit_{nullptr};
    QSpinBox* minKbSpin_{nullptr};
    QSpinBox* maxKbSpin_{nullptr};
    QComboBox* spanUnitCombo_{nullptr};
    QSpinBox* spanValSpin_{nullptr};
    QSpinBox* bandwidthMbpsSpin_{nullptr};
    QCheckBox* resumeCheck_{nullptr};
    QCheckBox* lockfileCheck_{nullptr};
    QCheckBox* freeSpaceCheck_{nullptr};
    QLineEdit* testPathEdit_{nullptr};
    QLabel* testResultLabel_{nullptr};
};

} // namespace tfm::gui
