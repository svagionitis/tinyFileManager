/// @file CliAppApi.cpp
/// @brief Integration & API CliApp commands: kodi, server, serve.
#include "CliApp.h"
#include "CliAppHelpers.h"

#include "KodiRpcClient.h"
#include "MediaServerRefresh.h"

#include <cstddef>
#include <cstdint>

#include <chrono>
#include <csignal>
#include <mutex>
#include <ostream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "ActorThumbCache.h"
#include "ArtworkDownloader.h"
#include "AsciiUtils.h"
#include "BatchMediaRunner.h"
#include "BoundedApiJobQueue.h"
#include "BuiltinMediaProbe.h"
#include "CatalogExporter.h"
#include "MediaBadgeFormatter.h"
#include "MediaFilter.h"
#include "CancelToken.h"
#include "CliOutput.h"
#include "CliParser.h"
#include "ContentHasher.h"
#include "DisplayFormat.h"
#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "HttpApiRouter.h"
#include "HttpApiServer.h"
#include "TreemapLayout.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "ICatalogStore.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "LibraryWorkspace.h"
#include "LocalFolderSyncChannel.h"
#include "PlatformPaths.h"
#include "SqliteCatalogStore.h"
#include "SrtCodec.h"
#include "MediaDuplicateFinder.h"
#include "MediaEntities.h"
#include "MediaFingerprinter.h"
#include "MovieSetGrouper.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "NfoCodec.h"
#include "OpenSubtitlesHash.h"
#include "OsFileWatcher.h"
#include "ProcessPipe.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "RenamerPresets.h"
#include "TempFileCleaner.h"
#include "AspectRatioDetector.h"
#include "CompositeMediaProbe.h"
#include "StillFrameGrabber.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncTypes.h"
#include "SyncValueObjects.h"
#include "WatchDebouncer.h"


namespace tfm::cli {
CliExitCode CliApp::runKodi(const CliRequest& req) {
    if (httpClient_ == nullptr) {
        err_ << "No HTTP client configured for Kodi JSON-RPC\n";
        return CliExitCode::RuntimeError;
    }

    const tfm::scraper::KodiRpcConfig cfg{req.kodiUrl, req.kodiUser, req.kodiPass, 10000U};
    if (!tfm::scraper::KodiRpcClient::validateConfig(cfg)) {
        err_ << "Invalid --kodi-url: " << req.kodiUrl << "\n";
        return CliExitCode::UsageError;
    }

    const tfm::scraper::KodiRpcClient client{*httpClient_, cfg};
    tfm::scraper::KodiRpcResult res{};
    switch (req.kodiAction) {
        case KodiCliAction::Ping:
            res = client.ping();
            break;
        case KodiCliAction::ScanVideo:
            res = client.scanVideo(req.kodiDir);
            break;
        case KodiCliAction::ScanAudio:
            res = client.scanAudio(req.kodiDir);
            break;
        case KodiCliAction::CleanVideo:
            res = client.cleanVideo();
            break;
        case KodiCliAction::CleanAudio:
            res = client.cleanAudio();
            break;
    }

    const bool ok{res.error == tfm::scraper::KodiRpcError::Ok};
    if (req.jsonOutput) {
        out_ << "{\"ok\":" << (ok ? "true" : "false")
             << ",\"detail\":\"" << CliOutput::escapeJson(res.detail) << "\"}\n";
    } else if (ok) {
        out_ << "Kodi RPC ok" << (res.detail.empty() ? "" : (": " + res.detail)) << "\n";
    } else {
        err_ << "Kodi RPC failed: " << res.detail << "\n";
    }
    return ok ? CliExitCode::Ok : CliExitCode::RuntimeError;
}

CliExitCode CliApp::runServer(const CliRequest& req) {
    if (httpClient_ == nullptr) {
        err_ << "No HTTP client configured for media server refresh\n";
        return CliExitCode::RuntimeError;
    }

    const tfm::scraper::MediaServerConfig cfg{
        req.serverKind, req.serverUrl, req.serverApiKey, req.serverSectionId, 10000U};
    if (!tfm::scraper::MediaServerRefresh::validateConfig(cfg)) {
        err_ << "Invalid media server configuration\n";
        return CliExitCode::UsageError;
    }

    const tfm::scraper::ServerRefreshResult res{
        tfm::scraper::MediaServerRefresh::refresh(*httpClient_, cfg)};
    const bool ok{res.error == tfm::scraper::ServerRefreshError::Ok};
    if (req.jsonOutput) {
        out_ << "{\"ok\":" << (ok ? "true" : "false")
             << ",\"status\":" << res.statusCode
             << ",\"detail\":\"" << CliOutput::escapeJson(res.detail) << "\"}\n";
    } else if (ok) {
        out_ << res.detail << "\n";
    } else {
        err_ << res.detail << "\n";
    }
    return ok ? CliExitCode::Ok : CliExitCode::RuntimeError;
}

CliExitCode CliApp::runServe(const CliRequest& req) {
    tfm::media::AppConfig cfg{};
    const std::string cfgDir{req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};
    (void)tfm::media::AppConfig::load(fs_, cfgDir + "/config.json", cfg);

    const std::string apiKey{req.apiKey.empty() ? cfg.apiKey : req.apiKey};
    if (apiKey.empty()) {
        err_ << "HTTP API requires --api-key <secret> or apiKey in config.json\n";
        return CliExitCode::UsageError;
    }

    tfm::media::HttpServerConfig sCfg{};
    sCfg.host = req.apiHost.empty() ? cfg.apiHost : req.apiHost;
    sCfg.port = (req.apiPort > 0U) ? req.apiPort : cfg.apiPort;
    tfm::media::ApiJobQueueConfig qCfg{};
    qCfg.maxPending = sCfg.maxQueuedJobs;
    tfm::media::BoundedApiJobQueue sink{qCfg};
    sink.start();
    tfm::media::HttpApiRouter router{tfm::media::ApiAuthConfig{apiKey}, sink};
    tfm::media::HttpApiServer server{sCfg, router};

    static volatile std::sig_atomic_t gServeStop{0};
    struct ServeSigGuard final {
        using SigFn = void (*)(int);
        SigFn prevInt{SIG_DFL};
        SigFn prevTerm{SIG_DFL};
        static void onSignal(int) noexcept { gServeStop = 1; }
        ServeSigGuard() noexcept {
            gServeStop = 0;
            prevInt = std::signal(SIGINT, onSignal);
            prevTerm = std::signal(SIGTERM, onSignal);
        }
        ~ServeSigGuard() noexcept {
            static_cast<void>(std::signal(SIGINT, prevInt));
            static_cast<void>(std::signal(SIGTERM, prevTerm));
        }
        ServeSigGuard(const ServeSigGuard&) = delete;
        ServeSigGuard& operator=(const ServeSigGuard&) = delete;
    };

    const ServeSigGuard sigGuard{};
    if (!server.start()) {
        err_ << "Failed to bind HTTP API on " << sCfg.host << ":" << sCfg.port << "\n";
        return CliExitCode::RuntimeError;
    }
    out_ << "Listening on http://" << sCfg.host << ":" << server.boundPort() << "\n";
    out_.flush();

    while (gServeStop == 0 && (serveCancel_ == nullptr || !serveCancel_->isCanceled())) {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
    }

    server.stop();
    out_ << "HTTP API stopped\n";
    out_.flush();
    return CliExitCode::Ok;
}

} // namespace tfm::cli
