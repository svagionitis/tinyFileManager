/// @file MediaFilesModel.cpp
/// @brief Implementation of MediaFilesModel Qt6 adapter with human-readable Size and Modified.
#include "MediaFilesModel.h"

#include <cstddef>

#include <string>
#include <utility>
#include <vector>

#include <QString>
#include <QStringList>

#include "DisplayFormat.h"
#include "FileValueObjects.h"
#include "MediaBadgeFormatter.h"

namespace tfm::qt {

namespace {

[[nodiscard]] QString mediaKindLabel(tfm::file::MediaFileKind kind) {
    switch (kind) {
        case tfm::file::MediaFileKind::Video:
            return QStringLiteral("Video");
        case tfm::file::MediaFileKind::Audio:
            return QStringLiteral("Audio");
        case tfm::file::MediaFileKind::Subtitle:
            return QStringLiteral("Subtitle");
        case tfm::file::MediaFileKind::Artwork:
            return QStringLiteral("Artwork");
        case tfm::file::MediaFileKind::Nfo:
            return QStringLiteral("NFO");
        case tfm::file::MediaFileKind::Trailer:
            return QStringLiteral("Trailer");
        case tfm::file::MediaFileKind::Sample:
            return QStringLiteral("Sample");
        case tfm::file::MediaFileKind::Document:
            return QStringLiteral("Document");
        case tfm::file::MediaFileKind::Archive:
            return QStringLiteral("Archive");
        case tfm::file::MediaFileKind::Extra:
            return QStringLiteral("Extra");
        case tfm::file::MediaFileKind::Lyrics:
            return QStringLiteral("Lyrics");
        case tfm::file::MediaFileKind::CueSheet:
            return QStringLiteral("Cue/Log");
        case tfm::file::MediaFileKind::DiscStructure:
            return QStringLiteral("Disc");
        case tfm::file::MediaFileKind::Other:
            return QStringLiteral("Other");
    }
    return QStringLiteral("Other");
}

} // namespace

MediaFilesModel::MediaFilesModel(QObject* parent) : QAbstractTableModel{parent} {}

void MediaFilesModel::setFiles(std::vector<tfm::media::MediaFile> files) {
    beginResetModel();
    files_ = std::move(files);
    endResetModel();
}

int MediaFilesModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(files_.size());
}

int MediaFilesModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant MediaFilesModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (index.row() < 0) ||
        (static_cast<std::size_t>(index.row()) >= files_.size())) {
        return {};
    }
    const tfm::media::MediaFile& mf{files_[static_cast<std::size_t>(index.row())]};

    if (role == Qt::UserRole) {
        switch (index.column()) {
            case kColKind:
                return mediaKindLabel(mf.kind);
            case kColPath:
                return QString::fromUtf8(mf.relativePath.c_str(),
                                         static_cast<qsizetype>(mf.relativePath.size()));
            case kColSize:
                return static_cast<qulonglong>(mf.size.value());
            case kColModified:
                return static_cast<qlonglong>(mf.mtime.value());
            case kColBadges: {
                const std::string s{tfm::media::MediaBadgeFormatter::formatBadgeSummary(mf.tech)};
                return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size()));
            }
            default:
                return {};
        }
    }
    if (role == kBadgesRole) {
        if (index.column() != kColBadges) {
            return {};
        }
        QStringList list{};
        for (const tfm::media::MediaBadge& b : tfm::media::MediaBadgeFormatter::buildBadges(mf.tech)) {
            list.push_back(QString::fromUtf8(b.label.c_str(), static_cast<qsizetype>(b.label.size())));
        }
        return list;
    }
    if (role != Qt::DisplayRole) {
        return {};
    }

    switch (index.column()) {
        case kColKind:
            return mediaKindLabel(mf.kind);
        case kColPath:
            return QString::fromUtf8(mf.relativePath.c_str(),
                                     static_cast<qsizetype>(mf.relativePath.size()));
        case kColSize: {
            const std::string sz{tfm::file::formatFileSize(mf.size.value())};
            return QString::fromUtf8(sz.c_str(), static_cast<qsizetype>(sz.size()));
        }
        case kColModified: {
            const std::string dt{
                tfm::file::formatEpochMs(mf.mtime.value(), tfm::file::TimeZoneMode::Local)};
            return QString::fromUtf8(dt.c_str(), static_cast<qsizetype>(dt.size()));
        }
        case kColBadges: {
            const std::string s{tfm::media::MediaBadgeFormatter::formatBadgeSummary(mf.tech)};
            return s.empty() ? QStringLiteral("-")
                             : QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size()));
        }
        default:
            return {};
    }
}

QVariant MediaFilesModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColKind:
            return QStringLiteral("Kind");
        case kColPath:
            return QStringLiteral("Path");
        case kColSize:
            return QStringLiteral("Size");
        case kColModified:
            return QStringLiteral("Modified");
        case kColBadges:
            return QStringLiteral("Badges");
        default:
            return {};
    }
}

} // namespace tfm::qt
