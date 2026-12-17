/// @file TaskListModel.cpp
/// @brief Implementation of TaskListModel Qt6 adapter.
#include "TaskListModel.h"

#include <cstddef>
#include <cstdint>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

namespace {

[[nodiscard]] QString taskStateLabel(tfm::file::TaskState st) {
    switch (st) {
        case tfm::file::TaskState::Queued:
            return QStringLiteral("Queued");
        case tfm::file::TaskState::Running:
            return QStringLiteral("Running");
        case tfm::file::TaskState::Completed:
            return QStringLiteral("Done");
        case tfm::file::TaskState::Cancelled:
            return QStringLiteral("Cancelled");
        case tfm::file::TaskState::Failed:
            return QStringLiteral("Failed");
    }
    return QStringLiteral("Queued");
}

} // namespace

TaskListModel::TaskListModel(QObject* parent) : QAbstractTableModel{parent} {}

void TaskListModel::setTasks(std::vector<tfm::file::TaskInfo> tasks) {
    beginResetModel();
    tasks_ = std::move(tasks);
    endResetModel();
}

std::uint64_t TaskListModel::taskIdAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= tasks_.size())) {
        return 0U;
    }
    return tasks_[static_cast<std::size_t>(row)].id;
}

int TaskListModel::remainingCount() const noexcept {
    int count{0};
    for (const tfm::file::TaskInfo& t : tasks_) {
        if ((t.state == tfm::file::TaskState::Queued) ||
            (t.state == tfm::file::TaskState::Running)) {
            ++count;
        }
    }
    return count;
}

QString TaskListModel::headlineText() const {
    for (const tfm::file::TaskInfo& t : tasks_) {
        if (t.state == tfm::file::TaskState::Running) {
            QString text{QString::fromUtf8(t.name.c_str(), static_cast<qsizetype>(t.name.size()))};
            if (!t.subtask.empty()) {
                const QString sub{
                    QString::fromUtf8(t.subtask.c_str(), static_cast<qsizetype>(t.subtask.size()))};
                text = QStringLiteral("%1: %2").arg(text, sub);
            }
            if (t.total > 1U) {
                text.append(QStringLiteral(" [%1/%2]").arg(t.completed).arg(t.total));
            }
            return text;
        }
    }
    for (const tfm::file::TaskInfo& t : tasks_) {
        if (t.state == tfm::file::TaskState::Queued) {
            return QString::fromUtf8(t.name.c_str(), static_cast<qsizetype>(t.name.size()));
        }
    }
    return QStringLiteral("Idle");
}

int TaskListModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(tasks_.size());
}

int TaskListModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant TaskListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (role != Qt::DisplayRole)) {
        return {};
    }
    if ((index.row() < 0) || (static_cast<std::size_t>(index.row()) >= tasks_.size())) {
        return {};
    }

    const tfm::file::TaskInfo& t{tasks_[static_cast<std::size_t>(index.row())]};
    switch (index.column()) {
        case kColName:
            return QString::fromUtf8(t.name.c_str(), static_cast<qsizetype>(t.name.size()));
        case kColSubtask:
            return QString::fromUtf8(t.subtask.c_str(), static_cast<qsizetype>(t.subtask.size()));
        case kColProgress:
            if (t.total > 0U) {
                const int pct{static_cast<int>((t.completed * 100ULL) / t.total)};
                return QStringLiteral("%1% (%2/%3)").arg(pct).arg(t.completed).arg(t.total);
            }
            return (t.state == tfm::file::TaskState::Completed)
                ? QStringLiteral("100%")
                : QStringLiteral("...");
        case kColState:
            return taskStateLabel(t.state);
        default:
            return {};
    }
}

QVariant TaskListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColName:
            return QStringLiteral("Job");
        case kColSubtask:
            return QStringLiteral("Detail");
        case kColProgress:
            return QStringLiteral("Progress");
        case kColState:
            return QStringLiteral("State");
        default:
            return {};
    }
}

} // namespace tfm::qt
