/// @file ScrapeCandidateModel.cpp
/// @brief Implementation of ScrapeCandidateModel backed by bounded LRU ArtworkCache.
#include "ScrapeCandidateModel.h"

#include <cstddef>

#include <string>
#include <utility>
#include <vector>

#include <QList>
#include <QPixmap>
#include <QString>

namespace tfm::qt {

ScrapeCandidateModel::ScrapeCandidateModel(ArtworkCache* cache, QObject* parent)
    : QAbstractListModel{parent}, cache_{cache} {}

void ScrapeCandidateModel::setCandidates(std::vector<tfm::scraper::SearchResult> candidates) {
    beginResetModel();
    candidates_ = std::move(candidates);
    endResetModel();
}

void ScrapeCandidateModel::clear() {
    beginResetModel();
    candidates_.clear();
    endResetModel();
}

const tfm::scraper::SearchResult* ScrapeCandidateModel::candidateAt(int row) const noexcept {
    if (row < 0 || static_cast<std::size_t>(row) >= candidates_.size()) {
        return nullptr;
    }
    return &candidates_[static_cast<std::size_t>(row)];
}

void ScrapeCandidateModel::setPosterPixmap(const QString& posterUrl, const QPixmap& pixmap) {
    if (posterUrl.isEmpty() || pixmap.isNull()) {
        return;
    }
    const std::string key{posterUrl.toStdString()};
    if (cache_ != nullptr) {
        cache_->put(key, pixmap);
    }
    for (std::size_t i{0U}; i < candidates_.size(); ++i) {
        if (candidates_[i].posterUrl == key) {
            const QModelIndex idx{index(static_cast<int>(i), 0)};
            emit dataChanged(idx, idx, QList<int>{Qt::DecorationRole});
        }
    }
}

int ScrapeCandidateModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(candidates_.size());
}

QVariant ScrapeCandidateModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const tfm::scraper::SearchResult* cand{candidateAt(index.row())};
    if (cand == nullptr) {
        return {};
    }

    if (role == Qt::DecorationRole && cache_ != nullptr && !cand->posterUrl.empty()) {
        QPixmap pm{};
        if (cache_->get(cand->posterUrl, pm)) {
            return pm;
        }
        return {};
    }

    if (role == Qt::DisplayRole) {
        std::string label{cand->title};
        if (cand->year.has_value()) {
            label.append(" (");
            label.append(std::to_string(cand->year->value()));
            label.push_back(')');
        }
        if (cand->providerId.has_value()) {
            label.append(" [");
            label.append(cand->providerId->view());
            label.push_back(']');
        }
        if (cand->score.has_value()) {
            const int pct{static_cast<int>(cand->score->value() * 100.0F + 0.5F)};
            label.append(" ");
            label.append(std::to_string(pct));
            label.push_back('%');
        }
        return QString::fromUtf8(label.c_str(), static_cast<qsizetype>(label.size()));
    }

    if (role == kTitleRole) {
        return QString::fromUtf8(cand->title.c_str(), static_cast<qsizetype>(cand->title.size()));
    }
    if (role == kOriginalTitleRole) {
        return QString::fromUtf8(cand->originalTitle.c_str(),
                                 static_cast<qsizetype>(cand->originalTitle.size()));
    }
    if (role == kYearRole) {
        return cand->year.has_value() ? QVariant{static_cast<int>(cand->year->value())}
                                      : QVariant{0};
    }
    if (role == kOverviewRole) {
        return QString::fromUtf8(cand->overview.c_str(),
                                 static_cast<qsizetype>(cand->overview.size()));
    }
    if (role == kPosterUrlRole) {
        return QString::fromUtf8(cand->posterUrl.c_str(),
                                 static_cast<qsizetype>(cand->posterUrl.size()));
    }
    if (role == kProviderRole) {
        if (!cand->providerId.has_value()) {
            return QString{};
        }
        const std::string& slug{cand->providerId->str()};
        return QString::fromUtf8(slug.c_str(), static_cast<qsizetype>(slug.size()));
    }
    if (role == kExternalIdRole) {
        std::string ext{tfm::media::providerSlug(cand->externalId.provider)};
        ext.push_back(':');
        ext.append(cand->externalId.id);
        return QString::fromUtf8(ext.c_str(), static_cast<qsizetype>(ext.size()));
    }
    if (role == kScoreRole) {
        return cand->score.has_value() ? QVariant{static_cast<double>(cand->score->value())}
                                       : QVariant{0.5};
    }

    return {};
}

} // namespace tfm::qt
