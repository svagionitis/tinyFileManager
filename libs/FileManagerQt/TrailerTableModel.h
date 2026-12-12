/// @file TrailerTableModel.h
/// @brief Qt6 QAbstractTableModel displaying scraped TrailerResult candidates.
#pragma once

#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "ScraperTypes.h"

namespace tfm::qt {

/// @class TrailerTableModel
/// @brief Exposes ranked TrailerResult rows to Qt table views.
class TrailerTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColName{0};
    static constexpr int kColSite{1};
    static constexpr int kColQuality{2};
    static constexpr int kColLang{3};
    static constexpr int kColOfficial{4};
    static constexpr int kColumnCount{5};

    /// @brief Construct an empty TrailerTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit TrailerTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a new list of trailer candidates.
    /// @param[in] trailers Ranked trailer candidates.
    void setTrailers(std::vector<tfm::scraper::TrailerResult> trailers);

    /// @brief Access a trailer candidate by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to TrailerResult or nullptr if out of range.
    [[nodiscard]] const tfm::scraper::TrailerResult* trailerAt(int row) const noexcept;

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
    std::vector<tfm::scraper::TrailerResult> trailers_{};
};

} // namespace tfm::qt
