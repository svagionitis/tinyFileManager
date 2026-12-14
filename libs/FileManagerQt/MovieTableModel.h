/// @file MovieTableModel.h
/// @brief Qt6 QAbstractTableModel adapter for MediaCore::Movie entities.
#pragma once

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaEntities.h"

namespace tfm::qt {

/// @class MovieTableModel
/// @brief Exposes MediaCore::Movie entities to Qt table views.
class MovieTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColTitle{0};
    static constexpr int kColYear{1};
    static constexpr int kColRuntime{2};
    static constexpr int kColWatched{3};
    static constexpr int kColBadges{4};
    static constexpr int kColumnCount{5};
    static constexpr int kBadgesRole{Qt::UserRole + 1};

    /// @brief Construct an empty MovieTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit MovieTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a new list of movies.
    /// @param[in] movies Movie entities to display.
    void setMovies(std::vector<tfm::media::Movie> movies);

    /// @brief Access a stored movie by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to Movie or nullptr if out of range.
    [[nodiscard]] const tfm::media::Movie* movieAt(int row) const noexcept;

    /// @brief Access the full movie list stored in the model.
    [[nodiscard]] const std::vector<tfm::media::Movie>& movies() const noexcept { return movies_; }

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
    std::vector<tfm::media::Movie> movies_{};
};

} // namespace tfm::qt
