/// @file TrailerTableModel.cpp
/// @brief Implementation of TrailerTableModel Qt6 adapter.
#include "TrailerTableModel.h"

#include <cstddef>

#include <utility>
#include <vector>

#include <QString>

namespace tfm::qt {

TrailerTableModel::TrailerTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void TrailerTableModel::setTrailers(std::vector<tfm::scraper::TrailerResult> trailers) {
    beginResetModel();
    trailers_ = std::move(trailers);
    endResetModel();
}

const tfm::scraper::TrailerResult* TrailerTableModel::trailerAt(int row) const noexcept {
    if (row < 0 || static_cast<std::size_t>(row) >= trailers_.size()) {
        return nullptr;
    }
    return &trailers_[static_cast<std::size_t>(row)];
}

int TrailerTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(trailers_.size());
}

int TrailerTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant TrailerTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const tfm::scraper::TrailerResult* tr{trailerAt(index.row())};
    if (tr == nullptr) {
        return {};
    }
    if (role == Qt::ToolTipRole) {
        return QString::fromUtf8(tr->url.c_str(), static_cast<qsizetype>(tr->url.size()));
    }
    if (role != Qt::DisplayRole && role != Qt::UserRole) {
        return {};
    }
    switch (index.column()) {
        case kColName:
            return QString::fromUtf8(tr->name.c_str(), static_cast<qsizetype>(tr->name.size()));
        case kColSite:
            return QString::fromUtf8(tr->site.c_str(), static_cast<qsizetype>(tr->site.size()));
        case kColQuality:
            return QString::fromUtf8(tr->quality.c_str(), static_cast<qsizetype>(tr->quality.size()));
        case kColLang:
            return QString::fromUtf8(tr->language.c_str(), static_cast<qsizetype>(tr->language.size()));
        case kColOfficial:
            return tr->official ? QStringLiteral("Yes") : QStringLiteral("No");
        default:
            return {};
    }
}

QVariant TrailerTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
        case kColName:
            return QStringLiteral("Title");
        case kColSite:
            return QStringLiteral("Site");
        case kColQuality:
            return QStringLiteral("Quality");
        case kColLang:
            return QStringLiteral("Lang");
        case kColOfficial:
            return QStringLiteral("Official");
        default:
            return {};
    }
}

} // namespace tfm::qt
