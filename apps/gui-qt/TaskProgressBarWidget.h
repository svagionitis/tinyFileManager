/// @file TaskProgressBarWidget.h
/// @brief Clickable bottom status-bar progress widget inspired by tinyMediaManager.
#pragma once

#include <QLabel>
#include <QMouseEvent>
#include <QProgressBar>
#include <QString>
#include <QWidget>

namespace tfm::gui {

/// @class TaskProgressBarWidget
/// @brief Compact clickable progress bar showing active job and remaining job count.
class TaskProgressBarWidget final : public QWidget {
    Q_OBJECT

public:
    /// @brief Construct a TaskProgressBarWidget for embedding in QStatusBar.
    /// @param[in] parent Optional parent widget.
    explicit TaskProgressBarWidget(QWidget* parent = nullptr);

    /// @brief Update displayed job headline, remaining count, and progress percentage.
    /// @param[in] remainingCount Number of Queued + Running jobs.
    /// @param[in] aggregatePercent [0, 100] for determinate, or -1 for busy/indeterminate.
    /// @param[in] headline Active job label.
    void updateStatus(int remainingCount, int aggregatePercent, const QString& headline);

    /// @brief Return current status label text (for inspection/tests).
    [[nodiscard]] QString labelText() const;

signals:
    /// @brief Emitted when the user clicks the widget to toggle the jobs popup.
    void clicked();

protected:
    /// @copydoc QWidget::mousePressEvent
    void mousePressEvent(QMouseEvent* event) override;

private:
    QLabel* label_{nullptr};
    QProgressBar* bar_{nullptr};
};

} // namespace tfm::gui
