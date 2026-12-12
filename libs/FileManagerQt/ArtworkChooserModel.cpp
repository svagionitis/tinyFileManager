/// @file ArtworkChooserModel.cpp
/// @brief Implementation of ArtworkChooserModel Qt6 adapter backed by ArtworkCache.
#include "ArtworkChooserModel.h"

#include <cstddef>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QPixmap>
#include <QString>

#include "ArtworkDownloader.h"

namespace tfm::qt {

ArtworkChooserModel::ArtworkChooserModel(ArtworkCache* cache, QObject* parent)
    : QAbstractListModel{parent}, cache_{cache} {}

void ArtworkChooserModel::setCandidates(std::vector<tfm::scraper::ArtworkCandidate> candidates) {
    beginResetModel();
    all_ = std::move(candidates);
    rebuildVisible();
    endResetModel();
}

void ArtworkChooserModel::setKindFilter(std::optional<tfm::media::ArtworkKind> kind) {
    beginResetModel();
    kindFilter_ = kind;
    rebuildVisible();
    endResetModel();
}

void ArtworkChooserModel::rebuildVisible() {
    visible_.clear();
    for (std::size_t i{0U}; i < all_.size(); ++i) {
        if (!kindFilter_.has_value() || all_[i].kind == *kindFilter_) {
            visible_.push_back(i);
        }
    }
}

const tfm::scraper::ArtworkCandidate* ArtworkChooserModel::candidateAt(int row) const noexcept {
    if (row < 0 || static_cast<std::size_t>(row) >= visible_.size()) {
        return nullptr;
    }
    return &all_[visible_[static_cast<std::size_t>(row)]];
}

int ArtworkChooserModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(visible_.size());
}

QVariant ArtworkChooserModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const tfm::scraper::ArtworkCandidate* cand{candidateAt(index.row())};
    if (cand == nullptr) {
        return {};
    }

    if (role == Qt::DecorationRole && cache_ != nullptr) {
        const std::string& key{cand->previewUrl.empty() ? cand->url : cand->previewUrl};
        QPixmap pm{};
        if (cache_->get(key, pm)) {
            return pm;
        }
        return {};
    }

    if (role == Qt::ToolTipRole) {
        return QString::fromUtf8(cand->url.c_str(), static_cast<qsizetype>(cand->url.size()));
    }

    if (role == Qt::DisplayRole) {
        const std::string_view kindSlug{tfm::scraper::ArtworkDownloader::artworkKindSlug(cand->kind)};
        std::string caption{kindSlug};
        if (cand->width > 0U && cand->height > 0U) {
            caption.append(" ");
            caption.append(std::to_string(cand->width));
            caption.push_back('x');
            caption.append(std::to_string(cand->height));
        }
        if (!cand->language.empty()) {
            caption.append(" [");
            caption.append(cand->language);
            caption.push_back(']');
        }
        if (cand->providerId.has_value()) {
            caption.append(" (");
            caption.append(cand->providerId->view());
            caption.push_back(')');
        }
        return QString::fromUtf8(caption.c_str(), static_cast<qsizetype>(caption.size()));
    }

    return {};
}

} // namespace tfm::qt
