/// @file ScrapeCandidateModel.h
/// @brief Qt6 QAbstractListModel for browsing ranked SearchResult scrape candidates.
#pragma once

#include <vector>

#include <QAbstractListModel>
#include <QModelIndex>
#include <QObject>
#include <QPixmap>
#include <QString>
#include <QVariant>

#include "ArtworkCache.h"
#include "ScraperTypes.h"

namespace tfm::qt {

/// @class ScrapeCandidateModel
/// @brief Exposes ranked scraper SearchResult items with LRU-cached poster thumbnails.
class ScrapeCandidateModel final : public QAbstractListModel {
    Q_OBJECT

public:
    static constexpr int kTitleRole{Qt::UserRole + 1};
    static constexpr int kOriginalTitleRole{Qt::UserRole + 2};
    static constexpr int kYearRole{Qt::UserRole + 3};
    static constexpr int kOverviewRole{Qt::UserRole + 4};
    static constexpr int kPosterUrlRole{Qt::UserRole + 5};
    static constexpr int kProviderRole{Qt::UserRole + 6};
    static constexpr int kExternalIdRole{Qt::UserRole + 7};
    static constexpr int kScoreRole{Qt::UserRole + 8};

    /// @brief Construct an empty ScrapeCandidateModel.
    /// @param[in] cache Optional non-owning pointer to bounded ArtworkCache.
    /// @param[in] parent Optional Qt parent object.
    explicit ScrapeCandidateModel(ArtworkCache* cache = nullptr, QObject* parent = nullptr);

    /// @brief Replace all search candidates.
    /// @param[in] candidates Ranked SearchResult items.
    void setCandidates(std::vector<tfm::scraper::SearchResult> candidates);

    /// @brief Clear all search candidates.
    void clear();

    /// @brief Access a SearchResult by row index.
    /// @param[in] row Zero-based row index.
    /// @return Pointer to SearchResult or nullptr if out of range.
    [[nodiscard]] const tfm::scraper::SearchResult* candidateAt(int row) const noexcept;

    /// @brief Cache a downloaded poster pixmap and refresh matching rows.
    /// @param[in] posterUrl Candidate poster URL key.
    /// @param[in] pixmap Decoded poster thumbnail.
    void setPosterPixmap(const QString& posterUrl, const QPixmap& pixmap);

    /// @copydoc QAbstractListModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractListModel::data
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;

private:
    ArtworkCache* cache_{nullptr};
    std::vector<tfm::scraper::SearchResult> candidates_{};
};

} // namespace tfm::qt
