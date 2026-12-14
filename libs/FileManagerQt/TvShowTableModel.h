/// @file TvShowTableModel.h
/// @brief Qt6 QAbstractTableModel adapter for MediaCore::TvShow entities.
#pragma once

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaEntities.h"

namespace tfm::qt {

/// @class TvShowTableModel
/// @brief Exposes MediaCore::TvShow entities to Qt table views.
class TvShowTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColTitle{0};
    static constexpr int kColYear{1};
    static constexpr int kColSeasons{2};
    static constexpr int kColEpisodes{3};
    static constexpr int kColStatus{4};
    static constexpr int kColumnCount{5};

    /// @brief Construct an empty TvShowTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit TvShowTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a new list of TV shows.
    /// @param[in] shows TvShow entities to display.
    void setShows(std::vector<tfm::media::TvShow> shows);

    /// @brief Access a stored TV show by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to TvShow or nullptr if out of range.
    [[nodiscard]] const tfm::media::TvShow* showAt(int row) const noexcept;

    /// @brief Access the full TV show list stored in the model.
    [[nodiscard]] const std::vector<tfm::media::TvShow>& shows() const noexcept { return shows_; }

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
    std::vector<tfm::media::TvShow> shows_{};
};

} // namespace tfm::qt
