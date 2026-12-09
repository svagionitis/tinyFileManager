/// @file DuplicateTreeModel.cpp
/// @brief Implementation of two-level DuplicateTreeModel for Qt6 views.
#include "DuplicateTreeModel.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <vector>

#include <QModelIndex>
#include <QString>
#include <QVariant>

#include "DisplayFormat.h"
#include "ExactDuplicateFinder.h"
#include "MediaDuplicateFinder.h"

namespace tfm::qt {

namespace {

[[nodiscard]] QString formatMatchReasons(std::uint8_t mask) {
    QStringList parts{};
    if (tfm::media::hasReason(mask, tfm::media::MatchReason::VideoPerceptual)) {
        parts.append(QStringLiteral("Video FP"));
    }
    if (tfm::media::hasReason(mask, tfm::media::MatchReason::AudioPerceptual)) {
        parts.append(QStringLiteral("Audio FP"));
    }
    if (tfm::media::hasReason(mask, tfm::media::MatchReason::ExternalId)) {
        parts.append(QStringLiteral("External ID"));
    }
    if (tfm::media::hasReason(mask, tfm::media::MatchReason::EpisodeNumber)) {
        parts.append(QStringLiteral("Episode S/E"));
    }
    if (tfm::media::hasReason(mask, tfm::media::MatchReason::TitleAndDuration)) {
        parts.append(QStringLiteral("Title+Duration"));
    }
    return parts.join(QStringLiteral(", "));
}

[[nodiscard]] QString formatTechSummary(const tfm::media::MediaDupCandidate& cand) {
    if (cand.kind == tfm::media::MediaDupKind::Video) {
        QStringList parts{};
        if (cand.tech.width > 0U && cand.tech.height > 0U) {
            parts.append(QStringLiteral("%1x%2").arg(cand.tech.width).arg(cand.tech.height));
        }
        if (!cand.tech.videoCodec.empty()) {
            parts.append(QString::fromUtf8(cand.tech.videoCodec.c_str()));
        }
        if (cand.tech.audioChannels > 0U) {
            parts.append(QStringLiteral("%1ch").arg(cand.tech.audioChannels));
        }
        return parts.join(QStringLiteral(" "));
    }

    QStringList parts{};
    if (!cand.tech.audioCodec.empty()) {
        parts.append(QString::fromUtf8(cand.tech.audioCodec.c_str()));
    }
    if (cand.tech.bitrateKbps > 0U) {
        parts.append(QStringLiteral("%1 kbps").arg(cand.tech.bitrateKbps));
    }
    if (cand.tech.sampleRateHz > 0U) {
        parts.append(QStringLiteral("%1 Hz").arg(cand.tech.sampleRateHz));
    }
    return parts.join(QStringLiteral(" "));
}

} // namespace

DuplicateTreeModel::DuplicateTreeModel(QObject* parent) : QAbstractItemModel{parent} {}

void DuplicateTreeModel::setExactReport(const tfm::file::ExactDupReport& report) {
    beginResetModel();
    groups_.clear();
    groups_.reserve(report.groups.size());

    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::file::ExactDupGroup& src{report.groups[g]};
        DupGroupNode node{};
        node.title = QStringLiteral("Group #%1 (Exact, %2 copies)")
                         .arg(static_cast<qulonglong>(g + 1U))
                         .arg(static_cast<qulonglong>(src.items.size()));
        node.reclaimableBytes = src.wastedBytes();
        node.sizeText = QString::fromStdString(
            tfm::file::formatFileSize(node.reclaimableBytes));
        node.confidenceText = QStringLiteral("100%");
        node.reasonText = src.byteVerified ? QStringLiteral("Byte-by-Byte")
                                           : QStringLiteral("SHA-256");

        node.copies.reserve(src.items.size());
        for (std::size_t k{0U}; k < src.items.size(); ++k) {
            DupCopyNode copy{};
            copy.fullPath = src.items[k].fullPath;
            copy.displayPath = QString::fromUtf8(copy.fullPath.c_str());
            copy.sizeBytes = src.items[k].stat.sizeBytes;
            copy.sizeText = QString::fromStdString(
                tfm::file::formatFileSize(copy.sizeBytes));
            copy.infoText = node.reasonText;
            copy.recommendedKeep = (k == 0U);
            node.copies.push_back(std::move(copy));
        }
        groups_.push_back(std::move(node));
    }
    endResetModel();
}

void DuplicateTreeModel::setMediaReport(const tfm::media::MediaDupReport& report) {
    beginResetModel();
    groups_.clear();
    groups_.reserve(report.groups.size());

    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::media::MediaDupGroup& src{report.groups[g]};
        DupGroupNode node{};
        const QString kindLabel{(src.kind == tfm::media::MediaDupKind::Video)
                                    ? QStringLiteral("Video")
                                    : QStringLiteral("Audio")};
        node.title = QStringLiteral("Group #%1 (%2, %3 copies)")
                         .arg(static_cast<qulonglong>(g + 1U))
                         .arg(kindLabel)
                         .arg(static_cast<qulonglong>(src.items.size()));
        node.reclaimableBytes = src.reclaimableBytes();
        node.sizeText = QString::fromStdString(
            tfm::file::formatFileSize(node.reclaimableBytes));
        node.confidenceText = QStringLiteral("%1%").arg(static_cast<int>(src.confidence * 100.0F));
        node.reasonText = formatMatchReasons(src.reasonMask);

        node.copies.reserve(src.items.size());
        for (const tfm::media::MediaDupItem& it : src.items) {
            DupCopyNode copy{};
            copy.fullPath = it.candidate.fullPath;
            copy.displayPath = QString::fromUtf8(copy.fullPath.c_str());
            copy.sizeBytes = it.candidate.fileSize.value();
            copy.sizeText = QString::fromStdString(
                tfm::file::formatFileSize(copy.sizeBytes));
            copy.infoText = formatTechSummary(it.candidate);
            copy.recommendedKeep = it.recommendedKeep;
            node.copies.push_back(std::move(copy));
        }
        groups_.push_back(std::move(node));
    }
    endResetModel();
}

void DuplicateTreeModel::clear() {
    beginResetModel();
    groups_.clear();
    endResetModel();
}

void DuplicateTreeModel::selectNonKeep() {
    for (std::size_t g{0U}; g < groups_.size(); ++g) {
        const QModelIndex parentIdx{createIndex(static_cast<int>(g), 0, kGroupParentId)};
        for (std::size_t k{0U}; k < groups_[g].copies.size(); ++k) {
            groups_[g].copies[k].checked = !groups_[g].copies[k].recommendedKeep;
        }
        if (!groups_[g].copies.empty()) {
            const QModelIndex first{createIndex(0, kColPath, static_cast<quintptr>(g + 1U))};
            const QModelIndex last{createIndex(
                static_cast<int>(groups_[g].copies.size() - 1U),
                kColPath,
                static_cast<quintptr>(g + 1U))};
            (void)parentIdx;
            emit dataChanged(first, last, {Qt::CheckStateRole});
        }
    }
}

std::vector<std::string> DuplicateTreeModel::checkedPaths() const {
    std::vector<std::string> out{};
    for (const DupGroupNode& grp : groups_) {
        for (const DupCopyNode& copy : grp.copies) {
            if (copy.checked && !copy.fullPath.empty()) {
                out.push_back(copy.fullPath);
            }
        }
    }
    return out;
}

std::uint64_t DuplicateTreeModel::checkedBytes() const noexcept {
    std::uint64_t total{0U};
    for (const DupGroupNode& grp : groups_) {
        for (const DupCopyNode& copy : grp.copies) {
            if (copy.checked) {
                total += copy.sizeBytes;
            }
        }
    }
    return total;
}

std::uint64_t DuplicateTreeModel::totalReclaimableBytes() const noexcept {
    std::uint64_t total{0U};
    for (const DupGroupNode& grp : groups_) {
        total += grp.reclaimableBytes;
    }
    return total;
}

void DuplicateTreeModel::removePaths(const std::vector<std::string>& removed) {
    if (removed.empty()) {
        return;
    }
    beginResetModel();
    for (DupGroupNode& grp : groups_) {
        grp.copies.erase(
            std::remove_if(grp.copies.begin(),
                           grp.copies.end(),
                           [&removed](const DupCopyNode& c) {
                               return std::find(removed.begin(), removed.end(), c.fullPath) !=
                                      removed.end();
                           }),
            grp.copies.end());
        std::uint64_t reclaim{0U};
        for (const DupCopyNode& c : grp.copies) {
            if (!c.recommendedKeep) {
                reclaim += c.sizeBytes;
            }
        }
        grp.reclaimableBytes = reclaim;
        grp.sizeText = QString::fromStdString(tfm::file::formatFileSize(reclaim));
    }
    groups_.erase(
        std::remove_if(groups_.begin(),
                       groups_.end(),
                       [](const DupGroupNode& g) { return g.copies.size() < 2U; }),
        groups_.end());
    endResetModel();
}

QModelIndex DuplicateTreeModel::index(int row, int column, const QModelIndex& parent) const {
    if (row < 0 || column < 0 || column >= kColCount) {
        return QModelIndex{};
    }
    if (!parent.isValid()) {
        if (static_cast<std::size_t>(row) >= groups_.size()) {
            return QModelIndex{};
        }
        return createIndex(row, column, kGroupParentId);
    }
    if (parent.internalId() != kGroupParentId) {
        return QModelIndex{};
    }
    const std::size_t gIdx{static_cast<std::size_t>(parent.row())};
    if (gIdx >= groups_.size() || static_cast<std::size_t>(row) >= groups_[gIdx].copies.size()) {
        return QModelIndex{};
    }
    return createIndex(row, column, static_cast<quintptr>(gIdx + 1U));
}

QModelIndex DuplicateTreeModel::parent(const QModelIndex& child) const {
    if (!child.isValid() || child.internalId() == kGroupParentId) {
        return QModelIndex{};
    }
    const std::size_t gIdx{static_cast<std::size_t>(child.internalId() - 1U)};
    if (gIdx >= groups_.size()) {
        return QModelIndex{};
    }
    return createIndex(static_cast<int>(gIdx), 0, kGroupParentId);
}

int DuplicateTreeModel::rowCount(const QModelIndex& parent) const {
    if (parent.column() > 0) {
        return 0;
    }
    if (!parent.isValid()) {
        return static_cast<int>(groups_.size());
    }
    if (parent.internalId() != kGroupParentId) {
        return 0;
    }
    const std::size_t gIdx{static_cast<std::size_t>(parent.row())};
    if (gIdx >= groups_.size()) {
        return 0;
    }
    return static_cast<int>(groups_[gIdx].copies.size());
}

int DuplicateTreeModel::columnCount(const QModelIndex&) const {
    return kColCount;
}

QVariant DuplicateTreeModel::data(const QModelIndex& idx, int role) const {
    if (!idx.isValid() || idx.row() < 0 || idx.column() < 0 || idx.column() >= kColCount) {
        return QVariant{};
    }
    if (idx.internalId() == kGroupParentId) {
        const std::size_t gIdx{static_cast<std::size_t>(idx.row())};
        if (gIdx >= groups_.size()) {
            return QVariant{};
        }
        if (role != Qt::DisplayRole) {
            return QVariant{};
        }
        const DupGroupNode& grp{groups_[gIdx]};
        switch (idx.column()) {
            case kColPath:
                return grp.title;
            case kColSize:
                return grp.sizeText;
            case kColConfidence:
                return grp.confidenceText;
            case kColReason:
                return grp.reasonText;
            default:
                return QVariant{};
        }
    }

    const std::size_t gIdx{static_cast<std::size_t>(idx.internalId() - 1U)};
    const std::size_t cIdx{static_cast<std::size_t>(idx.row())};
    if (gIdx >= groups_.size() || cIdx >= groups_[gIdx].copies.size()) {
        return QVariant{};
    }
    const DupCopyNode& copy{groups_[gIdx].copies[cIdx]};

    if (role == Qt::CheckStateRole && idx.column() == kColPath) {
        return copy.checked ? Qt::Checked : Qt::Unchecked;
    }
    if (role == Qt::UserRole) {
        return QString::fromUtf8(copy.fullPath.c_str());
    }
    if (role != Qt::DisplayRole) {
        return QVariant{};
    }
    switch (idx.column()) {
        case kColPath:
            return copy.displayPath;
        case kColSize:
            return copy.sizeText;
        case kColInfo:
            return copy.infoText;
        case kColKeep:
            return copy.recommendedKeep ? QStringLiteral("KEEP") : QStringLiteral("");
        default:
            return QVariant{};
    }
}

bool DuplicateTreeModel::setData(const QModelIndex& idx, const QVariant& value, int role) {
    if (!idx.isValid() || idx.internalId() == kGroupParentId || role != Qt::CheckStateRole ||
        idx.column() != kColPath) {
        return false;
    }
    const std::size_t gIdx{static_cast<std::size_t>(idx.internalId() - 1U)};
    const std::size_t cIdx{static_cast<std::size_t>(idx.row())};
    if (gIdx >= groups_.size() || cIdx >= groups_[gIdx].copies.size()) {
        return false;
    }
    groups_[gIdx].copies[cIdx].checked = (value.toInt() == Qt::Checked);
    emit dataChanged(idx, idx, {Qt::CheckStateRole});
    return true;
}

Qt::ItemFlags DuplicateTreeModel::flags(const QModelIndex& idx) const {
    if (!idx.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags base{Qt::ItemIsEnabled | Qt::ItemIsSelectable};
    if (idx.internalId() != kGroupParentId && idx.column() == kColPath) {
        base |= Qt::ItemIsUserCheckable;
    }
    return base;
}

QVariant DuplicateTreeModel::headerData(int section,
                                        Qt::Orientation orientation,
                                        int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant{};
    }
    switch (section) {
        case kColPath:
            return QStringLiteral("Path / Group");
        case kColSize:
            return QStringLiteral("Size / Reclaimable");
        case kColInfo:
            return QStringLiteral("Quality / Info");
        case kColConfidence:
            return QStringLiteral("Confidence");
        case kColReason:
            return QStringLiteral("Reason");
        case kColKeep:
            return QStringLiteral("Keep");
        default:
            return QVariant{};
    }
}

} // namespace tfm::qt
