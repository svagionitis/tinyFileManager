/// @file TvShowTableModel.cpp
/// @brief Implementation of TvShowTableModel Qt6 adapter.
#include "TvShowTableModel.h"

#include <cstddef>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

TvShowTableModel::TvShowTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void TvShowTableModel::setShows(std::vector<tfm::media::TvShow> shows) {
    beginResetModel();
    shows_ = std::move(shows);
    endResetModel();
}

const tfm::media::TvShow* TvShowTableModel::showAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= shows_.size())) {
        return nullptr;
    }
    return &shows_[static_cast<std::size_t>(row)];
}

int TvShowTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(shows_.size());
}

int TvShowTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant TvShowTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || ((role != Qt::DisplayRole) && (role != Qt::UserRole))) {
        return {};
    }
    const tfm::media::TvShow* show{showAt(index.row())};
    if (show == nullptr) {
        return {};
    }

    switch (index.column()) {
        case kColTitle:
            return QString::fromUtf8(show->title.c_str(), static_cast<qsizetype>(show->title.size()));
        case kColYear:
            return show->year.has_value() ? static_cast<int>(show->year->value()) : 0;
        case kColSeasons:
            return static_cast<int>(show->seasons.size());
        case kColEpisodes: {
            std::size_t total{0U};
            for (const tfm::media::Season& s : show->seasons) {
                total += s.episodes.size();
            }
            return static_cast<int>(total);
        }
        case kColStatus:
            return QString::fromUtf8(show->status.c_str(), static_cast<qsizetype>(show->status.size()));
        default:
            return {};
    }
}

QVariant TvShowTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColTitle:
            return QStringLiteral("Title");
        case kColYear:
            return QStringLiteral("Year");
        case kColSeasons:
            return QStringLiteral("Seasons");
        case kColEpisodes:
            return QStringLiteral("Episodes");
        case kColStatus:
            return QStringLiteral("Status");
        default:
            return {};
    }
}

} // namespace tfm::qt
