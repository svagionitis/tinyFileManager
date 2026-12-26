/// @file MovieSetTreeModel.cpp
/// @brief Implementation of arena-backed 2-level Set -> Movie tree model.
#include "MovieSetTreeModel.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include <QString>

#include "MediaEntities.h"
#include "MovieSetGrouper.h"

namespace tfm::qt {

namespace {

[[nodiscard]] QString toQStr(const std::string& s) {
    return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size()));
}

} // namespace

MovieSetTreeModel::MovieSetTreeModel(QObject* parent) : QAbstractItemModel{parent} {}

void MovieSetTreeModel::setMovies(std::vector<tfm::media::Movie> movies,
                                  const std::vector<tfm::media::MovieSet>& existingSets) {
    beginResetModel();
    movies_ = std::move(movies);
    groups_ = tfm::media::MovieSetGrouper::groupMovies(movies_, existingSets);
    nodes_.clear();
    rootIndices_.clear();

    for (std::size_t sIdx{0U}; sIdx < groups_.size(); ++sIdx) {
        const std::size_t setNodeIdx{nodes_.size()};
        TreeNode setNode{};
        setNode.kind = SetNodeKind::Set;
        setNode.setIdx = static_cast<int>(sIdx);
        setNode.parentIdx = kNoParent;
        setNode.rowInParent = rootIndices_.size();
        nodes_.push_back(setNode);
        rootIndices_.push_back(setNodeIdx);

        const auto& mIdxs{groups_[sIdx].movieIndices};
        for (std::size_t mRow{0U}; mRow < mIdxs.size(); ++mRow) {
            const std::size_t mNodeIdx{nodes_.size()};
            TreeNode mNode{};
            mNode.kind = SetNodeKind::Movie;
            mNode.setIdx = static_cast<int>(sIdx);
            mNode.movieIdx = static_cast<int>(mIdxs[mRow]);
            mNode.parentIdx = setNodeIdx;
            mNode.rowInParent = mRow;
            nodes_.push_back(mNode);
            nodes_[setNodeIdx].children.push_back(mNodeIdx);
        }
    }
    endResetModel();
}

const MovieSetTreeModel::TreeNode* MovieSetTreeModel::nodeAt(
    const QModelIndex& idx) const noexcept {
    if (!idx.isValid()) {
        return nullptr;
    }
    const std::uintptr_t rawId{idx.internalId()};
    if (rawId == 0U) {
        return nullptr;
    }
    const std::size_t arenaIdx{static_cast<std::size_t>(rawId - 1U)};
    if (arenaIdx >= nodes_.size()) {
        return nullptr;
    }
    return &nodes_[arenaIdx];
}

SetNodeRef MovieSetTreeModel::nodeRefAt(const QModelIndex& idx) const noexcept {
    const TreeNode* node{nodeAt(idx)};
    if (node == nullptr) {
        return SetNodeRef{};
    }
    return SetNodeRef{node->kind, node->setIdx, node->movieIdx};
}

QModelIndex MovieSetTreeModel::index(int row, int column, const QModelIndex& parent) const {
    if (row < 0 || column < 0 || column >= kColumnCount) {
        return QModelIndex{};
    }
    if (!parent.isValid()) {
        if (static_cast<std::size_t>(row) >= rootIndices_.size()) {
            return QModelIndex{};
        }
        const std::size_t arenaIdx{rootIndices_[static_cast<std::size_t>(row)]};
        return createIndex(row, column, static_cast<quintptr>(arenaIdx + 1U));
    }
    const TreeNode* pNode{nodeAt(parent)};
    if (pNode == nullptr || static_cast<std::size_t>(row) >= pNode->children.size()) {
        return QModelIndex{};
    }
    const std::size_t arenaIdx{pNode->children[static_cast<std::size_t>(row)]};
    return createIndex(row, column, static_cast<quintptr>(arenaIdx + 1U));
}

QModelIndex MovieSetTreeModel::parent(const QModelIndex& child) const {
    const TreeNode* node{nodeAt(child)};
    if (node == nullptr || node->parentIdx == kNoParent || node->parentIdx >= nodes_.size()) {
        return QModelIndex{};
    }
    const TreeNode& pNode{nodes_[node->parentIdx]};
    return createIndex(static_cast<int>(pNode.rowInParent), 0,
                       static_cast<quintptr>(node->parentIdx + 1U));
}

int MovieSetTreeModel::rowCount(const QModelIndex& parent) const {
    if (parent.column() > 0) {
        return 0;
    }
    if (!parent.isValid()) {
        return static_cast<int>(rootIndices_.size());
    }
    const TreeNode* pNode{nodeAt(parent)};
    if (pNode == nullptr) {
        return 0;
    }
    return static_cast<int>(pNode->children.size());
}

int MovieSetTreeModel::columnCount(const QModelIndex&) const {
    return kColumnCount;
}

QVariant MovieSetTreeModel::data(const QModelIndex& idx, int role) const {
    if (role != Qt::DisplayRole) {
        return QVariant{};
    }
    const TreeNode* node{nodeAt(idx)};
    if (node == nullptr || node->setIdx < 0 ||
        static_cast<std::size_t>(node->setIdx) >= groups_.size()) {
        return QVariant{};
    }
    const tfm::media::MovieSetGroup& grp{groups_[static_cast<std::size_t>(node->setIdx)]};
    if (node->kind == SetNodeKind::Set) {
        switch (idx.column()) {
            case kColTitle:
                return toQStr(grp.set.name);
            case kColCount:
                return static_cast<int>(grp.movieIndices.size());
            default:
                return QVariant{};
        }
    }
    if (node->movieIdx < 0 || static_cast<std::size_t>(node->movieIdx) >= movies_.size()) {
        return QVariant{};
    }
    const tfm::media::Movie& m{movies_[static_cast<std::size_t>(node->movieIdx)]};
    switch (idx.column()) {
        case kColTitle:
            return toQStr(m.title);
        case kColYear:
            return m.year.has_value() ? QVariant{static_cast<int>(m.year->value())} : QVariant{};
        case kColRating:
            if (!m.ratings.empty() && m.ratings[0].score.has_value()) {
                return QString::number(static_cast<double>(m.ratings[0].score->value()), 'f', 1);
            }
            return QVariant{};
        case kColStatus: {
            QString s{m.watched ? QStringLiteral("Watched") : QStringLiteral("Unwatched")};
            if (m.lockData) {
                s += QStringLiteral(" [Locked]");
            }
            return s;
        }
        default:
            return QVariant{};
    }
}

QVariant MovieSetTreeModel::headerData(int section,
                                       Qt::Orientation orientation,
                                       int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant{};
    }
    switch (section) {
        case kColTitle:
            return QStringLiteral("Title");
        case kColYear:
            return QStringLiteral("Year");
        case kColCount:
            return QStringLiteral("Movies");
        case kColRating:
            return QStringLiteral("Rating");
        case kColStatus:
            return QStringLiteral("Status");
        default:
            return QVariant{};
    }
}

} // namespace tfm::qt
