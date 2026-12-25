/// @file TvShowTreeModel.h
/// @brief Hierarchical Qt6 QAbstractItemModel (Show -> Season -> Episode) with zero raw new/delete.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaEntities.h"

namespace tfm::qt {

/// @enum TvNodeKind
/// @brief Discriminator for rows inside TvShowTreeModel.
enum class TvNodeKind : std::uint8_t {
    Invalid = 0U,
    Show,
    Season,
    Episode
};

/// @struct TvNodeRef
/// @brief Value-safe handle mapping a QModelIndex back to (showIdx, seasonIdx, epIdx).
struct TvNodeRef final {
    TvNodeKind kind{TvNodeKind::Invalid};
    int showIdx{-1};
    int seasonIdx{-1};
    int epIdx{-1};
};

/// @class TvShowTreeModel
/// @brief Arena-backed 3-level Show -> Season -> Episode tree model (companion to TvShowTableModel).
class TvShowTreeModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    static constexpr int kColTitle{0};
    static constexpr int kColDate{1};
    static constexpr int kColSeasons{2};
    static constexpr int kColEpisodes{3};
    static constexpr int kColStatus{4};
    static constexpr int kColumnCount{5};

    /// @brief Construct an empty TvShowTreeModel.
    explicit TvShowTreeModel(QObject* parent = nullptr);

    /// @brief Replace all TV shows and rebuild the contiguous node arena.
    void setShows(std::vector<tfm::media::TvShow> shows);

    /// @brief Access the full TV show list stored in the model.
    [[nodiscard]] const std::vector<tfm::media::TvShow>& shows() const noexcept { return shows_; }

    /// @brief Resolve a QModelIndex to its logical (Show / Season / Episode) indices.
    [[nodiscard]] TvNodeRef nodeRefAt(const QModelIndex& idx) const noexcept;

    /// @copydoc QAbstractItemModel::index
    [[nodiscard]] QModelIndex index(int row,
                                    int column,
                                    const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractItemModel::parent
    [[nodiscard]] QModelIndex parent(const QModelIndex& child) const override;

    /// @copydoc QAbstractItemModel::rowCount
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractItemModel::columnCount
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex{}) const override;

    /// @copydoc QAbstractItemModel::data
    [[nodiscard]] QVariant data(const QModelIndex& idx,
                                int role = Qt::DisplayRole) const override;

    /// @copydoc QAbstractItemModel::headerData
    [[nodiscard]] QVariant headerData(int section,
                                      Qt::Orientation orientation,
                                      int role = Qt::DisplayRole) const override;

private:
    struct TreeNode final {
        TvNodeKind kind{TvNodeKind::Invalid};
        int showIdx{-1};
        int seasonIdx{-1};
        int epIdx{-1};
        std::size_t parentIdx{kNoParent};
        std::size_t rowInParent{0U};
        std::vector<std::size_t> children{};
    };

    static constexpr std::size_t kNoParent{static_cast<std::size_t>(-1)};

    [[nodiscard]] const TreeNode* nodeAt(const QModelIndex& idx) const noexcept;

    std::vector<tfm::media::TvShow> shows_{};
    std::vector<TreeNode> nodes_{};
    std::vector<std::size_t> rootIndices_{};
};

} // namespace tfm::qt
