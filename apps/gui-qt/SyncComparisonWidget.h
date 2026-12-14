/// @file SyncComparisonWidget.h
/// @brief FreeFileSync-style Pre-Sync Comparison Grid with per-row direction overrides.
#pragma once

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPushButton>
#include <QTableView>
#include <QWidget>

#include "FileManagerController.h"
#include "SyncTypes.h"

namespace tfm::gui {

/// @class SyncComparisonWidget
/// @brief Side-by-side SyncPlan preview table with per-row Push/Pull/Skip overrides,
///        live required-byte summary, and lower Sync Conflicts inspector.
class SyncComparisonWidget final : public QWidget {
    Q_OBJECT

public:
    /// @brief Construct a SyncComparisonWidget bound to FileManagerController.
    /// @param[in] controller Non-owning Tier 2 controller facade.
    /// @param[in] parent Optional parent widget.
    explicit SyncComparisonWidget(tfm::qt::FileManagerController& controller,
                                  QWidget* parent = nullptr);

    /// @brief Programmatically populate Local and Remote directory fields.
    /// @param[in] localDir Local library root path.
    /// @param[in] remoteDir Remote folder / USB / SMB root path.
    void setDirectories(const QString& localDir, const QString& remoteDir);

    /// @brief Trigger a read-only folder comparison populating SyncPlanModel.
    /// @return True if comparison succeeded.
    [[nodiscard]] bool triggerCompare();

    /// @brief Apply an override (Push / Pull / Skip / Default) to all selected rows.
    /// @param[in] ovr Override to apply.
    /// @return Number of rows updated.
    [[nodiscard]] int overrideSelected(tfm::sync::SyncActionOverride ovr);

    /// @brief Access the side-by-side SyncPlan QTableView.
    [[nodiscard]] QTableView* planView() noexcept { return planView_; }

    /// @brief Access the embedded Sync Conflicts QTableView.
    [[nodiscard]] QTableView* conflictView() noexcept { return conflictView_; }

    /// @brief Return the current live summary text shown above the grid.
    [[nodiscard]] QString summaryText() const;

signals:
    /// @brief Emitted when the user clicks the Filters... button.
    void filtersRequested();

private:
    void refreshSummary();

    tfm::qt::FileManagerController& controller_;
    QLineEdit* localDirEdit_{nullptr};
    QLineEdit* remoteDirEdit_{nullptr};
    QComboBox* variantCombo_{nullptr};
    QPushButton* applyBtn_{nullptr};
    QLabel* summaryLabel_{nullptr};
    QTableView* planView_{nullptr};
    QTableView* conflictView_{nullptr};
};

} // namespace tfm::gui
