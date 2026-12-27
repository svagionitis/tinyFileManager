/// @file CliAppSync.cpp
/// @brief Sync CliApp commands: sync, doctor, sources.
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
CliExitCode CliApp::runSync(const CliRequest& req) {
    const auto nodeId{tfm::sync::NodeId::create(req.nodeId)};
    if (!nodeId.has_value()) {
        err_ << "Invalid --node identifier: " << req.nodeId << "\n";
        return CliExitCode::UsageError;
    }

    if (req.transport != tfm::sync::SyncChannelKind::LocalFolder) {
        err_ << "Selected network transport requires a live endpoint in daemon mode\n";
        return CliExitCode::RuntimeError;
    }

    tfm::sync::LocalFolderConfig fCfg{};
    fCfg.remoteRoot = req.remoteTarget;
    fCfg.deletionPolicy = req.deletionPolicy;
    tfm::sync::LocalFolderSyncChannel channel{fs_, fCfg};

    tfm::sync::SyncConfig sCfg{};
    sCfg.variant = req.syncVariant;
    sCfg.conflictPolicy = req.conflictPolicy;
    sCfg.deletionPolicy = req.deletionPolicy;
    sCfg.globalFilter = req.syncFilter;
    sCfg.maxBandwidthBytesPerSec = req.syncBandwidthBps;
    sCfg.streamChunkBytes = req.syncChunkBytes;
    sCfg.enableResume = req.syncEnableResume;
    sCfg.enableLockfiles = req.syncEnableLockfiles;
    sCfg.lockStaleAfterMs = req.syncLockStaleMs;
    sCfg.enableFreeSpaceCheck = req.syncEnableFreeSpace;
    sCfg.freeSpaceMarginBytes = req.syncSpaceMarginBytes;

    tfm::sync::SyncEngine engine{fs_, req.targetDir, channel, *nodeId, sCfg};
    tfm::sync::SyncSummary summary{};
    const tfm::sync::SyncError syncErr{engine.syncOnce(summary)};

    if ((syncErr != tfm::sync::SyncError::Ok) &&
        (syncErr != tfm::sync::SyncError::ConflictPending)) {
        if (syncErr == tfm::sync::SyncError::Locked) {
            err_ << "Sync aborted: directory is locked (.tfm.lock)\n";
        } else if (syncErr == tfm::sync::SyncError::InsufficientSpace) {
            err_ << "Sync aborted: insufficient free disk space\n";
        } else {
            err_ << "Sync failed\n";
        }
        return CliExitCode::RuntimeError;
    }

    if (req.jsonOutput) {
        out_ << "{\"pushed\":" << summary.pushedFiles
             << ",\"pulled\":" << summary.pulledFiles
             << ",\"movedRemote\":" << summary.movedRemote
             << ",\"movedLocal\":" << summary.movedLocal
             << ",\"filteredOut\":" << summary.filteredOut
             << ",\"streamedBytes\":" << summary.streamedBytes
             << ",\"resumedFiles\":" << summary.resumedFiles
             << ",\"conflicts\":" << summary.unresolvedConflicts.size() << "}\n";
    } else {
        out_ << "Sync complete: pushed=" << summary.pushedFiles
             << " pulled=" << summary.pulledFiles
             << " conflicts=" << summary.unresolvedConflicts.size() << "\n";
    }

    return (syncErr == tfm::sync::SyncError::ConflictPending)
        ? CliExitCode::SyncConflict
        : CliExitCode::Ok;
}

CliExitCode CliApp::runDoctor(const CliRequest& req) {
#if defined(TFM_HAS_SQLITE3)
    const bool hasSqlite{true};
#else
    const bool hasSqlite{false};
#endif
#if defined(TFM_HAS_FFMPEG)
    const bool hasFfmpegNative{true};
#else
    const bool hasFfmpegNative{false};
#endif
#if defined(TFM_HAS_GSTREAMER)
    const bool hasGstNative{true};
#else
    const bool hasGstNative{false};
#endif
#if defined(TFM_HAS_WHISPER)
    const bool hasWhisperNative{true};
#else
    const bool hasWhisperNative{false};
#endif

    std::string ffmpegBin{};
    std::string gstBin{};
    std::string whisperBin{};
    std::string ytDlpBin{};
    const bool hasFfmpegCli{tfm::media::findExecutableInPath("ffmpeg", ffmpegBin)};
    const bool hasGstCli{tfm::media::findExecutableInPath("gst-launch-1.0", gstBin)};
    const bool hasWhisperCli{tfm::media::findExecutableInPath("whisper-cli", whisperBin)};
    const bool hasYtDlpCli{tfm::media::findExecutableInPath("yt-dlp", ytDlpBin)};

    bool pendingJournal{false};
    tfm::file::RecoveryReport recRep{};
    tfm::file::SweepReport sweepRep{};
    std::string catalogCheck{"missing"};
    const std::string doctorDataDir{
        (!req.dataDir.empty())
            ? req.dataDir
            : ((req.doctorRecover || req.doctorCleanTemp) ? tfm::file::PlatformPaths::configDir()
                                                          : std::string{})};
    if (!doctorDataDir.empty()) {
        const std::string jPath{tfm::file::RenameJournalStore::defaultPath(doctorDataDir)};
        pendingJournal = fs_.exists(jPath);
        if (req.doctorRecover && pendingJournal) {
            recRep = tfm::file::RenameJournalStore::recover(fs_, jPath, req.doctorRecoverMode);
            pendingJournal = fs_.exists(jPath);
        }
        if (req.doctorCleanTemp) {
            const std::int64_t nowMs{
                static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count())};
            tfm::file::SweepOptions opts{};
            opts.minAgeMs = 0;
            opts.recursive = true;
            opts.includePartFiles = true;
            opts.includeCaseTmp = true;
            sweepRep = tfm::file::TempFileCleaner::sweepWithOptions(fs_, doctorDataDir, nowMs, opts);
        }
        const std::string dbPath{
            doctorDataDir + ((doctorDataDir.back() == '/' || doctorDataDir.back() == '\\')
                                 ? "catalog.sqlite"
                                 : "/catalog.sqlite")};
        if (fs_.exists(dbPath)) {
            tfm::media::SqliteCatalogStore dbStore{};
            std::string detail{};
            if ((dbStore.open(dbPath) == tfm::media::CatalogError::Ok) &&
                (dbStore.quickCheck(detail) == tfm::media::CatalogError::Ok)) {
                catalogCheck = "ok";
            } else {
                catalogCheck = "corrupt";
            }
        }
    }

    if (req.jsonOutput) {
        out_ << "{\"native\":{\"sqlite3\":" << (hasSqlite ? "true" : "false")
             << ",\"ffmpeg\":" << (hasFfmpegNative ? "true" : "false")
             << ",\"gstreamer\":" << (hasGstNative ? "true" : "false")
             << ",\"whisper\":" << (hasWhisperNative ? "true" : "false")
             << "},\"cli\":{\"ffmpeg\":" << (hasFfmpegCli ? "true" : "false")
             << ",\"gstreamer\":" << (hasGstCli ? "true" : "false")
             << ",\"whisper\":" << (hasWhisperCli ? "true" : "false")
             << ",\"yt-dlp\":" << (hasYtDlpCli ? "true" : "false")
             << "},\"durability\":{\"pendingJournal\":" << (pendingJournal ? "true" : "false")
             << ",\"reverted\":" << recRep.reverted
             << ",\"resumed\":" << recRep.resumed
             << ",\"cleanedTempFiles\":" << sweepRep.removedFiles
             << ",\"catalogCheck\":\"" << catalogCheck << "\"}}\n";
        return CliExitCode::Ok;
    }

    out_ << "tinyFileManager Environment Doctor\n"
         << "  Native SQLite3   : " << (hasSqlite ? "enabled" : "disabled") << "\n"
         << "  Native FFmpeg    : " << (hasFfmpegNative ? "enabled" : "disabled") << "\n"
         << "  Native GStreamer : " << (hasGstNative ? "enabled" : "disabled") << "\n"
         << "  Native Whisper   : " << (hasWhisperNative ? "enabled" : "disabled") << "\n"
         << "  CLI ffmpeg       : " << (hasFfmpegCli ? ffmpegBin : "not found") << "\n"
         << "  CLI gst-launch   : " << (hasGstCli ? gstBin : "not found") << "\n"
         << "  CLI whisper-cli  : " << (hasWhisperCli ? whisperBin : "not found") << "\n"
         << "  CLI yt-dlp       : " << (hasYtDlpCli ? ytDlpBin : "not found") << "\n"
         << "  Catalog Integrity: " << catalogCheck << "\n";
    return CliExitCode::Ok;
}

CliExitCode CliApp::runSources(const CliRequest& req) {
    const std::string cfgDir{
        req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : std::string{}};
    tfm::media::LibraryWorkspace ws{fs_, cfgDir};
    if (!req.dataDir.empty()) {
        static_cast<void>(ws.setDataDir(req.dataDir));
    } else {
        static_cast<void>(ws.loadCatalog());
    }

    if (req.sourcesAction == SourcesAction::List) {
        const auto& list{ws.sources()};
        if (req.jsonOutput) {
            out_ << "{\"sources\":[";
            for (std::size_t i{0U}; i < list.size(); ++i) {
                if (i > 0U) {
                    out_ << ",";
                }
                const auto& s{list[i]};
                out_ << "{\"index\":" << i
                     << ",\"enabled\":" << (s.enabled ? "true" : "false")
                     << ",\"kind\":\"" << dataSourceKindStr(s.source.kind)
                     << "\",\"path\":\"" << CliOutput::escapeJson(s.source.rootPath)
                     << "\",\"items\":" << s.lastItemCount << "}";
            }
            out_ << "]}\n";
        } else if (list.empty()) {
            out_ << "(No sources configured)\n";
        } else {
            for (std::size_t i{0U}; i < list.size(); ++i) {
                const auto& s{list[i]};
                out_ << i << "\t" << (s.enabled ? "[x]" : "[ ]") << "\t"
                     << dataSourceKindStr(s.source.kind) << "\t" << s.source.rootPath << "\t("
                     << s.lastItemCount << ")\n";
            }
        }
        return CliExitCode::Ok;
    }

    if (req.sourcesAction == SourcesAction::Add) {
        const tfm::media::DataSourceKind kind{toDataSourceKind(req.libraryKind)};
        if (!ws.addSource(req.targetDir, kind)) {
            err_ << "Failed to add source (empty, invalid, or duplicate): " << req.targetDir
                 << "\n";
            return CliExitCode::RuntimeError;
        }
        if (req.jsonOutput) {
            out_ << "{\"added\":true,\"path\":\"" << CliOutput::escapeJson(req.targetDir)
                 << "\",\"kind\":\"" << dataSourceKindStr(kind) << "\",\"count\":"
                 << ws.sources().size() << "}\n";
        } else {
            out_ << "Added source [" << dataSourceKindStr(kind) << "]: " << req.targetDir << "\n";
        }
        return CliExitCode::Ok;
    }

    if (req.sourcesAction == SourcesAction::Remove) {
        if (!ws.removeSource(req.sourceIndex)) {
            err_ << "Source index out of range: " << req.sourceIndex << "\n";
            return CliExitCode::RuntimeError;
        }
        if (req.jsonOutput) {
            out_ << "{\"removed\":true,\"index\":" << req.sourceIndex
                 << ",\"remaining\":" << ws.sources().size() << "}\n";
        } else {
            out_ << "Removed source #" << req.sourceIndex << "\n";
        }
        return CliExitCode::Ok;
    }

    if (req.sourcesAction == SourcesAction::Toggle) {
        if (!ws.toggleSource(req.sourceIndex)) {
            err_ << "Source index out of range: " << req.sourceIndex << "\n";
            return CliExitCode::RuntimeError;
        }
        const bool enabled{ws.sources()[req.sourceIndex].enabled};
        if (req.jsonOutput) {
            out_ << "{\"toggled\":true,\"index\":" << req.sourceIndex
                 << ",\"enabled\":" << (enabled ? "true" : "false") << "}\n";
        } else {
            out_ << "Source #" << req.sourceIndex << " is now "
                 << (enabled ? "enabled" : "disabled") << "\n";
        }
        return CliExitCode::Ok;
    }

    // SourcesAction::Scan
    const std::size_t submitted{ws.scanAllSources()};
    if (submitted == 0U) {
        err_ << "No enabled data sources configured\n";
        return CliExitCode::RuntimeError;
    }
    ws.waitIdle();
    const tfm::media::WorkspaceDrainResult drained{ws.drainCompleted()};
    const tfm::file::DiskNode* const rootNode{ws.diskUsageTree().nodeAt(0U)};
    const std::uint64_t totalBytes{(rootNode != nullptr) ? rootNode->totalBytes : 0U};

    if (req.jsonOutput) {
        out_ << "{\"scannedSources\":" << submitted
             << ",\"files\":" << ws.files().size()
             << ",\"movies\":" << ws.movies().size()
             << ",\"shows\":" << ws.shows().size()
             << ",\"songs\":" << ws.songs().size()
             << ",\"totalBytes\":" << totalBytes
             << ",\"status\":\"" << CliOutput::escapeJson(drained.statusText) << "\"}\n";
    } else {
        out_ << "Scanned " << submitted << " source(s): " << ws.files().size() << " file(s), "
             << ws.movies().size() << " movie(s), " << ws.shows().size() << " show(s), "
             << ws.songs().size() << " song(s) (" << tfm::file::formatFileSize(totalBytes)
             << ")\n";
    }
    return CliExitCode::Ok;
}


} // namespace tfm::cli
