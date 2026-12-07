/// @file SyncConflictModel.cpp
/// @brief Implementation of SyncConflictModel Qt6 adapter.
#include "SyncConflictModel.h"

#include <cstddef>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

SyncConflictModel::SyncConflictModel(QObject* parent) : QAbstractTableModel{parent} {}

void SyncConflictModel::setConflicts(std::vector<tfm::sync::SyncConflict> conflicts) {
    beginResetModel();
    conflicts_ = std::move(conflicts);
    endResetModel();
}

bool SyncConflictModel::removeConflict(int row) {
    if ((row < 0) || (static_cast<std::size_t>(row) >= conflicts_.size())) {
        return false;
    }
    beginRemoveRows(QModelIndex{}, row, row);
    conflicts_.erase(conflicts_.begin() + static_cast<std::ptrdiff_t>(row));
    endRemoveRows();
    return true;
}

int SyncConflictModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(conflicts_.size());
}

int SyncConflictModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant SyncConflictModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (role != Qt::DisplayRole)) {
        return {};
    }
    if ((index.row() < 0) || (static_cast<std::size_t>(index.row()) >= conflicts_.size())) {
        return {};
    }

    const tfm::sync::SyncConflict& c{conflicts_[static_cast<std::size_t>(index.row())]};
    switch (index.column()) {
        case kColPath:
            if (c.localEntry.has_value()) {
                return QString::fromUtf8(c.localEntry->path.str().c_str());
            }
            if (c.remoteEntry.has_value()) {
                return QString::fromUtf8(c.remoteEntry->path.str().c_str());
            }
            return QStringLiteral("-");
        case kColKind:
            return (c.kind == tfm::sync::ConflictKind::BothModified)
                ? QStringLiteral("BothModified")
                : QStringLiteral("ModifyDelete");
        case kColLocalMtime:
            return c.localEntry.has_value()
                ? QVariant{static_cast<qlonglong>(c.localEntry->mtime.value())}
                : QVariant{QStringLiteral("Deleted")};
        case kColRemoteMtime:
            return c.remoteEntry.has_value()
                ? QVariant{static_cast<qlonglong>(c.remoteEntry->mtime.value())}
                : QVariant{QStringLiteral("Deleted")};
        default:
            return {};
    }
}

QVariant SyncConflictModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColPath:
            return QStringLiteral("Path");
        case kColKind:
            return QStringLiteral("Conflict");
        case kColLocalMtime:
            return QStringLiteral("Local Mtime");
        case kColRemoteMtime:
            return QStringLiteral("Remote Mtime");
        default:
            return {};
    }
}

} // namespace tfm::qt
