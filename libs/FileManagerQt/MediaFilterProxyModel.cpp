/// @file MediaFilterProxyModel.cpp
/// @brief Implementation of faceted MediaFilterProxyModel over MovieTableModel and TvShowTableModel.
#include "MediaFilterProxyModel.h"

#include <set>
#include <string>
#include <utility>

#include "MovieTableModel.h"
#include "TvShowTableModel.h"

namespace tfm::qt {

MediaFilterProxyModel::MediaFilterProxyModel(QObject* parent)
    : QSortFilterProxyModel{parent} {
    setSortRole(Qt::UserRole);
}

void MediaFilterProxyModel::setCriteria(const tfm::media::MediaFilterCriteria& criteria) {
    criteria_ = criteria;
    invalidateFilter();
}

void MediaFilterProxyModel::setDuplicatePaths(std::set<std::string> dupPaths) {
    duplicatePaths_ = std::move(dupPaths);
    invalidateFilter();
}

bool MediaFilterProxyModel::filterAcceptsRow(int sourceRow,
                                             const QModelIndex& sourceParent) const {
    if (criteria_.isDefault()) {
        return QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent);
    }

    if (const auto* movieModel{qobject_cast<const MovieTableModel*>(sourceModel())};
        movieModel != nullptr) {
        const tfm::media::Movie* movie{movieModel->movieAt(sourceRow)};
        if (movie == nullptr) {
            return false;
        }
        const bool isDup{tfm::media::MediaFilter::isMovieDuplicate(*movie, duplicatePaths_)};
        return tfm::media::MediaFilter::matchesMovie(*movie, criteria_, isDup);
    }

    if (const auto* showModel{qobject_cast<const TvShowTableModel*>(sourceModel())};
        showModel != nullptr) {
        const tfm::media::TvShow* show{showModel->showAt(sourceRow)};
        if (show == nullptr) {
            return false;
        }
        const bool isDup{tfm::media::MediaFilter::isShowDuplicate(*show, duplicatePaths_)};
        return tfm::media::MediaFilter::matchesShow(*show, criteria_, isDup);
    }

    return QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent);
}

} // namespace tfm::qt
