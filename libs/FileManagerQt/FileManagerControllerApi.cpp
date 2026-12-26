/// @file FileManagerControllerApi.cpp
/// @brief Kodi JSON-RPC, server refresh, and HTTP API server lifecycle.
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
tfm::scraper::KodiRpcResult FileManagerController::kodiPing() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.ping()};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi connected")
                           : QStringLiteral("Kodi ping failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiScanVideo(const QString& directory) {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.scanVideo(directory.toUtf8().toStdString())};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi video scan triggered")
                           : QStringLiteral("Kodi video scan failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiScanAudio(const QString& directory) {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.scanAudio(directory.toUtf8().toStdString())};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi audio scan triggered")
                           : QStringLiteral("Kodi audio scan failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiCleanVideo() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.cleanVideo()};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi video clean triggered")
                           : QStringLiteral("Kodi video clean failed"));
    return res;
}

tfm::scraper::KodiRpcResult FileManagerController::kodiCleanAudio() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::KodiRpcResult{
            tfm::scraper::KodiRpcError::TransportError, 0, "No HTTP client configured"};
    }
    const tfm::scraper::KodiRpcClient client{*httpClient_, kodiConfig_};
    const tfm::scraper::KodiRpcResult res{client.cleanAudio()};
    emit statusChanged(res.error == tfm::scraper::KodiRpcError::Ok
                           ? QStringLiteral("Kodi audio clean triggered")
                           : QStringLiteral("Kodi audio clean failed"));
    return res;
}

tfm::scraper::ServerRefreshResult FileManagerController::refreshMediaServer() {
    if (httpClient_ == nullptr) {
        return tfm::scraper::ServerRefreshResult{
            tfm::scraper::ServerRefreshError::TransportError, 0U, "No HTTP client configured"};
    }
    const tfm::scraper::ServerRefreshResult res{
        tfm::scraper::MediaServerRefresh::refresh(*httpClient_, serverConfig_)};
    emit statusChanged(res.error == tfm::scraper::ServerRefreshError::Ok
                           ? QStringLiteral("Media server refresh triggered")
                           : QStringLiteral("Media server refresh failed"));
    return res;
}

bool FileManagerController::startApiServer(const tfm::media::HttpServerConfig& cfg,
                                           const QString& apiKey) {
    const std::string keyStd{apiKey.trimmed().toUtf8().constData()};
    if (keyStd.empty()) {
        return false;
    }
    stopApiServer();

    tfm::media::ApiJobQueueConfig qCfg{};
    qCfg.maxPending = cfg.maxQueuedJobs;
    auto queue{std::make_unique<tfm::media::BoundedApiJobQueue>(
        qCfg, [this](tfm::media::ApiJobKind kind, std::string_view) {
            QMetaObject::invokeMethod(
                this,
                [this, kind]() {
                    if (kind == tfm::media::ApiJobKind::Scan) {
                        scanAllSources();
                    } else {
                        emit statusChanged(
                            QStringLiteral("Executed remote API job (%1)")
                                .arg(static_cast<int>(kind)));
                    }
                },
                Qt::QueuedConnection);
            return true;
        })};
    queue->start();
    apiSink_ = std::move(queue);
    apiRouter_ = std::make_unique<tfm::media::HttpApiRouter>(
        tfm::media::ApiAuthConfig{keyStd}, *apiSink_);
    apiServer_ = std::make_unique<tfm::media::HttpApiServer>(cfg, *apiRouter_);
    if (!apiServer_->start()) {
        stopApiServer();
        return false;
    }
    return true;
}

void FileManagerController::stopApiServer() noexcept {
    apiServer_.reset();
    apiRouter_.reset();
    apiSink_.reset();
}

bool FileManagerController::isApiServerRunning() const noexcept {
    return (apiServer_ != nullptr) && apiServer_->isRunning();
}

std::uint16_t FileManagerController::apiServerPort() const noexcept {
    return (apiServer_ != nullptr) ? apiServer_->boundPort() : 0U;
}

} // namespace tfm::qt
