/// @file MovieTableModel.cpp
/// @brief Implementation of MovieTableModel Qt6 adapter.
#include "MovieTableModel.h"

#include <cstddef>

#include <string>
#include <utility>
#include <vector>

#include <QString>
#include <QStringList>

#include "MediaBadgeFormatter.h"

namespace tfm::qt {

MovieTableModel::MovieTableModel(QObject* parent) : QAbstractTableModel{parent} {}

void MovieTableModel::setMovies(std::vector<tfm::media::Movie> movies) {
    beginResetModel();
    movies_ = std::move(movies);
    endResetModel();
}

const tfm::media::Movie* MovieTableModel::movieAt(int row) const noexcept {
    if ((row < 0) || (static_cast<std::size_t>(row) >= movies_.size())) {
        return nullptr;
    }
    return &movies_[static_cast<std::size_t>(row)];
}

int MovieTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(movies_.size());
}

int MovieTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return kColumnCount;
}

QVariant MovieTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() ||
        ((role != Qt::DisplayRole) && (role != Qt::UserRole) && (role != kBadgesRole))) {
        return {};
    }
    const tfm::media::Movie* movie{movieAt(index.row())};
    if (movie == nullptr) {
        return {};
    }

    auto findPrimaryTech = [](const tfm::media::Movie& m) -> const tfm::media::TechInfo* {
        for (const tfm::media::MediaFile& f : m.files) {
            if (f.tech.width > 0U || !f.tech.audioStreams.empty() || !f.tech.videoCodec.empty()) {
                return &f.tech;
            }
        }
        return nullptr;
    };

    if (role == kBadgesRole) {
        if (index.column() != kColBadges) {
            return {};
        }
        QStringList list{};
        if (const tfm::media::TechInfo* tech{findPrimaryTech(*movie)}; tech != nullptr) {
            for (const tfm::media::MediaBadge& b : tfm::media::MediaBadgeFormatter::buildBadges(*tech)) {
                list.push_back(QString::fromUtf8(b.label.c_str(), static_cast<qsizetype>(b.label.size())));
            }
        }
        return list;
    }

    switch (index.column()) {
        case kColTitle:
            return QString::fromUtf8(movie->title.c_str(),
                                     static_cast<qsizetype>(movie->title.size()));
        case kColYear:
            return movie->year.has_value()
                ? QVariant{static_cast<int>(movie->year->value())}
                : QVariant{QStringLiteral("-")};
        case kColRuntime: {
            if (!movie->runtime.has_value()) {
                return QVariant{QStringLiteral("-")};
            }
            const std::string hms{tfm::media::formatHms(movie->runtime->value())};
            return QString::fromUtf8(hms.c_str(), static_cast<qsizetype>(hms.size()));
        }
        case kColWatched:
            return movie->watched ? QStringLiteral("Yes") : QStringLiteral("No");
        case kColBadges: {
            if (const tfm::media::TechInfo* tech{findPrimaryTech(*movie)}; tech != nullptr) {
                const std::string s{tfm::media::MediaBadgeFormatter::formatBadgeSummary(*tech)};
                if (!s.empty()) {
                    return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size()));
                }
            }
            return QStringLiteral("-");
        }
        default:
            return {};
    }
}

QVariant MovieTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if ((orientation != Qt::Horizontal) || (role != Qt::DisplayRole)) {
        return {};
    }
    switch (section) {
        case kColTitle:
            return QStringLiteral("Title");
        case kColYear:
            return QStringLiteral("Year");
        case kColRuntime:
            return QStringLiteral("Runtime (hh:mm:ss)");
        case kColWatched:
            return QStringLiteral("Watched");
        case kColBadges:
            return QStringLiteral("Badges");
        default:
            return {};
    }
}

} // namespace tfm::qt
