/// @file ArtworkChooserModel.h
/// @brief Qt6 QAbstractListModel for browsing and filtering ArtworkCandidate thumbnails.
#pragma once

#include <cstddef>

#include <optional>
#include <vector>

#include <QAbstractListModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "ArtworkCache.h"
#include "MediaValueObjects.h"
#include "ScraperTypes.h"

namespace tfm::qt {

/// @class ArtworkChooserModel
/// @brief Exposes ranked ArtworkCandidate items with LRU-cached thumbnail previews.
class ArtworkChooserModel final : public QAbstractListModel {
    Q_OBJECT

public:
    /// @brief Construct an empty ArtworkChooserModel.
    /// @param[in] cache Optional non-owning pointer to bounded ArtworkCache.
    /// @param[in] parent Optional Qt parent object.
    explicit ArtworkChooserModel(ArtworkCache* cache = nullptr, QObject* parent = nullptr);

    /// @brief Replace all artwork candidates and reapply any active kind filter.
    /// @param[in] candidates Ranked artwork candidates.
    void setCandidates(std::vector<tfm::scraper::ArtworkCandidate> candidates);

    /// @brief Filter visible items to a specific ArtworkKind (std::nullopt = show all).
    /// @param[in] kind Optional ArtworkKind filter.
    void setKindFilter(std::optional<tfm::media::ArtworkKind> kind);

    /// @brief Access a visible ArtworkCandidate by row index.
    /// @param[in] row Zero-based visible row index.
    /// @return Pointer to ArtworkCandidate or nullptr if out of range.
    [[nodiscard]] const tfm::scraper::ArtworkCandidate* candidateAt(int row) const noexcept;

    /// @copydoc QAbstractListModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractListModel::data
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;

private:
    void rebuildVisible();

    ArtworkCache* cache_{nullptr};
    std::vector<tfm::scraper::ArtworkCandidate> all_{};
    std::vector<std::size_t> visible_{};
    std::optional<tfm::media::ArtworkKind> kindFilter_{};
};

} // namespace tfm::qt
