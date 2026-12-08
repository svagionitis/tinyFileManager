/// @file TaskListModel.h
/// @brief Qt6 QAbstractTableModel adapter for FileCore::TaskTracker snapshots.
#pragma once

#include <cstdint>

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>

#include "TaskTracker.h"

namespace tfm::qt {

/// @class TaskListModel
/// @brief Exposes active, queued, and completed background jobs to Qt views and popups.
class TaskListModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColName{0};
    static constexpr int kColSubtask{1};
    static constexpr int kColProgress{2};
    static constexpr int kColState{3};
    static constexpr int kColumnCount{4};

    /// @brief Construct an empty TaskListModel.
    /// @param[in] parent Optional Qt parent object.
    explicit TaskListModel(QObject* parent = nullptr);

    /// @brief Replace displayed job rows with a fresh TaskTracker snapshot.
    /// @param[in] tasks Snapshot vector.
    void setTasks(std::vector<tfm::file::TaskInfo> tasks);

    /// @brief Return TaskId at the given row (0 if out of range).
    /// @param[in] row Zero-based row index.
    /// @return TaskId value.
    [[nodiscard]] std::uint64_t taskIdAt(int row) const noexcept;

    /// @brief Count Queued + Running jobs in the current snapshot.
    /// @return Active job count.
    [[nodiscard]] int remainingCount() const noexcept;

    /// @brief Return headline text for the bottom progress bar.
    /// @return Active job name or "Idle".
    [[nodiscard]] QString headlineText() const;

    /// @copydoc QAbstractTableModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractTableModel::columnCount
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractTableModel::data
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;

    /// @copydoc QAbstractTableModel::headerData
    [[nodiscard]] QVariant headerData(int section,
                                      Qt::Orientation orientation,
                                      int role = Qt::DisplayRole) const override;

private:
    std::vector<tfm::file::TaskInfo> tasks_{};
};

} // namespace tfm::qt
