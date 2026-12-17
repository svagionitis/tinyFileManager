/// @file MusicTableModel.cpp
/// @brief Implementation of MusicTableModel Qt6 adapter.
#include "MusicTableModel.h"

#include <cstddef>

#include <string>
#include <utility>
#include <vector>

#include <QString>
#include <QStringList>

#include "MediaBadgeFormatter.h"

namespace tfm::qt {

MusicTableModel::MusicTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void MusicTableModel::setSongs(std::vector<tfm::media::Song> songs) {
    beginResetModel();
    songs_ = std::move(songs);
    endResetModel();
}

const tfm::media::Song* MusicTableModel::songAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= songs_.size())) {
        return nullptr;
    }
    return &songs_[static_cast<std::size_t>(row)];
}

int MusicTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(songs_.size());
}

int MusicTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant MusicTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() ||
        ((role != Qt::DisplayRole) && (role != Qt::UserRole) && (role != kBadgesRole))) {
        return {};
    }
    const tfm::media::Song* song{songAt(index.row())};
    if (song == nullptr) {
        return {};
    }

    if (role == kBadgesRole) {
        if (index.column() != kColBadges) {
            return {};
        }
        QStringList list{};
        for (const tfm::media::MediaBadge& b :
             tfm::media::MediaBadgeFormatter::buildBadges(song->file.tech)) {
            list.push_back(QString::fromUtf8(b.label.c_str(), static_cast<qsizetype>(b.label.size())));
        }
        return list;
    }

    switch (index.column()) {
        case kColArtist:
            return QString::fromUtf8(song->artistName.c_str(),
                                     static_cast<qsizetype>(song->artistName.size()));
        case kColAlbum:
            return QString::fromUtf8(song->albumTitle.c_str(),
                                     static_cast<qsizetype>(song->albumTitle.size()));
        case kColTrack:
            return song->trackNumber.has_value()
                ? QVariant{static_cast<int>(song->trackNumber->value())}
                : QVariant{0};
        case kColTitle:
            return QString::fromUtf8(song->title.c_str(),
                                     static_cast<qsizetype>(song->title.size()));
        case kColDuration:
            return static_cast<int>(song->durationSec);
        case kColBadges: {
            const std::string s{tfm::media::MediaBadgeFormatter::formatBadgeSummary(song->file.tech)};
            if (!s.empty()) {
                return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size()));
            }
            return QStringLiteral("-");
        }
        default:
            return {};
    }
}

QVariant MusicTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColArtist:
            return QStringLiteral("Artist");
        case kColAlbum:
            return QStringLiteral("Album");
        case kColTrack:
            return QStringLiteral("Track");
        case kColTitle:
            return QStringLiteral("Title");
        case kColDuration:
            return QStringLiteral("Duration (s)");
        case kColBadges:
            return QStringLiteral("Badges");
        default:
            return {};
    }
}

} // namespace tfm::qt
