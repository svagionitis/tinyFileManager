/// @file TvShowTreeModel.cpp
/// @brief Implementation of arena-backed hierarchical TvShowTreeModel (Show -> Season -> Episode).
#include "TvShowTreeModel.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

namespace {

[[nodiscard]] QString toQStr(const std::string& text) {
    return QString::fromUtf8(text.c_str(), static_cast<qsizetype>(text.size()));
}

} // namespace

TvShowTreeModel::TvShowTreeModel(QObject* parent)
    : QAbstractItemModel{parent} {}

void TvShowTreeModel::setShows(std::vector<tfm::media::TvShow> shows) {
    beginResetModel();
    shows_ = std::move(shows);
    nodes_.clear();
    rootIndices_.clear();

    for (std::size_t si{0U}; si < shows_.size(); ++si) {
        const tfm::media::TvShow& show{shows_[si]};
        const std::size_t showNodeIdx{nodes_.size()};
        TreeNode showNode{};
        showNode.kind = TvNodeKind::Show;
        showNode.showIdx = static_cast<int>(si);
        showNode.rowInParent = rootIndices_.size();
        nodes_.push_back(std::move(showNode));
        rootIndices_.push_back(showNodeIdx);

        for (std::size_t sei{0U}; sei < show.seasons.size(); ++sei) {
            const tfm::media::Season& season{show.seasons[sei]};
            const std::size_t seasonNodeIdx{nodes_.size()};
            TreeNode seasonNode{};
            seasonNode.kind = TvNodeKind::Season;
            seasonNode.showIdx = static_cast<int>(si);
            seasonNode.seasonIdx = static_cast<int>(sei);
            seasonNode.parentIdx = showNodeIdx;
            seasonNode.rowInParent = nodes_[showNodeIdx].children.size();
            nodes_.push_back(std::move(seasonNode));
            nodes_[showNodeIdx].children.push_back(seasonNodeIdx);

            for (std::size_t ei{0U}; ei < season.episodes.size(); ++ei) {
                const std::size_t epNodeIdx{nodes_.size()};
                TreeNode epNode{};
                epNode.kind = TvNodeKind::Episode;
                epNode.showIdx = static_cast<int>(si);
                epNode.seasonIdx = static_cast<int>(sei);
                epNode.epIdx = static_cast<int>(ei);
                epNode.parentIdx = seasonNodeIdx;
                epNode.rowInParent = nodes_[seasonNodeIdx].children.size();
                nodes_.push_back(std::move(epNode));
                nodes_[seasonNodeIdx].children.push_back(epNodeIdx);
            }
        }
    }
    endResetModel();
}

const TvShowTreeModel::TreeNode* TvShowTreeModel::nodeAt(const QModelIndex& idx) const noexcept {
    if (!idx.isValid()) {
        return nullptr;
    }
    const quintptr rawId{idx.internalId()};
    if (rawId == 0U) {
        return nullptr;
    }
    const std::size_t nodeIdx{static_cast<std::size_t>(rawId - 1U)};
    if (nodeIdx >= nodes_.size()) {
        return nullptr;
    }
    return &nodes_[nodeIdx];
}

TvNodeRef TvShowTreeModel::nodeRefAt(const QModelIndex& idx) const noexcept {
    const TreeNode* node{nodeAt(idx)};
    if (node == nullptr) {
        return {};
    }
    return TvNodeRef{node->kind, node->showIdx, node->seasonIdx, node->epIdx};
}

QModelIndex TvShowTreeModel::index(int row, int column, const QModelIndex& parent) const {
    if ((row < 0) || (column < 0) || (column >= kColumnCount)) {
        return {};
    }
    if (!parent.isValid()) {
        if (static_cast<std::size_t>(row) >= rootIndices_.size()) {
            return {};
        }
        const std::size_t nodeIdx{rootIndices_[static_cast<std::size_t>(row)]};
        return createIndex(row, column, static_cast<quintptr>(nodeIdx + 1U));
    }
    const TreeNode* pNode{nodeAt(parent)};
    if ((pNode == nullptr) || (static_cast<std::size_t>(row) >= pNode->children.size())) {
        return {};
    }
    const std::size_t childIdx{pNode->children[static_cast<std::size_t>(row)]};
    return createIndex(row, column, static_cast<quintptr>(childIdx + 1U));
}

QModelIndex TvShowTreeModel::parent(const QModelIndex& child) const {
    const TreeNode* node{nodeAt(child)};
    if ((node == nullptr) || (node->parentIdx == kNoParent) || (node->parentIdx >= nodes_.size())) {
        return {};
    }
    const TreeNode& pNode{nodes_[node->parentIdx]};
    return createIndex(static_cast<int>(pNode.rowInParent), 0,
                       static_cast<quintptr>(node->parentIdx + 1U));
}

int TvShowTreeModel::rowCount(const QModelIndex& parent) const {
    if (parent.column() > 0) {
        return 0;
    }
    if (!parent.isValid()) {
        return static_cast<int>(rootIndices_.size());
    }
    const TreeNode* pNode{nodeAt(parent)};
    return (pNode == nullptr) ? 0 : static_cast<int>(pNode->children.size());
}

int TvShowTreeModel::columnCount(const QModelIndex&) const {
    return kColumnCount;
}

QVariant TvShowTreeModel::data(const QModelIndex& idx, int role) const {
    if (role != Qt::DisplayRole) {
        return {};
    }
    const TreeNode* node{nodeAt(idx)};
    if ((node == nullptr) || (node->showIdx < 0) ||
        (static_cast<std::size_t>(node->showIdx) >= shows_.size())) {
        return {};
    }
    const tfm::media::TvShow& show{shows_[static_cast<std::size_t>(node->showIdx)]};

    if (node->kind == TvNodeKind::Show) {
        std::size_t totalEps{0U};
        for (const tfm::media::Season& s : show.seasons) {
            totalEps += s.episodes.size();
        }
        switch (idx.column()) {
            case kColTitle:
                return toQStr(show.title);
            case kColDate:
                return show.year.has_value() ? QVariant{show.year->value()} : QVariant{};
            case kColSeasons:
                return static_cast<int>(show.seasons.size());
            case kColEpisodes:
                return static_cast<int>(totalEps);
            case kColStatus:
                return toQStr(show.status);
            default:
                return {};
        }
    }

    if ((node->seasonIdx < 0) || (static_cast<std::size_t>(node->seasonIdx) >= show.seasons.size())) {
        return {};
    }
    const tfm::media::Season& season{show.seasons[static_cast<std::size_t>(node->seasonIdx)]};

    if (node->kind == TvNodeKind::Season) {
        int watchedCount{0};
        for (const tfm::media::Episode& ep : season.episodes) {
            if (ep.watched) {
                ++watchedCount;
            }
        }
        switch (idx.column()) {
            case kColTitle:
                if (!season.name.empty()) {
                    return toQStr(season.name);
                }
                if (season.seasonNumber == 0U) {
                    return QStringLiteral("Specials");
                }
                return QStringLiteral("Season %1").arg(season.seasonNumber, 2, 10, QLatin1Char{'0'});
            case kColEpisodes:
                return static_cast<int>(season.episodes.size());
            case kColStatus:
                return QStringLiteral("%1/%2").arg(watchedCount).arg(season.episodes.size());
            default:
                return {};
        }
    }

    if ((node->epIdx < 0) || (static_cast<std::size_t>(node->epIdx) >= season.episodes.size())) {
        return {};
    }
    const tfm::media::Episode& ep{season.episodes[static_cast<std::size_t>(node->epIdx)]};

    switch (idx.column()) {
        case kColTitle:
            return QStringLiteral("S%1E%2 - %3")
                .arg(ep.seasonNumber, 2, 10, QLatin1Char{'0'})
                .arg(ep.episodeNumber, 2, 10, QLatin1Char{'0'})
                .arg(toQStr(ep.title));
        case kColDate:
            return toQStr(ep.aired);
        case kColStatus:
            if (ep.files.empty()) {
                return QStringLiteral("Missing");
            }
            return ep.watched ? QStringLiteral("Watched") : QStringLiteral("Unwatched");
        default:
            return {};
    }
}

QVariant TvShowTreeModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColTitle:
            return QStringLiteral("Title");
        case kColDate:
            return QStringLiteral("Year / Aired");
        case kColSeasons:
            return QStringLiteral("Seasons");
        case kColEpisodes:
            return QStringLiteral("Episodes");
        case kColStatus:
            return QStringLiteral("Status / Watched");
        default:
            return {};
    }
}

} // namespace tfm::qt
