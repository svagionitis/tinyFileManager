/// @file SubtitleTableModel.h
/// @brief Tier 2 Qt6 table model exposing ranked subtitle search candidates.
#pragma once

#include <cstddef>
#include <vector>

#include <QAbstractTableModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "ScraperTypes.h"

namespace tfm::qt {

/// @class SubtitleTableModel
/// @brief Read-only QAbstractTableModel displaying VLsub-style subtitle candidates and badges.
class SubtitleTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    static constexpr int kColMatch{0};
    static constexpr int kColLang{1};
    static constexpr int kColRelease{2};
    static constexpr int kColFlags{3};
    static constexpr int kColFps{4};
    static constexpr int kColDownloads{5};
    static constexpr int kColCount{6};

    /// @brief Construct an empty SubtitleTableModel.
    /// @param[in] parent Optional Qt parent object.
    explicit SubtitleTableModel(QObject* parent = nullptr);

    /// @brief Replace all rows with a newly ranked candidate list.
    /// @param[in] subs Ranked SubtitleResult entries.
    void setResults(std::vector<tfm::scraper::SubtitleResult> subs);

    /// @brief Clear all rows.
    void clear();

    /// @brief Retrieve a candidate by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to SubtitleResult, or nullptr if out of range.
    [[nodiscard]] const tfm::scraper::SubtitleResult* at(int row) const noexcept;

    /// @copydoc QAbstractTableModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractTableModel::columnCount
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractTableModel::data
    [[nodiscard]] QVariant data(const QModelIndex& idx,
                                int role = Qt::DisplayRole) const override;

    /// @copydoc QAbstractTableModel::headerData
    [[nodiscard]] QVariant headerData(int section,
                                      Qt::Orientation orientation,
                                      int role = Qt::DisplayRole) const override;

private:
    std::vector<tfm::scraper::SubtitleResult> rows_{};
};

} // namespace tfm::qt
