/// @file MusicTableModel.cpp
/// @brief Implementation of MusicTableModel Qt6 adapter.
#include "MusicTableModel.h"

#include <cstddef>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

MusicTableModel::MusicTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void MusicTableModel::setRows(std::vector<MusicRow> rows) {
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
}

int MusicTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(rows_.size());
}

int MusicTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant MusicTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (role != Qt::DisplayRole)) {
        return {};
    }
    if ((index.row() < 0) || (static_cast<std::size_t>(index.row()) >= rows_.size())) {
        return {};
    }

    const MusicRow& r{rows_[static_cast<std::size_t>(index.row())]};
    switch (index.column()) {
        case kColArtist:
            return QString::fromUtf8(r.artist.c_str(), static_cast<qsizetype>(r.artist.size()));
        case kColAlbum:
            return QString::fromUtf8(r.album.c_str(), static_cast<qsizetype>(r.album.size()));
        case kColTrack:
            return static_cast<int>(r.trackNumber);
        case kColTitle:
            return QString::fromUtf8(r.title.c_str(), static_cast<qsizetype>(r.title.size()));
        case kColDuration:
            return static_cast<int>(r.durationSec);
        default:
            return {};
    }
}

QVariant MusicTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColArtist:
            return QStringLiteral("Artist");
        case kColAlbum:
            return QStringLiteral("Album");
        case kColTrack:
            return QStringLiteral("Track");
        case kColTitle:
            return QStringLiteral("Title");
        case kColDuration:
            return QStringLiteral("Duration (s)");
        default:
            return {};
    }
}

} // namespace tfm::qt
