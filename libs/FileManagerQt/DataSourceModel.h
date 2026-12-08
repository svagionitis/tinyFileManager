/// @file DataSourceModel.h
/// @brief Qt6 QAbstractTableModel adapter for MediaCore::DataSourceRegistry.
#pragma once

#include <cstdint>

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "DataSourceRegistry.h"

namespace tfm::qt {

/// @class DataSourceModel
/// @brief Exposes configured multi-source scan roots with enable/disable checkboxes.
class DataSourceModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColEnabled{0};
    static constexpr int kColKind{1};
    static constexpr int kColPath{2};
    static constexpr int kColItems{3};
    static constexpr int kColumnCount{4};

    /// @brief Construct an empty DataSourceModel.
    /// @param[in] parent Optional Qt parent object.
    explicit DataSourceModel(QObject* parent = nullptr);

    /// @brief Replace model rows with a fresh registry snapshot.
    /// @param[in] items Current ManagedDataSource entries.
    void setSources(std::vector<tfm::media::ManagedDataSource> items);

    /// @brief Retrieve the MediaId at a given row (invalid if out of bounds).
    /// @param[in] row Zero-based row index.
    /// @return MediaId for the row.
    [[nodiscard]] tfm::media::MediaId idAt(int row) const noexcept;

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
    std::vector<tfm::media::ManagedDataSource> items_{};
};

} // namespace tfm::qt
