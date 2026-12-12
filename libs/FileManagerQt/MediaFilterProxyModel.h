/// @file MediaFilterProxyModel.h
/// @brief Qt6 QSortFilterProxyModel delegating faceted filtering to Tier 1 MediaCore::MediaFilter.
#pragma once

#include <set>
#include <string>

#include <QModelIndex>
#include <QObject>
#include <QSortFilterProxyModel>

#include "MediaFilter.h"

namespace tfm::qt {

/// @class MediaFilterProxyModel
/// @brief Faceted proxy model for MovieTableModel and TvShowTableModel.
class MediaFilterProxyModel final : public QSortFilterProxyModel {
    Q_OBJECT

public:
    /// @brief Construct a MediaFilterProxyModel with default (pass-all) criteria.
    /// @param[in] parent Optional Qt parent object.
    explicit MediaFilterProxyModel(QObject* parent = nullptr);

    /// @brief Replace active MediaFilterCriteria and re-filter all rows.
    /// @param[in] criteria New faceted filter criteria.
    void setCriteria(const tfm::media::MediaFilterCriteria& criteria);

    /// @brief Access current active MediaFilterCriteria.
    [[nodiscard]] const tfm::media::MediaFilterCriteria& criteria() const noexcept {
        return criteria_;
    }

    /// @brief Update the set of duplicate file paths used by the `isDuplicate` facet.
    /// @param[in] dupPaths Relative or full duplicate file paths.
    void setDuplicatePaths(std::set<std::string> dupPaths);

protected:
    /// @copydoc QSortFilterProxyModel::filterAcceptsRow
    [[nodiscard]] bool filterAcceptsRow(int sourceRow,
                                        const QModelIndex& sourceParent) const override;

private:
    tfm::media::MediaFilterCriteria criteria_{};
    std::set<std::string> duplicatePaths_{};
};

} // namespace tfm::qt
