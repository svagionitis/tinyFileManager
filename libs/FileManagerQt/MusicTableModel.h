/// @file MusicTableModel.h
/// @brief Qt6 QAbstractTableModel adapter for MediaCore::Song entities.
#pragma once

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaEntities.h"

namespace tfm::qt {

/// @class MusicTableModel
/// @brief Exposes MediaCore::Song entities and probed audio badges to Qt table views.
class MusicTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColArtist{0};
    static constexpr int kColAlbum{1};
    static constexpr int kColTrack{2};
    static constexpr int kColTitle{3};
    static constexpr int kColDuration{4};
    static constexpr int kColBadges{5};
    static constexpr int kColumnCount{6};
    static constexpr int kBadgesRole{Qt::UserRole + 1};

    /// @brief Construct an empty MusicTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit MusicTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a new list of songs.
    /// @param[in] songs Song entities to display.
    void setSongs(std::vector<tfm::media::Song> songs);

    /// @brief Access a stored song by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to Song or nullptr if out of range.
    [[nodiscard]] const tfm::media::Song* songAt(int row) const noexcept;

    /// @brief Access the full song list stored in the model.
    [[nodiscard]] const std::vector<tfm::media::Song>& songs() const noexcept { return songs_; }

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
    std::vector<tfm::media::Song> songs_{};
};

} // namespace tfm::qt
