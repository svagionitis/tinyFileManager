/// @file SubtitleTableModel.cpp
/// @brief Implementation of SubtitleTableModel for Qt6 subtitle picker views.
#include "SubtitleTableModel.h"

#include <cstddef>
#include <utility>
#include <vector>

#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QVariant>

#include "ScraperTypes.h"

namespace tfm::qt {

SubtitleTableModel::SubtitleTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void SubtitleTableModel::setResults(std::vector<tfm::scraper::SubtitleResult> subs) {
    beginResetModel();
    rows_ = std::move(subs);
    endResetModel();
}

void SubtitleTableModel::clear() {
    beginResetModel();
    rows_.clear();
    endResetModel();
}

const tfm::scraper::SubtitleResult* SubtitleTableModel::at(int row) const noexcept {
    if (row < 0 || static_cast<std::size_t>(row) >= rows_.size()) {
        return nullptr;
    }
    return &rows_[static_cast<std::size_t>(row)];
}

int SubtitleTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int SubtitleTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : kColCount;
}

QVariant SubtitleTableModel::data(const QModelIndex& idx, int role) const {
    if (!idx.isValid() || role != Qt::DisplayRole || idx.row() < 0 ||
        static_cast<std::size_t>(idx.row()) >= rows_.size()) {
        return QVariant{};
    }
    const tfm::scraper::SubtitleResult& r{rows_[static_cast<std::size_t>(idx.row())]};
    switch (idx.column()) {
        case kColMatch:
            return r.hashMatched ? QStringLiteral("HASH") : QStringLiteral("NAME");
        case kColLang:
            return QString::fromUtf8(r.language.view().data(),
                                     static_cast<int>(r.language.view().size()));
        case kColRelease:
            return QString::fromUtf8(r.releaseName.c_str());
        case kColFlags: {
            QStringList flags{};
            if (r.hearingImpaired) {
                flags.append(QStringLiteral("HI"));
            }
            if (r.trustedUploader) {
                flags.append(QStringLiteral("Trusted"));
            }
            if (r.aiTranslated) {
                flags.append(QStringLiteral("AI"));
            }
            return flags.join(QStringLiteral(", "));
        }
        case kColFps:
            return (r.fps > 0.0F) ? QString::number(static_cast<double>(r.fps), 'f', 3)
                                  : QStringLiteral("-");
        case kColDownloads:
            return static_cast<qulonglong>(r.downloadCount);
        default:
            return QVariant{};
    }
}

QVariant SubtitleTableModel::headerData(int section,
                                        Qt::Orientation orientation,
                                        int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant{};
    }
    switch (section) {
        case kColMatch:
            return QStringLiteral("Match");
        case kColLang:
            return QStringLiteral("Lang");
        case kColRelease:
            return QStringLiteral("Release");
        case kColFlags:
            return QStringLiteral("Flags");
        case kColFps:
            return QStringLiteral("FPS");
        case kColDownloads:
            return QStringLiteral("Downloads");
        default:
            return QVariant{};
    }
}

} // namespace tfm::qt
