/// @file FileTableModel.h
/// @brief Qt6 QAbstractTableModel adapter for FileCore::ScannedEntry items.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "FileScanner.h"

namespace tfm::qt {

/// @class FileTableModel
/// @brief Exposes scanned FileCore entries to Qt item views (Path, Kind, Size, Modified).
class FileTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColPath{0};
    static constexpr int kColKind{1};
    static constexpr int kColSize{2};
    static constexpr int kColModified{3};
    static constexpr int kColumnCount{4};

    /// @brief Construct an empty FileTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit FileTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a new snapshot of scanned entries.
    /// @param[in] entries New scanned file list.
    void setEntries(std::vector<tfm::file::ScannedEntry> entries);

    /// @brief Access a stored entry by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to entry or nullptr if out of range.
    [[nodiscard]] const tfm::file::ScannedEntry* entryAt(int row) const noexcept;

    /// @brief Access the full list of scanned entries stored in the model.
    [[nodiscard]] const std::vector<tfm::file::ScannedEntry>& entries() const noexcept {
        return entries_;
    }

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
    std::vector<tfm::file::ScannedEntry> entries_{};
};

} // namespace tfm::qt
