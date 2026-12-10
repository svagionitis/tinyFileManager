/// @file MediaFilesModel.h
/// @brief Qt6 QAbstractTableModel displaying physical MediaFiles attached to a selected entity.
#pragma once

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaEntities.h"

namespace tfm::qt {

/// @class MediaFilesModel
/// @brief Lists video, subtitle, trailer, extra, artwork, NFO, and audio files for one entity.
class MediaFilesModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColKind{0};
    static constexpr int kColPath{1};
    static constexpr int kColSize{2};
    static constexpr int kColModified{3};
    static constexpr int kColBadges{4};
    static constexpr int kColumnCount{5};
    static constexpr int kBadgesRole{Qt::UserRole + 1};

    /// @brief Construct an empty MediaFilesModel.
    /// @param[in] parent Optional Qt parent object.
    explicit MediaFilesModel(QObject* parent = nullptr);

    /// @brief Replace all rows with the attached MediaFile list for a selected media entity.
    /// @param[in] files Attached physical files.
    void setFiles(std::vector<tfm::media::MediaFile> files);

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
    std::vector<tfm::media::MediaFile> files_{};
};

} // namespace tfm::qt
