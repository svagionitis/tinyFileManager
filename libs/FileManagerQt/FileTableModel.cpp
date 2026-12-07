/// @file FileTableModel.cpp
/// @brief Implementation of FileTableModel Qt6 adapter.
#include "FileTableModel.h"

#include <cstddef>
#include <cstdint>

#include <utility>
#include <vector>

#include <QString>

#include "FileValueObjects.h"

namespace tfm::qt {

namespace {

[[nodiscard]] QString kindToLabel(tfm::file::MediaFileKind kind) {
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
        case tfm::file::MediaFileKind::Other:
            return QStringLiteral("Other");
    }
    return QStringLiteral("Other");
}

} // namespace

FileTableModel::FileTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void FileTableModel::setEntries(std::vector<tfm::file::ScannedEntry> entries) {
    beginResetModel();
    entries_ = std::move(entries);
    endResetModel();
}

const tfm::file::ScannedEntry* FileTableModel::entryAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= entries_.size())) {
        return nullptr;
    }
    return &entries_[static_cast<std::size_t>(row)];
}

int FileTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(entries_.size());
}

int FileTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant FileTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const tfm::file::ScannedEntry* entry{entryAt(index.row())};
    if (entry == nullptr) {
        return {};
    }
    if ((role != Qt::DisplayRole) && (role != Qt::UserRole)) {
        return {};
    }

    switch (index.column()) {
        case kColPath:
            return QString::fromUtf8(entry->path.str().c_str(),
                                     static_cast<qsizetype>(entry->path.str().size()));
        case kColKind:
            return kindToLabel(entry->kind);
        case kColSize:
            return static_cast<qulonglong>(entry->stat.sizeBytes);
        case kColModified:
            return static_cast<qlonglong>(entry->stat.mtimeMs);
        default:
            return {};
    }
}

QVariant FileTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColPath:
            return QStringLiteral("Path");
        case kColKind:
            return QStringLiteral("Kind");
        case kColSize:
            return QStringLiteral("Size (B)");
        case kColModified:
            return QStringLiteral("Modified (ms)");
        default:
            return {};
    }
}

} // namespace tfm::qt
