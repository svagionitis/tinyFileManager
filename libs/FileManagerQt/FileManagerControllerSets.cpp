/// @file FileManagerControllerSets.cpp
/// @brief Movie sets, episode ordering, and missing episode checks.
#include "FileManagerController.h"
#include "FileManagerControllerHelpers.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QMetaObject>
#include <QPixmap>

#include "AppConfig.h"
#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "AspectRatioDetector.h"
#include "BackupRotator.h"
#include "BatchMediaRunner.h"
#include "BoundedApiJobQueue.h"
#include "BuiltinMediaProbe.h"
#include "CancelToken.h"
#include "CatalogSnapshotCodec.h"
#include "CompositeMediaProbe.h"
#include "DisplayFormat.h"
#include "ExactDuplicateFinder.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "LocalFolderSyncChannel.h"
#include "MediaDuplicateFinder.h"
#include "MediaFingerprinter.h"
#include "MediaInfoFormatter.h"
#include "MediaInspectorBuilder.h"
#include "MediaLibraryIndexer.h"
#include "NfoCodec.h"
#include "OpenSubtitlesHash.h"
#include "PlatformPaths.h"
#include "ProcessPipe.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "ScanSettings.h"
#include "ScrapeMatchSession.h"
#include "SrtCodec.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncValueObjects.h"

namespace tfm::qt {
tfm::media::MissingEpisodeReport FileManagerController::detectMissingEpisodes(
    int showRow,
    const tfm::media::MissingEpisodeOptions& opts) const {
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        return {};
    }
    std::vector<tfm::media::Episode> allKnown{};
    for (const tfm::media::Season& s : show->seasons) {
        for (const tfm::media::Episode& ep : s.episodes) {
            allKnown.push_back(ep);
        }
    }
    return tfm::media::MissingEpisodeDetector::detect(*show, allKnown, opts);
}

std::vector<tfm::media::EpisodeOrderDiff> FileManagerController::compareEpisodeOrder(
    int showRow,
    const tfm::media::EpisodeGroup& group) const {
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        return {};
    }
    return tfm::media::EpisodeOrdering::compareOrders(*show, group);
}

bool FileManagerController::applyEpisodeOrder(int showRow,
                                              const tfm::media::EpisodeGroup& group,
                                              bool writeNfo) {
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        return false;
    }
    tfm::media::TvShow remapped{};
    if (!tfm::media::EpisodeOrdering::remapShow(*show, group, remapped)) {
        emit statusChanged(QStringLiteral("Episode order remap aborted: target collision"));
        return false;
    }
    return updateTvShow(showRow, remapped, writeNfo);
}

bool FileManagerController::fetchEpisodeGroups(
    int showRow,
    std::vector<tfm::media::EpisodeGroup>& outGroups,
    QString& outError) const {
    outGroups.clear();
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const tfm::media::TvShow* show{tvShowModel_.showAt(showRow)};
    if (show == nullptr) {
        outError = QStringLiteral("Invalid TV show selection");
        return false;
    }

    const tfm::media::ExternalId* tmdbId{nullptr};
    const tfm::media::ExternalId* tvdbId{nullptr};
    for (const tfm::media::ExternalId& eid : show->externalIds) {
        if (eid.id.empty()) {
            continue;
        }
        if (eid.provider == tfm::media::ExternalProvider::Tmdb && tmdbId == nullptr) {
            tmdbId = &eid;
        } else if (eid.provider == tfm::media::ExternalProvider::Tvdb && tvdbId == nullptr) {
            tvdbId = &eid;
        }
    }

    const tfm::media::ExternalId* chosenId{nullptr};
    std::shared_ptr<tfm::scraper::IMetadataScraper> scraper{};
    if (tmdbId != nullptr) {
        scraper = std::dynamic_pointer_cast<tfm::scraper::IMetadataScraper>(
            scraperRegistry_->findById("tmdb"));
        if (scraper != nullptr) {
            chosenId = tmdbId;
        }
    }
    if (scraper == nullptr && tvdbId != nullptr) {
        scraper = std::dynamic_pointer_cast<tfm::scraper::IMetadataScraper>(
            scraperRegistry_->findById("tvdb"));
        if (scraper != nullptr) {
            chosenId = tvdbId;
        }
    }
    if (scraper == nullptr || chosenId == nullptr) {
        outError = QStringLiteral("No TMDb/TVDb external ID or registered scraper");
        return false;
    }

    const tfm::scraper::ScraperError err{
        scraper->fetchEpisodeGroups(
            *chosenId,
            tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()),
            outGroups)};
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("Remote episode group fetch failed (error %1)")
                       .arg(static_cast<int>(err));
        return false;
    }
    return true;
}

int FileManagerController::renameMovieSet(const QString& oldName, const QString& newName) {
    const std::string oldStd{oldName.trimmed().toUtf8().constData()};
    const std::string newStd{newName.trimmed().toUtf8().constData()};
    if (oldStd.empty() || newStd.empty()) {
        return 0;
    }
    auto movies{movieModel_.movies()};
    int updated{0};
    for (tfm::media::Movie& m : movies) {
        if (tfm::file::equalsIgnoreCase(m.setName, oldStd)) {
            m.setName = newStd;
            ++updated;
        }
    }
    if (updated > 0) {
        movieModel_.setMovies(std::move(movies));
        emit statusChanged(QStringLiteral("Renamed movie set across %1 movie(s)").arg(updated));
    }
    return updated;
}

int FileManagerController::deleteMovieSet(const QString& setName) {
    const std::string nameStd{setName.trimmed().toUtf8().constData()};
    if (nameStd.empty()) {
        return 0;
    }
    auto movies{movieModel_.movies()};
    int updated{0};
    for (tfm::media::Movie& m : movies) {
        if (tfm::file::equalsIgnoreCase(m.setName, nameStd)) {
            m.setName.clear();
            m.setId = tfm::media::MediaId{};
            ++updated;
        }
    }
    if (updated > 0) {
        movieModel_.setMovies(std::move(movies));
        emit statusChanged(QStringLiteral("Removed movie set from %1 movie(s)").arg(updated));
    }
    return updated;
}

bool FileManagerController::fetchMovieSet(const QString& tmdbCollectionId,
                                          tfm::scraper::MovieSetResult& outResult,
                                          QString& outError) const {
    outResult = tfm::scraper::MovieSetResult{};
    outError.clear();
    if (scraperRegistry_ == nullptr) {
        outError = QStringLiteral("No scraper registry configured");
        return false;
    }
    const std::string idStd{tmdbCollectionId.trimmed().toUtf8().constData()};
    if (idStd.empty()) {
        outError = QStringLiteral("Enter a TMDb collection ID");
        return false;
    }
    const auto scraper{std::dynamic_pointer_cast<tfm::scraper::IMetadataScraper>(
        scraperRegistry_->findById("tmdb"))};
    if (scraper == nullptr) {
        outError = QStringLiteral("TMDb scraper is not registered");
        return false;
    }
    const tfm::media::ExternalId extId{idStd, tfm::media::ExternalProvider::Tmdb, true};
    const tfm::scraper::ScraperError err{
        scraper->fetchMovieSet(
            extId,
            tfm::scraper::ScrapeOptions::withLanguage(tfm::scraper::LanguageCode::english()),
            outResult)};
    if (err != tfm::scraper::ScraperError::Ok) {
        outError = QStringLiteral("TMDb collection fetch failed (error %1)")
                       .arg(static_cast<int>(err));
        return false;
    }
    return true;
}

std::vector<tfm::media::Movie> FileManagerController::detectMissingSetMovies(
    const std::vector<tfm::media::Movie>& collectionMovies,
    const tfm::media::MissingSetMovieOpts& opts) const {
    return tfm::media::MissingSetMovieDetector::detect(movieModel_.movies(), collectionMovies, opts);
}

bool FileManagerController::setMovieLocked(int movieRow, bool locked) {
    auto movies{movieModel_.movies()};
    if (movieRow < 0 || static_cast<std::size_t>(movieRow) >= movies.size()) {
        return false;
    }
    movies[static_cast<std::size_t>(movieRow)].lockData = locked;
    movieModel_.setMovies(std::move(movies));
    emit statusChanged(locked ? QStringLiteral("Movie metadata locked")
                              : QStringLiteral("Movie metadata unlocked"));
    return true;
}


} // namespace tfm::qt
