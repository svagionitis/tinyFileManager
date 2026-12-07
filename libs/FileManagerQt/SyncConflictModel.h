/// @file SyncConflictModel.h
/// @brief Qt6 QAbstractTableModel adapter for SyncCore::SyncConflict items.
#pragma once

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "SyncTypes.h"

namespace tfm::qt {

/// @class SyncConflictModel
/// @brief Displays unresolved SyncCore conflicts and tracks interactive resolution.
class SyncConflictModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColPath{0};
    static constexpr int kColKind{1};
    static constexpr int kColLocalMtime{2};
    static constexpr int kColRemoteMtime{3};
    static constexpr int kColumnCount{4};

    /// @brief Construct an empty SyncConflictModel.
    /// @param[in] parent Optional Qt parent object.
    explicit SyncConflictModel(QObject* parent = nullptr);

    /// @brief Replace all conflict rows.
    /// @param[in] conflicts Unresolved conflicts from SyncEngine.
    void setConflicts(std::vector<tfm::sync::SyncConflict> conflicts);

    /// @brief Remove a resolved conflict row by index.
    /// @param[in] row Zero-based row index.
    /// @return True if row was valid and removed.
    [[nodiscard]] bool removeConflict(int row);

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
    std::vector<tfm::sync::SyncConflict> conflicts_{};
};

} // namespace tfm::qt
