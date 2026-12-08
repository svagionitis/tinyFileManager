/// @file DataSourceModel.cpp
/// @brief Implementation of DataSourceModel Qt6 adapter.
#include "DataSourceModel.h"

#include <cstddef>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

namespace {

[[nodiscard]] QString sourceKindLabel(tfm::media::DataSourceKind kind) {
    switch (kind) {
        case tfm::media::DataSourceKind::GenericFiles:
            return QStringLiteral("Files");
        case tfm::media::DataSourceKind::Movies:
            return QStringLiteral("Movies");
        case tfm::media::DataSourceKind::TvShows:
            return QStringLiteral("TV Shows");
        case tfm::media::DataSourceKind::Music:
            return QStringLiteral("Music");
    }
    return QStringLiteral("Files");
}

} // namespace

DataSourceModel::DataSourceModel(QObject* parent) : QAbstractTableModel{parent} {}

void DataSourceModel::setSources(std::vector<tfm::media::ManagedDataSource> items) {
    beginResetModel();
    items_ = std::move(items);
    endResetModel();
}

tfm::media::MediaId DataSourceModel::idAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= items_.size())) {
        return tfm::media::MediaId{};
    }
    return items_[static_cast<std::size_t>(row)].source.id;
}

int DataSourceModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(items_.size());
}

int DataSourceModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant DataSourceModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (role != Qt::DisplayRole)) {
        return {};
    }
    if ((index.row() < 0) || (static_cast<std::size_t>(index.row()) >= items_.size())) {
        return {};
    }

    const tfm::media::ManagedDataSource& item{items_[static_cast<std::size_t>(index.row())]};
    switch (index.column()) {
        case kColEnabled:
            return item.enabled ? QStringLiteral("On") : QStringLiteral("Off");
        case kColKind:
            return sourceKindLabel(item.source.kind);
        case kColPath:
            return QString::fromUtf8(item.source.rootPath.c_str(),
                                     static_cast<qsizetype>(item.source.rootPath.size()));
        case kColItems:
            return static_cast<qulonglong>(item.lastItemCount);
        default:
            return {};
    }
}

QVariant DataSourceModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColEnabled:
            return QStringLiteral("Enabled");
        case kColKind:
            return QStringLiteral("Type");
        case kColPath:
            return QStringLiteral("Root Path");
        case kColItems:
            return QStringLiteral("Items");
        default:
            return {};
    }
}

} // namespace tfm::qt
