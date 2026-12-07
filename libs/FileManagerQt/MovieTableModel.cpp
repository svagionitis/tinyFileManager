/// @file MovieTableModel.cpp
/// @brief Implementation of MovieTableModel Qt6 adapter.
#include "MovieTableModel.h"

#include <cstddef>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

MovieTableModel::MovieTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void MovieTableModel::setMovies(std::vector<tfm::media::Movie> movies) {
    beginResetModel();
    movies_ = std::move(movies);
    endResetModel();
}

const tfm::media::Movie* MovieTableModel::movieAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= movies_.size())) {
        return nullptr;
    }
    return &movies_[static_cast<std::size_t>(row)];
}

int MovieTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(movies_.size());
}

int MovieTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant MovieTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || ((role != Qt::DisplayRole) && (role != Qt::UserRole))) {
        return {};
    }
    const tfm::media::Movie* movie{movieAt(index.row())};
    if (movie == nullptr) {
        return {};
    }

    switch (index.column()) {
        case kColTitle:
            return QString::fromUtf8(movie->title.c_str(),
                                     static_cast<qsizetype>(movie->title.size()));
        case kColYear:
            return movie->year.has_value()
                ? QVariant{static_cast<int>(movie->year->value())}
                : QVariant{QStringLiteral("-")};
        case kColRuntime:
            return movie->runtime.has_value()
                ? QVariant{static_cast<int>(movie->runtime->value())}
                : QVariant{QStringLiteral("-")};
        case kColWatched:
            return movie->watched ? QStringLiteral("Yes") : QStringLiteral("No");
        default:
            return {};
    }
}

QVariant MovieTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColTitle:
            return QStringLiteral("Title");
        case kColYear:
            return QStringLiteral("Year");
        case kColRuntime:
            return QStringLiteral("Runtime (m)");
        case kColWatched:
            return QStringLiteral("Watched");
        default:
            return {};
    }
}

} // namespace tfm::qt
