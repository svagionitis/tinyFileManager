/// @file MovieSetTreeModel.h
/// @brief Hierarchical Qt6 QAbstractItemModel (MovieSet -> Movies) with zero raw new/delete.
#pragma once

#include <cstddef>
#include <cstdint>

#include <vector>

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QObject>
#include <QVariant>

#include "MediaEntities.h"
#include "MovieSetGrouper.h"

namespace tfm::qt {

/// @enum SetNodeKind
/// @brief Discriminator for rows inside MovieSetTreeModel.
enum class SetNodeKind : std::uint8_t {
    Invalid = 0U,
    Set,
    Movie
};

/// @struct SetNodeRef
/// @brief Value-safe handle mapping a QModelIndex back to (setIdx, movieIdx).
struct SetNodeRef final {
    SetNodeKind kind{SetNodeKind::Invalid};
    int setIdx{-1};
    int movieIdx{-1};
};

/// @class MovieSetTreeModel
/// @brief Arena-backed 2-level Set -> Movie tree model (companion to MovieTableModel).
class MovieSetTreeModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    static constexpr int kColTitle{0};
    static constexpr int kColYear{1};
    static constexpr int kColCount{2};
    static constexpr int kColRating{3};
    static constexpr int kColStatus{4};
    static constexpr int kColumnCount{5};

    /// @brief Construct an empty MovieSetTreeModel.
    explicit MovieSetTreeModel(QObject* parent = nullptr);

    /// @brief Rebuild the contiguous node arena from movies and optional existing sets.
    void setMovies(std::vector<tfm::media::Movie> movies,
                   const std::vector<tfm::media::MovieSet>& existingSets = {});

    /// @brief Access the full movie list stored in the model.
    [[nodiscard]] const std::vector<tfm::media::Movie>& movies() const noexcept { return movies_; }

    /// @brief Access the grouped MovieSetGroup list stored in the model.
    [[nodiscard]] const std::vector<tfm::media::MovieSetGroup>& groups() const noexcept {
        return groups_;
    }

    /// @brief Resolve a QModelIndex to its logical (Set / Movie) indices.
    [[nodiscard]] SetNodeRef nodeRefAt(const QModelIndex& idx) const noexcept;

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
        SetNodeKind kind{SetNodeKind::Invalid};
        int setIdx{-1};
        int movieIdx{-1};
        std::size_t parentIdx{kNoParent};
        std::size_t rowInParent{0U};
        std::vector<std::size_t> children{};
    };

    static constexpr std::size_t kNoParent{static_cast<std::size_t>(-1)};

    [[nodiscard]] const TreeNode* nodeAt(const QModelIndex& idx) const noexcept;

    std::vector<tfm::media::Movie> movies_{};
    std::vector<tfm::media::MovieSetGroup> groups_{};
    std::vector<TreeNode> nodes_{};
    std::vector<std::size_t> rootIndices_{};
};

} // namespace tfm::qt
