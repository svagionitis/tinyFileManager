/// @file MusicTableModel.h
/// @brief Qt6 QAbstractTableModel adapter for MediaCore music songs.
#pragma once

#include <cstdint>

#include <optional>
#include <string>
#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaValueObjects.h"

namespace tfm::qt {

/// @struct MusicRow
/// @brief Flattened artist/album/song row displayed in MusicTableModel.
struct MusicRow final {
    std::string artist{};
    std::string album{};
    std::string title{};
    std::uint16_t trackNumber{0U};
    std::uint32_t durationSec{0U};
    std::vector<std::string> genres{};
    std::vector<std::string> tags{};
    std::optional<tfm::media::RatingScore> rating{};
};

/// @class MusicTableModel
/// @brief Exposes music library songs to Qt table views.
class MusicTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColArtist{0};
    static constexpr int kColAlbum{1};
    static constexpr int kColTrack{2};
    static constexpr int kColTitle{3};
    static constexpr int kColDuration{4};
    static constexpr int kColumnCount{5};

    /// @brief Construct an empty MusicTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit MusicTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a new list of songs.
    /// @param[in] rows Song rows to display.
    void setRows(std::vector<MusicRow> rows);

    /// @brief Access the full song row list stored in the model.
    [[nodiscard]] const std::vector<MusicRow>& rows() const noexcept { return rows_; }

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
    std::vector<MusicRow> rows_{};
};

} // namespace tfm::qt
