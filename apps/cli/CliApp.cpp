/// @file CliApp.cpp
/// @brief Implementation of headless CliApp subcommands over Tier 1 Core libraries.
#include "CliApp.h"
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

namespace {

[[nodiscard]] std::string joinPath(std::string_view root, std::string_view rel) {
    if (rel.empty()) {
        return std::string{root};
    }
    if (!root.empty() && (root.back() == '/')) {
        return std::string{root} + std::string{rel};
    }
    return std::string{root} + "/" + std::string{rel};
}

[[nodiscard]] std::string_view libraryKindLabel(LibraryKind kind) noexcept {
    switch (kind) {
        case LibraryKind::Files:
            return "files";
        case LibraryKind::Movies:
            return "movies";
        case LibraryKind::TvShows:
            return "tvshows";
        case LibraryKind::Music:
            return "music";
    }
    return "files";
}

[[nodiscard]] tfm::media::DataSourceKind toDataSourceKind(LibraryKind kind) noexcept {
    switch (kind) {
        case LibraryKind::Files:
            return tfm::media::DataSourceKind::GenericFiles;
        case LibraryKind::Movies:
            return tfm::media::DataSourceKind::Movies;
        case LibraryKind::TvShows:
            return tfm::media::DataSourceKind::TvShows;
        case LibraryKind::Music:
            return tfm::media::DataSourceKind::Music;
    }
    return tfm::media::DataSourceKind::GenericFiles;
}

[[nodiscard]] std::string_view dataSourceKindStr(tfm::media::DataSourceKind kind) noexcept {
    switch (kind) {
        case tfm::media::DataSourceKind::GenericFiles:
            return "files";
        case tfm::media::DataSourceKind::Movies:
            return "movies";
        case tfm::media::DataSourceKind::TvShows:
            return "tvshows";
        case tfm::media::DataSourceKind::Music:
            return "music";
    }
    return "files";
}

[[nodiscard]] std::vector<std::uint8_t> strToBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

} // namespace

CliApp::CliApp(tfm::file::IFileSystem& fs, std::ostream& out, std::ostream& err)
    : fs_{fs}, out_{out}, err_{err} {}

CliExitCode CliApp::run(const std::vector<std::string>& args) {
    const CliParseResult parsed{CliParser::parse(args)};
    if (parsed.code != CliExitCode::Ok) {
        err_ << "Error: " << parsed.errorMessage << "\n";
        return parsed.code;
    }

    switch (parsed.request.command) {
        case CliCommandKind::Help:
            if (CliOutput::isInteractiveTty()) {
                const bool color{CliOutput::shouldUseColor()};
                out_ << CliOutput::formatHeader(color, color && CliOutput::supportsTrueColor())
                     << "\n";
            }
            out_ << CliParser::usageText();
            return CliExitCode::Ok;
        case CliCommandKind::Version:
            out_ << "tfm-cli 0.1.0\n";
            return CliExitCode::Ok;
        case CliCommandKind::Init:
            return runInit(parsed.request);
        case CliCommandKind::Scan:
            return runScan(parsed.request);
        case CliCommandKind::Nfo:
            return runNfo(parsed.request);
        case CliCommandKind::Rename:
            return runRename(parsed.request);
        case CliCommandKind::Scrape:
            out_ << "{\"status\":\"ready\",\"title\":\""
                 << CliOutput::escapeJson(parsed.request.title) << "\",\"provider\":\""
                 << CliOutput::escapeJson(parsed.request.provider) << "\",\"fieldsCount\":"
                 << parsed.request.scrapeMask.selectedCount() << ",\"mode\":\""
                 << (parsed.request.scrapeOverwriteMode == tfm::scraper::OverwriteMode::FillEmptyOnly
                         ? "fill-empty"
                         : "overwrite")
                 << "\"}\n";
            return CliExitCode::Ok;
        case CliCommandKind::Sync:
            return runSync(parsed.request);
        case CliCommandKind::Dup:
            return runDup(parsed.request);
        case CliCommandKind::Usage:
            return runUsage(parsed.request);
        case CliCommandKind::Subs:
            return runSubs(parsed.request);
        case CliCommandKind::Doctor:
            return runDoctor(parsed.request);
        case CliCommandKind::Probe:
            return runProbe(parsed.request);
        case CliCommandKind::Artwork:
            return runArtwork(parsed.request);
        case CliCommandKind::Trailer:
            return runTrailer(parsed.request);
        case CliCommandKind::Filter:
            return runFilter(parsed.request);
        case CliCommandKind::Batch:
            return runBatch(parsed.request);
        case CliCommandKind::Export:
            return runExport(parsed.request);
        case CliCommandKind::Aspect:
            return runAspect(parsed.request);
        case CliCommandKind::Still:
            return runStill(parsed.request);
        case CliCommandKind::Sources:
            return runSources(parsed.request);
        case CliCommandKind::Watch:
            return runWatch(parsed.request);
        case CliCommandKind::Trakt:
            return runTrakt(parsed.request);
        case CliCommandKind::PostProcess:
            return runPostProcess(parsed.request);
        case CliCommandKind::Kodi:
            return runKodi(parsed.request);
        case CliCommandKind::Server:
            return runServer(parsed.request);
        case CliCommandKind::Sets:
            return runSets(parsed.request);
        case CliCommandKind::Serve:
            return runServe(parsed.request);
    }

    return CliExitCode::UsageError;
}

CliExitCode CliApp::runInit(const CliRequest& req) {
    const std::string metaDir{joinPath(req.targetDir, ".tfm")};
    if (fs_.createDirs(metaDir) != tfm::file::FileError::Ok) {
        err_ << "Failed to create " << metaDir << "\n";
        return CliExitCode::RuntimeError;
    }

    const std::string cfgJson{
        "{\n  \"version\": 1,\n  \"type\": \"" +
        std::string{libraryKindLabel(req.libraryKind)} +
        "\"\n}\n"};
    const std::string cfgPath{joinPath(metaDir, "config.json")};
    if (fs_.writeAtomic(cfgPath, strToBytes(cfgJson)) != tfm::file::FileError::Ok) {
        err_ << "Failed to write " << cfgPath << "\n";
        return CliExitCode::RuntimeError;
    }

    if (req.jsonOutput) {
        out_ << "{\"ok\":true,\"config\":\"" << CliOutput::escapeJson(cfgPath)
             << "\",\"type\":\"" << libraryKindLabel(req.libraryKind) << "\"}\n";
    } else {
        out_ << "Initialized " << libraryKindLabel(req.libraryKind)
             << " library at " << req.targetDir << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runScan(const CliRequest& req) {
    tfm::file::CancelToken cancel{};
    const std::vector<std::string> dirs{
        req.scanDirs.empty() ? std::vector<std::string>{req.targetDir} : req.scanDirs};

    std::vector<tfm::file::ScanRootResult> rootResults{};
    if (tfm::file::FileScanner::scanMulti(fs_, dirs, req.scanSettings, cancel, rootResults) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan cancelled or failed\n";
        return CliExitCode::RuntimeError;
    }

    struct SourcedEntry final {
        std::string root{};
        tfm::file::ScannedEntry entry;
    };
    std::vector<SourcedEntry> allEntries{};

    for (tfm::file::ScanRootResult& res : rootResults) {
        if (res.error != tfm::file::FileError::Ok) {
            err_ << "Scan failed for " << res.rootDir << "\n";
            return CliExitCode::RuntimeError;
        }
        for (tfm::file::ScannedEntry& e : res.entries) {
            allEntries.push_back(SourcedEntry{res.rootDir, std::move(e)});
        }
    }

    if (req.groupMedia && req.libraryKind == LibraryKind::Movies) {
        tfm::media::MediaScanSettings mediaSettings{};
        std::vector<tfm::media::Movie> movies{};
        for (const tfm::file::ScanRootResult& res : rootResults) {
            std::vector<tfm::file::ScannedEntry> rootEntries{};
            for (const SourcedEntry& se : allEntries) {
                if (se.root == res.rootDir) {
                    rootEntries.push_back(se.entry);
                }
            }
            auto chunk{tfm::media::MediaLibraryIndexer::indexMovies(
                fs_, tfm::media::MediaId{1U}, res.rootDir, rootEntries, mediaSettings)};
            for (tfm::media::Movie& m : chunk) {
                movies.push_back(std::move(m));
            }
        }
        if (req.jsonOutput) {
            out_ << "{\"kind\":\"movies\",\"count\":" << movies.size() << ",\"movies\":[";
            for (std::size_t i{0U}; i < movies.size(); ++i) {
                if (i > 0U) {
                    out_ << ",";
                }
                out_ << "{\"title\":\"" << CliOutput::escapeJson(movies[i].title)
                     << "\",\"files\":" << movies[i].files.size() << "}";
            }
            out_ << "]}\n";
        } else {
            out_ << "Grouped " << movies.size() << " movie(s)\n";
            for (const tfm::media::Movie& m : movies) {
                out_ << "  " << m.title << " (" << m.files.size() << " files)\n";
            }
        }
        return CliExitCode::Ok;
    }

    tfm::media::BuiltinMediaProbe probe{};

    if (req.jsonOutput) {
        out_ << "{\"sources\":" << dirs.size() << ",\"count\":" << allEntries.size() << ",\"entries\":[";
        for (std::size_t i{0U}; i < allEntries.size(); ++i) {
            if (i > 0U) {
                out_ << ",";
            }
            const std::string full{joinPath(allEntries[i].root, allEntries[i].entry.path.view())};
            out_ << "{\"source\":\"" << CliOutput::escapeJson(allEntries[i].root)
                 << "\",\"path\":\"" << CliOutput::escapeJson(allEntries[i].entry.path.view())
                 << "\",\"size\":" << allEntries[i].entry.stat.sizeBytes;
            if (req.computeHash) {
                tfm::file::ContentHash digest{};
                if (tfm::file::ContentHasher::hashFile(fs_, full, cancel, digest) ==
                    tfm::file::FileError::Ok) {
                    out_ << ",\"sha256\":\"" << digest.toHexString() << "\"";
                }
            }
            if (req.probeMedia) {
                tfm::media::TechInfo info{};
                if (probe.probe(fs_, full, info) == tfm::media::ProbeError::Ok) {
                    out_ << ",\"container\":\"" << CliOutput::escapeJson(info.container) << "\"";
                }
            }
            out_ << "}";
        }
        out_ << "]}\n";
    } else {
        out_ << "Scanned " << allEntries.size() << " file(s) across " << dirs.size() << " source(s)\n";
        for (const SourcedEntry& se : allEntries) {
            out_ << "  [" << se.root << "] " << se.entry.path.view()
                 << " (" << tfm::file::formatFileSize(se.entry.stat.sizeBytes)
                 << ", " << tfm::file::formatEpochMs(se.entry.stat.mtimeMs) << ")\n";
        }
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runNfo(const CliRequest& req) {
    std::vector<std::uint8_t> raw{};
    if (fs_.readBytes(req.filePath, raw) != tfm::file::FileError::Ok) {
        err_ << "Cannot read NFO: " << req.filePath << "\n";
        return CliExitCode::RuntimeError;
    }

    std::string xml{};
    xml.reserve(raw.size());
    for (const std::uint8_t b : raw) {
        xml.push_back(static_cast<char>(b));
    }

    tfm::media::XmlError xmlErr{tfm::media::XmlError::Ok};
    std::string parsedTitle{};
    std::string convertedXml{};
    const tfm::media::NfoWriteOpts writeOpts{req.nfoDialect, req.nfoLockData, true};
    switch (req.nfoKind) {
        case NfoTargetKind::Movie: {
            tfm::media::Movie m{};
            xmlErr = tfm::media::NfoCodec::parseMovieNfo(xml, m);
            parsedTitle = m.title;
            if ((xmlErr == tfm::media::XmlError::Ok) && (req.nfoAction == NfoAction::Convert)) {
                convertedXml = tfm::media::NfoCodec::writeMovieNfo(m, writeOpts);
            }
            break;
        }
        case NfoTargetKind::TvShow: {
            tfm::media::TvShow s{};
            xmlErr = tfm::media::NfoCodec::parseTvShowNfo(xml, s);
            parsedTitle = s.title;
            if ((xmlErr == tfm::media::XmlError::Ok) && (req.nfoAction == NfoAction::Convert)) {
                convertedXml = tfm::media::NfoCodec::writeTvShowNfo(s, writeOpts);
            }
            break;
        }
        case NfoTargetKind::Episode: {
            tfm::media::Episode ep{};
            xmlErr = tfm::media::NfoCodec::parseEpisodeNfo(xml, ep);
            parsedTitle = ep.title;
            if ((xmlErr == tfm::media::XmlError::Ok) && (req.nfoAction == NfoAction::Convert)) {
                convertedXml = tfm::media::NfoCodec::writeEpisodeNfo(ep, writeOpts);
            }
            break;
        }
        case NfoTargetKind::Artist: {
            tfm::media::Artist a{};
            xmlErr = tfm::media::NfoCodec::parseArtistNfo(xml, a);
            parsedTitle = a.name;
            if ((xmlErr == tfm::media::XmlError::Ok) && (req.nfoAction == NfoAction::Convert)) {
                convertedXml = tfm::media::NfoCodec::writeArtistNfo(a, writeOpts);
            }
            break;
        }
        case NfoTargetKind::Album: {
            tfm::media::Album al{};
            xmlErr = tfm::media::NfoCodec::parseAlbumNfo(xml, al);
            parsedTitle = al.title;
            if ((xmlErr == tfm::media::XmlError::Ok) && (req.nfoAction == NfoAction::Convert)) {
                convertedXml = tfm::media::NfoCodec::writeAlbumNfo(al, writeOpts);
            }
            break;
        }
    }

    if (xmlErr != tfm::media::XmlError::Ok) {
        err_ << "Invalid NFO XML: " << req.filePath << "\n";
        return CliExitCode::RuntimeError;
    }

    if (req.nfoAction == NfoAction::Convert) {
        if (!req.exportOutPath.empty()) {
            std::vector<std::uint8_t> outBytes{};
            outBytes.reserve(convertedXml.size());
            for (const char ch : convertedXml) {
                outBytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
            }
            if (fs_.writeAtomic(req.exportOutPath, outBytes) != tfm::file::FileError::Ok) {
                err_ << "Failed to write converted NFO: " << req.exportOutPath << "\n";
                return CliExitCode::RuntimeError;
            }
            if (req.jsonOutput) {
                out_ << "{\"converted\":true,\"dialect\":\""
                     << tfm::media::NfoCodec::dialectSlug(req.nfoDialect)
                     << "\",\"out\":\"" << CliOutput::escapeJson(req.exportOutPath) << "\"}\n";
            } else {
                out_ << "Converted NFO (" << tfm::media::NfoCodec::dialectSlug(req.nfoDialect)
                     << ") -> " << req.exportOutPath << "\n";
            }
            return CliExitCode::Ok;
        }
        out_ << convertedXml;
        return CliExitCode::Ok;
    }

    const tfm::media::NfoDialect detected{tfm::media::NfoCodec::detectDialect(xml)};
    if (req.jsonOutput) {
        out_ << "{\"valid\":true,\"title\":\"" << CliOutput::escapeJson(parsedTitle)
             << "\",\"dialect\":\"" << tfm::media::NfoCodec::dialectSlug(detected) << "\"}\n";
    } else {
        out_ << "Valid NFO (" << tfm::media::NfoCodec::dialectSlug(detected) << "): "
             << parsedTitle << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runRename(const CliRequest& req) {
    tfm::file::ScanOptions opts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, opts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for rename root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    const std::vector<tfm::file::MediaGroup> groups{
        tfm::file::FileScanner::groupMedia(entries)};
    if (groups.empty()) {
        out_ << (req.jsonOutput ? "{\"planned\":0,\"applied\":0}\n" : "No media groups to rename\n");
        return CliExitCode::Ok;
    }

    const std::string renameDataDir{
        req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};
    const std::string journalPath{tfm::file::RenameJournalStore::defaultPath(renameDataDir)};

    std::string activeDirTpl{};
    std::string activeFileTpl{req.templateStr};
    bool cleanEmpty{req.cleanEmptyDirs};
    if (!req.renamePresetName.empty()) {
        std::vector<tfm::file::RenamerPreset> allPresets{tfm::file::RenamerPresets::builtInPresets()};
        std::vector<tfm::file::RenamerPreset> userPresets{};
        const std::string pPath{tfm::file::RenamerPresets::defaultPath(renameDataDir)};
        if (tfm::file::RenamerPresets::load(fs_, pPath, userPresets) == tfm::file::FileError::Ok) {
            allPresets.insert(allPresets.end(), userPresets.begin(), userPresets.end());
        }
        const tfm::file::RenamerPreset* found{
            tfm::file::RenamerPresets::findPreset(allPresets, req.renamePresetName)};
        if (found == nullptr) {
            err_ << "Unknown rename preset: " << req.renamePresetName << "\n";
            return CliExitCode::UsageError;
        }
        activeDirTpl = found->dirTemplate;
        if (activeFileTpl.empty()) {
            activeFileTpl = found->fileTemplate;
        }
        cleanEmpty = cleanEmpty || found->cleanupEmptyDirs;
    }

    std::size_t totalPlanned{0U};
    std::size_t totalApplied{0U};
    std::size_t totalRemovedDirs{0U};
    for (const tfm::file::MediaGroup& grp : groups) {
        tfm::file::RenameRequest rReq{
            req.targetDir, activeDirTpl, activeFileTpl, grp.primary.path, {}, {}};
        rReq.meta.title = req.title.empty() ? std::string{grp.primary.path.fileName()} : req.title;
        rReq.meta.year = req.year;
        if (req.probeMedia) {
            const tfm::media::BuiltinMediaProbe probe{};
            tfm::media::TechInfo tech{};
            if (probe.probe(fs_, joinPath(req.targetDir, grp.primary.path.view()), tech) ==
                tfm::media::ProbeError::Ok) {
                tfm::media::MediaBadgeFormatter::fillRenameMeta(tech, rReq.meta);
            }
        }
        for (const tfm::file::ScannedEntry& sc : grp.sidecars) {
            rReq.sidecarRels.push_back(sc.path);
        }

        const tfm::file::RenamePlan plan{tfm::file::RenamerEngine::buildPlan(rReq, fs_)};
        if (plan.error != tfm::file::RenameError::Ok) {
            err_ << "Rename plan failed: " << plan.detail << "\n";
            return CliExitCode::RuntimeError;
        }
        totalPlanned += plan.items.size();

        if (req.applyChanges) {
            tfm::file::RenameApplyOptions aOpts{};
            aOpts.journalPath = journalPath;
            aOpts.cleanupEmptyDirs = cleanEmpty;
            aOpts.rootDir = req.targetDir;
            const tfm::file::RenameResult res{
                tfm::file::RenamerEngine::applyPlanWithOpts(plan, fs_, aOpts)};
            if (res.error != tfm::file::RenameError::Ok) {
                if ((res.error == tfm::file::RenameError::Collision) &&
                    !journalPath.empty() && fs_.exists(journalPath)) {
                    err_ << "Rename blocked: pending recovery journal at " << journalPath
                         << " (run `tfm-cli doctor --recover`)\n";
                } else {
                    err_ << "Rename apply failed (rolledBack=" << (res.rolledBack ? "true" : "false")
                         << ")\n";
                }
                return CliExitCode::RuntimeError;
            }
            totalApplied += res.appliedCount;
            totalRemovedDirs += res.removedDirs;
        }
    }

    if (req.jsonOutput) {
        out_ << "{\"planned\":" << totalPlanned << ",\"applied\":" << totalApplied
             << ",\"removedDirs\":" << totalRemovedDirs << "}\n";
    } else {
        out_ << "Planned " << totalPlanned << " rename(s), applied " << totalApplied
             << ", removed " << totalRemovedDirs << " empty dir(s)\n";
    }
    return CliExitCode::Ok;
}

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

CliExitCode CliApp::runDup(const CliRequest& req) {
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScanRootResult> scanResults{};
    const tfm::file::FileError scanErr{
        tfm::file::FileScanner::scanMulti(fs_, req.scanDirs, req.scanSettings, cancel, scanResults)};
    if (scanErr != tfm::file::FileError::Ok) {
        err_ << "Duplicate scan failed to enumerate directories\n";
        return CliExitCode::RuntimeError;
    }

    if (req.dupMode == DupMode::ExactFiles) {
        const std::vector<tfm::file::ExactDupInput> inputs{
            tfm::file::ExactDuplicateFinder::fromScanResults(scanResults)};
        tfm::file::ExactDupOptions opts{};
        opts.strategy = req.dupVerify;
        opts.emptyPolicy = req.dupEmptyPolicy;
        opts.hardlinkPolicy = req.dupHardlinkPolicy;
        opts.minFileBytes = req.dupMinBytes;

        tfm::file::ExactDupReport report{};
        if (tfm::file::ExactDuplicateFinder::find(fs_, inputs, opts, cancel, report) !=
            tfm::file::FileError::Ok) {
            err_ << "Exact duplicate scan failed\n";
            return CliExitCode::RuntimeError;
        }

        if (req.jsonOutput) {
            out_ << "{\"mode\":\"files\",\"groupCount\":" << report.groups.size()
                 << ",\"reclaimableBytes\":" << report.totalWastedBytes << ",\"groups\":[";
            for (std::size_t g{0U}; g < report.groups.size(); ++g) {
                const tfm::file::ExactDupGroup& grp{report.groups[g]};
                if (g > 0U) {
                    out_ << ",";
                }
                out_ << "{\"id\":" << (g + 1U)
                     << ",\"fileSize\":" << grp.fileSize.value()
                     << ",\"byteVerified\":" << (grp.byteVerified ? "true" : "false")
                     << ",\"reclaimableBytes\":" << grp.wastedBytes() << ",\"items\":[";
                for (std::size_t k{0U}; k < grp.items.size(); ++k) {
                    if (k > 0U) {
                        out_ << ",";
                    }
                    out_ << "{\"path\":\"" << CliOutput::escapeJson(grp.items[k].fullPath)
                         << "\",\"sizeBytes\":" << grp.items[k].stat.sizeBytes
                         << ",\"recommendedKeep\":" << ((k == 0U) ? "true" : "false") << "}";
                }
                out_ << "]}";
            }
            out_ << "]}\n";
            return CliExitCode::Ok;
        }

        out_ << "Exact duplicates: " << report.groups.size() << " group(s), reclaimable "
             << tfm::file::formatFileSize(report.totalWastedBytes) << "\n";
        for (std::size_t g{0U}; g < report.groups.size(); ++g) {
            const tfm::file::ExactDupGroup& grp{report.groups[g]};
            out_ << "Group #" << (g + 1U) << " ("
                 << tfm::file::formatFileSize(grp.fileSize.value())
                 << " each, reclaimable "
                 << tfm::file::formatFileSize(grp.wastedBytes()) << ")\n";
            for (std::size_t k{0U}; k < grp.items.size(); ++k) {
                out_ << "  " << ((k == 0U) ? "[KEEP] " : "[DUP ] ")
                     << grp.items[k].fullPath << "\n";
            }
        }
        return CliExitCode::Ok;
    }

    // Perceptual & metadata media deduplication mode.
    tfm::media::BuiltinMediaProbe probe{};
    tfm::media::MediaScanSettings mediaCfg{};
    std::vector<tfm::media::MediaDupCandidate> candidates{};
    for (std::size_t r{0U}; r < scanResults.size(); ++r) {
        const tfm::file::ScanRootResult& rr{scanResults[r]};
        for (const tfm::file::ScannedEntry& entry : rr.entries) {
            if (entry.stat.isDirectory) {
                continue;
            }
            const bool isVid{entry.kind == tfm::file::MediaFileKind::Video};
            const bool isAud{entry.kind == tfm::file::MediaFileKind::Audio};
            if (!isVid && !isAud) {
                continue;
            }
            tfm::media::MediaDupCandidate cand{};
            cand.kind = isVid ? tfm::media::MediaDupKind::Video : tfm::media::MediaDupKind::Audio;
            cand.sourceId = tfm::media::MediaId{static_cast<std::uint64_t>(r + 1U)};
            cand.relativePath = entry.path.str();
            cand.fullPath = joinPath(rr.rootDir, cand.relativePath);
            cand.fileSize = tfm::file::FileSize{entry.stat.sizeBytes};
            cand.mtime = tfm::file::FileTimestamp{entry.stat.mtimeMs};
            (void)probe.probe(fs_, cand.fullPath, cand.tech);

            // Derive cleaned display title from filename stem for metadata fallback.
            std::string_view stem{cand.relativePath};
            const std::size_t slash{stem.find_last_of('/')};
            if (slash != std::string_view::npos) {
                stem = stem.substr(slash + 1U);
            }
            const std::size_t dot{stem.find_last_of('.')};
            if (dot != std::string_view::npos && dot > 0U) {
                stem = stem.substr(0U, dot);
            }
            cand.title = mediaCfg.cleanTitle(stem);
            if (isAud && slash != std::string_view::npos) {
                std::string_view parent{std::string_view{cand.relativePath}.substr(0U, slash)};
                const std::size_t pSlash{parent.find_last_of('/')};
                if (pSlash != std::string_view::npos) {
                    parent = parent.substr(pSlash + 1U);
                }
                cand.secondaryTitle = std::string{parent};
            }
            candidates.push_back(std::move(cand));
        }
    }

    auto decoder{tfm::media::MediaFingerprinter::createDecoder(
        req.dupDecoder, req.ffmpegPath, req.gstLaunchPath)};
    tfm::media::MediaDupOptions opts{};
    opts.filter = req.dupMediaFilter;
    opts.minConfidence = req.dupThreshold;
    opts.perceptualMode = (req.dupDecoder == tfm::media::MediaDecoderBackend::BuiltinOnly)
                              ? tfm::media::PerceptualMode::MetadataOnly
                              : tfm::media::PerceptualMode::Enabled;

    tfm::media::MediaDupReport report{};
    if (tfm::media::MediaDuplicateFinder::find(
            fs_, decoder.get(), nullptr, candidates, opts, cancel, report) !=
        tfm::file::FileError::Ok) {
        err_ << "Media duplicate scan failed\n";
        return CliExitCode::RuntimeError;
    }

    const auto formatReasons = [](std::uint8_t mask) -> std::string {
        std::string out{};
        const auto appendTag = [&out](std::string_view tag) {
            if (!out.empty()) {
                out.push_back(',');
            }
            out.append(tag);
        };
        if (tfm::media::hasReason(mask, tfm::media::MatchReason::VideoPerceptual)) {
            appendTag("video-fp");
        }
        if (tfm::media::hasReason(mask, tfm::media::MatchReason::AudioPerceptual)) {
            appendTag("audio-fp");
        }
        if (tfm::media::hasReason(mask, tfm::media::MatchReason::ExternalId)) {
            appendTag("external-id");
        }
        if (tfm::media::hasReason(mask, tfm::media::MatchReason::EpisodeNumber)) {
            appendTag("episode");
        }
        if (tfm::media::hasReason(mask, tfm::media::MatchReason::TitleAndDuration)) {
            appendTag("title-duration");
        }
        return out;
    };

    if (req.jsonOutput) {
        out_ << "{\"mode\":\"media\",\"groupCount\":" << report.groups.size()
             << ",\"reclaimableBytes\":" << report.totalReclaimableBytes << ",\"groups\":[";
        for (std::size_t g{0U}; g < report.groups.size(); ++g) {
            const tfm::media::MediaDupGroup& grp{report.groups[g]};
            if (g > 0U) {
                out_ << ",";
            }
            const int pct{static_cast<int>(grp.confidence * 100.0F)};
            out_ << "{\"id\":" << (g + 1U)
                 << ",\"kind\":\""
                 << ((grp.kind == tfm::media::MediaDupKind::Video) ? "video" : "audio")
                 << "\",\"confidencePct\":" << pct
                 << ",\"reasons\":\"" << CliOutput::escapeJson(formatReasons(grp.reasonMask))
                 << "\",\"reclaimableBytes\":" << grp.reclaimableBytes() << ",\"items\":[";
            for (std::size_t k{0U}; k < grp.items.size(); ++k) {
                const tfm::media::MediaDupItem& it{grp.items[k]};
                if (k > 0U) {
                    out_ << ",";
                }
                out_ << "{\"path\":\"" << CliOutput::escapeJson(it.candidate.fullPath)
                     << "\",\"sizeBytes\":" << it.candidate.fileSize.value()
                     << ",\"qualityScore\":" << it.qualityScore
                     << ",\"recommendedKeep\":" << (it.recommendedKeep ? "true" : "false") << "}";
            }
            out_ << "]}";
        }
        out_ << "]}\n";
        return CliExitCode::Ok;
    }

    out_ << "Media duplicates: " << report.groups.size() << " group(s), reclaimable "
         << tfm::file::formatFileSize(report.totalReclaimableBytes) << "\n";
    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::media::MediaDupGroup& grp{report.groups[g]};
        const int pct{static_cast<int>(grp.confidence * 100.0F)};
        out_ << "Group #" << (g + 1U) << " ["
             << ((grp.kind == tfm::media::MediaDupKind::Video) ? "video" : "audio")
             << "] " << pct << "% (" << formatReasons(grp.reasonMask) << ") reclaimable "
             << tfm::file::formatFileSize(grp.reclaimableBytes()) << "\n";
        for (const tfm::media::MediaDupItem& it : grp.items) {
            out_ << "  " << (it.recommendedKeep ? "[KEEP] " : "[DUP ] ")
                 << it.candidate.fullPath << " ("
                 << tfm::file::formatFileSize(it.candidate.fileSize.value()) << ")\n";
        }
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runUsage(const CliRequest& req) {
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScanRootResult> scanResults{};
    if (tfm::file::FileScanner::scanMulti(
            fs_, req.scanDirs, req.scanSettings, cancel, scanResults) != tfm::file::FileError::Ok) {
        err_ << "Usage scan failed to enumerate directories\n";
        return CliExitCode::RuntimeError;
    }

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::build(scanResults)};
    const tfm::file::DiskNode* const root{tree.nodeAt(0U)};
    const std::uint64_t totalBytes{(root != nullptr) ? root->totalBytes : 0U};
    const std::uint32_t totalFiles{(root != nullptr) ? root->fileCount : 0U};

    tfm::file::LayoutOptions opts{};
    opts.algorithm = req.usageAlgo;
    opts.maxVisibleDepth = req.usageDepth;
    opts.paddingPx = 0.0;

    if (req.jsonOutput) {
        out_ << "{\"layout\":\"" << tfm::file::TreemapLayout::algoName(req.usageAlgo)
             << "\",\"totalBytes\":" << totalBytes
             << ",\"fileCount\":" << totalFiles;
        if (req.usageAlgo == tfm::file::LayoutAlgorithm::Sunburst) {
            std::vector<tfm::file::LayoutArc> arcs{};
            tfm::file::TreemapLayout::computeSunburst(tree, 0U, opts, arcs);
            out_ << ",\"arcs\":[";
            for (std::size_t i{0U}; i < arcs.size(); ++i) {
                const tfm::file::DiskNode* const nd{tree.nodeAt(arcs[i].nodeIdx)};
                if (i > 0U) {
                    out_ << ",";
                }
                out_ << "{\"name\":\""
                     << CliOutput::escapeJson(nd != nullptr ? nd->name : "")
                     << "\",\"bytes\":" << (nd != nullptr ? nd->totalBytes : 0U)
                     << ",\"depth\":" << arcs[i].depth
                     << ",\"innerR\":" << arcs[i].innerRadius
                     << ",\"outerR\":" << arcs[i].outerRadius
                     << ",\"startDeg\":" << arcs[i].startAngleDeg
                     << ",\"sweepDeg\":" << arcs[i].sweepAngleDeg << "}";
            }
            out_ << "]}\n";
        } else {
            std::vector<tfm::file::LayoutRect> rects{};
            tfm::file::TreemapLayout::computeRects(
                tree, 0U, tfm::file::RectF{0.0, 0.0, 1000.0, 600.0}, opts, rects);
            out_ << ",\"rects\":[";
            for (std::size_t i{0U}; i < rects.size(); ++i) {
                const tfm::file::DiskNode* const nd{tree.nodeAt(rects[i].nodeIdx)};
                if (i > 0U) {
                    out_ << ",";
                }
                out_ << "{\"name\":\""
                     << CliOutput::escapeJson(nd != nullptr ? nd->name : "")
                     << "\",\"bytes\":" << (nd != nullptr ? nd->totalBytes : 0U)
                     << ",\"depth\":" << rects[i].depth
                     << ",\"x\":" << rects[i].bounds.x
                     << ",\"y\":" << rects[i].bounds.y
                     << ",\"w\":" << rects[i].bounds.w
                     << ",\"h\":" << rects[i].bounds.h << "}";
            }
            out_ << "]}\n";
        }
        return CliExitCode::Ok;
    }

    out_ << "Disk usage (" << tfm::file::TreemapLayout::algoName(req.usageAlgo)
         << "): " << tfm::file::formatFileSize(totalBytes)
         << " across " << totalFiles << " file(s)\n";
    const auto children{tree.childrenOf(0U)};
    const std::size_t limit{
        std::min<std::size_t>(children.size(), static_cast<std::size_t>(req.usageTop))};
    for (std::size_t i{0U}; i < limit; ++i) {
        const tfm::file::DiskNode* const ch{tree.nodeAt(children[i])};
        if (ch == nullptr) {
            continue;
        }
        const std::size_t filled{
            (totalBytes > 0U)
                ? static_cast<std::size_t>((ch->totalBytes * 10U) / totalBytes)
                : 0U};
        std::string bar(10U, '-');
        for (std::size_t b{0U}; b < filled && b < 10U; ++b) {
            bar[b] = '#';
        }
        out_ << "  [" << bar << "] " << tfm::file::formatFileSize(ch->totalBytes)
             << "  " << ch->name << (ch->isDirectory ? "/" : "") << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runSubs(const CliRequest& req) {
    if (req.subsAction == SubsAction::Hash) {
        std::uint64_t hashVal{0U};
        std::uint64_t fileSize{0U};
        const tfm::file::FileError err{
            tfm::scraper::OpenSubtitlesHash::compute(fs_, req.filePath, hashVal, fileSize)};
        if (err != tfm::file::FileError::Ok) {
            err_ << "Failed to compute OpenSubtitles hash (file must exist and be >= 64 KiB)\n";
            return CliExitCode::RuntimeError;
        }
        const std::string hex{tfm::scraper::OpenSubtitlesHash::toHex(hashVal)};
        if (req.jsonOutput) {
            out_ << "{\"path\":\"" << CliOutput::escapeJson(req.filePath)
                 << "\",\"moviehash\":\"" << hex
                 << "\",\"sizeBytes\":" << fileSize << "}\n";
        } else {
            out_ << hex << "  " << tfm::file::formatFileSize(fileSize)
                 << "  " << req.filePath << "\n";
        }
        return CliExitCode::Ok;
    }

    if (req.subsAction == SubsAction::Generate) {
        auto gen{tfm::media::createSubGenerator(req.asrBackend, req.asrWhisperBin)};
        if (!gen) {
            err_ << "No local Whisper ASR backend available (install whisper-cli or enable TFM_ENABLE_WHISPER)\n";
            return CliExitCode::RuntimeError;
        }
        auto decoder{tfm::media::MediaFingerprinter::createDecoder(
            tfm::media::MediaDecoderBackend::Auto)};
        tfm::media::AsrOptions asrOpts{};
        asrOpts.modelPath = req.asrModelPath;
        asrOpts.language = req.subsLang.empty() ? std::string{"auto"} : req.subsLang;
        asrOpts.taskMode = req.asrTaskMode;
        asrOpts.chunkSeconds = req.asrChunkSec;

        tfm::file::CancelToken cancel{};
        std::vector<tfm::media::SubtitleCue> cues{};
        const tfm::media::AsrError asrErr{
            gen->generate(fs_, decoder.get(), req.filePath, asrOpts, cancel, cues)};
        if (asrErr != tfm::media::AsrError::Ok) {
            err_ << "Subtitle generation failed\n";
            return CliExitCode::RuntimeError;
        }
        const std::string srtText{tfm::media::SrtCodec::formatSrt(cues)};
        tfm::scraper::SubtitleResult meta{};
        const auto parsedLang{tfm::scraper::LanguageCode::create(req.subsLang)};
        meta.language = parsedLang.has_value() ? *parsedLang : tfm::scraper::LanguageCode::english();
        meta.format = "srt";
        std::string savedPath{};
        const tfm::file::FileError saveErr{tfm::scraper::SubtitleDownloader::saveSidecar(
            fs_, req.filePath, meta, srtText,
            req.subsOverwrite ? tfm::scraper::SubtitleCollisionPolicy::Overwrite
                              : tfm::scraper::SubtitleCollisionPolicy::SkipExisting,
            tfm::scraper::HiSuffixPolicy::OmitHi, savedPath)};
        if (saveErr != tfm::file::FileError::Ok) {
            err_ << "Failed to save generated subtitle sidecar\n";
            return CliExitCode::RuntimeError;
        }
        if (req.jsonOutput) {
            out_ << "{\"status\":\"ok\",\"cues\":" << cues.size()
                 << ",\"savedPath\":\"" << CliOutput::escapeJson(savedPath) << "\"}\n";
        } else {
            out_ << "Generated " << cues.size() << " cue(s) -> " << savedPath << "\n";
        }
        return CliExitCode::Ok;
    }

    // Parse query preview from filename + CLI overrides (never echo API keys).
    const auto parsedLang{tfm::scraper::LanguageCode::create(req.subsLang)};
    const tfm::scraper::LanguageCode lang{
        parsedLang.has_value() ? *parsedLang : tfm::scraper::LanguageCode::english()};
    tfm::scraper::SubtitleQuery q{
        tfm::scraper::SubtitleDownloader::parseQueryFromPath(req.filePath, {lang})};
    if (!req.title.empty()) {
        q.title = req.title;
    }
    if (req.subsSeason > 0U) {
        q.seasonNumber = req.subsSeason;
    }
    if (req.subsEpisode > 0U) {
        q.episodeNumber = req.subsEpisode;
    }
    std::uint64_t hashVal{0U};
    std::uint64_t fileSize{0U};
    if (tfm::scraper::OpenSubtitlesHash::compute(fs_, req.filePath, hashVal, fileSize) ==
        tfm::file::FileError::Ok) {
        q.movieHash = tfm::scraper::OpenSubtitlesHash::toHex(hashVal);
        q.movieByteSize = fileSize;
    }

    if (req.jsonOutput) {
        out_ << "{\"status\":\"ready\",\"provider\":\"opensubtitles\",\"title\":\""
             << CliOutput::escapeJson(q.title) << "\",\"moviehash\":\"" << q.movieHash
             << "\",\"season\":" << q.seasonNumber << ",\"episode\":" << q.episodeNumber
             << ",\"language\":\"" << lang.view() << "\"}\n";
    } else {
        out_ << "Subtitle query ready: title=\"" << q.title << "\" hash="
             << (q.movieHash.empty() ? "(none)" : q.movieHash)
             << " S" << q.seasonNumber << "E" << q.episodeNumber
             << " lang=" << lang.view() << "\n";
    }
    return CliExitCode::Ok;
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

CliExitCode CliApp::runProbe(const CliRequest& req) {
    const tfm::media::BuiltinMediaProbe probe{};
    tfm::media::TechInfo info{};
    const tfm::media::ProbeError err{probe.probe(fs_, req.filePath, info)};
    if (err != tfm::media::ProbeError::Ok) {
        err_ << "Probe failed for: " << req.filePath << "\n";
        return CliExitCode::RuntimeError;
    }

    const std::vector<tfm::media::MediaBadge> badges{
        tfm::media::MediaBadgeFormatter::buildBadges(info)};
    const std::string summary{tfm::media::MediaBadgeFormatter::formatBadgeSummary(info)};

    if (req.jsonOutput) {
        out_ << "{\"path\":\"" << CliOutput::escapeJson(req.filePath)
             << "\",\"container\":\"" << CliOutput::escapeJson(info.container)
             << "\",\"durationMs\":" << info.durationMs
             << ",\"width\":" << info.width
             << ",\"height\":" << info.height
             << ",\"videoCodec\":\"" << CliOutput::escapeJson(info.videoCodec)
             << "\",\"bitDepth\":" << static_cast<unsigned>(info.videoBitDepth)
             << ",\"hdr\":\"" << tfm::media::hdrFormatSlug(info.hdrFormat)
             << "\",\"audioStreams\":[";
        for (std::size_t i{0U}; i < info.audioStreams.size(); ++i) {
            if (i > 0U) {
                out_ << ",";
            }
            const auto& a{info.audioStreams[i]};
            out_ << "{\"codec\":\"" << CliOutput::escapeJson(a.codec)
                 << "\",\"language\":\"" << CliOutput::escapeJson(a.language)
                 << "\",\"channels\":" << static_cast<unsigned>(a.channels)
                 << ",\"sampleRateHz\":" << a.sampleRateHz
                 << ",\"atmos\":" << (a.hasAtmos ? "true" : "false") << "}";
        }
        out_ << "],\"subtitleStreams\":[";
        for (std::size_t i{0U}; i < info.subtitleStreams.size(); ++i) {
            if (i > 0U) {
                out_ << ",";
            }
            const auto& s{info.subtitleStreams[i]};
            out_ << "{\"codec\":\"" << CliOutput::escapeJson(s.codec)
                 << "\",\"language\":\"" << CliOutput::escapeJson(s.language)
                 << "\",\"forced\":" << (s.isForced ? "true" : "false")
                 << ",\"hi\":" << (s.isHearingImpaired ? "true" : "false") << "}";
        }
        out_ << "],\"badges\":[";
        for (std::size_t i{0U}; i < badges.size(); ++i) {
            if (i > 0U) {
                out_ << ",";
            }
            out_ << "\"" << CliOutput::escapeJson(badges[i].label) << "\"";
        }
        out_ << "]}\n";
        return CliExitCode::Ok;
    }

    out_ << "File      : " << req.filePath << "\n"
         << "Container : " << info.container << "\n"
         << "Badges    : " << (summary.empty() ? "(none)" : summary) << "\n"
         << "Video     : " << info.width << "x" << info.height << " " << info.videoCodec
         << " (" << static_cast<unsigned>(info.videoBitDepth) << "-bit, "
         << tfm::media::hdrFormatSlug(info.hdrFormat) << ")\n"
         << "Audio     : " << info.audioStreams.size() << " track(s)\n"
         << "Subtitles : " << info.subtitleStreams.size() << " track(s)\n";
    return CliExitCode::Ok;
}

CliExitCode CliApp::runArtwork(const CliRequest& req) {
    if (req.artworkAction == ArtworkAction::Actors) {
        if (httpClient_ == nullptr) {
            err_ << "Error: No HTTP client configured for actor headshot caching\n";
            return CliExitCode::RuntimeError;
        }
        tfm::file::ScanOptions scanOpts{};
        tfm::file::CancelToken cancel{};
        std::vector<tfm::file::ScannedEntry> entries{};
        if (tfm::file::FileScanner::scan(fs_, req.targetDir, scanOpts, cancel, entries) !=
            tfm::file::FileError::Ok) {
            err_ << "Scan failed for artwork actors root: " << req.targetDir << "\n";
            return CliExitCode::RuntimeError;
        }
        tfm::media::MediaScanSettings mCfg{};
        mCfg.parseNfoOnScan = true;
        mCfg.probeMediaOnScan = false;
        std::vector<tfm::media::Movie> movies{
            tfm::media::MediaLibraryIndexer::indexMovies(
                fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
        tfm::scraper::ActorCacheOptions opts{};
        opts.overwriteExisting = req.subsOverwrite;
        std::size_t totalDownloaded{0U};
        std::size_t totalSkipped{0U};
        std::size_t totalFailed{0U};
        for (tfm::media::Movie& m : movies) {
            const tfm::scraper::ActorCacheReport rep{
                tfm::scraper::ActorThumbCache::cacheMovieActors(
                    *httpClient_, fs_, req.targetDir, m, opts, cancel)};
            totalDownloaded += rep.downloaded;
            totalSkipped += rep.skippedExisting;
            totalFailed += rep.failed;
        }
        if (req.jsonOutput) {
            out_ << "{\"movies\":" << movies.size()
                 << ",\"downloaded\":" << totalDownloaded
                 << ",\"skipped\":" << totalSkipped
                 << ",\"failed\":" << totalFailed << "}\n";
        } else {
            out_ << "Actor headshots: downloaded=" << totalDownloaded
                 << " skipped=" << totalSkipped
                 << " failed=" << totalFailed << "\n";
        }
        return CliExitCode::Ok;
    }

    tfm::scraper::ArtworkNamingConfig cfg{};
    const std::string tmpl{req.templateStr.empty()
                               ? tfm::scraper::ArtworkDownloader::selectTemplate(
                                     cfg, req.artworkKind, tfm::scraper::ScraperMediaKind::Movie)
                               : req.templateStr};
    std::string rendered{};
    if (tfm::scraper::ArtworkDownloader::renderName(
            tmpl, req.artworkStem, req.artworkKind, req.subsLang, "jpg", 0U, rendered) !=
        tfm::scraper::ArtworkError::Ok) {
        err_ << "Invalid artwork naming template\n";
        return CliExitCode::RuntimeError;
    }

    if (req.artworkAction == ArtworkAction::Save &&
        !tfm::scraper::ArtworkDownloader::isSafeHttpUrl(req.artworkUrl)) {
        err_ << "Unsafe or invalid artwork URL\n";
        return CliExitCode::RuntimeError;
    }

    const std::string_view kindSlug{
        tfm::scraper::ArtworkDownloader::artworkKindSlug(req.artworkKind)};
    if (req.jsonOutput) {
        out_ << "{\"status\":\"ready\",\"kind\":\"" << kindSlug
             << "\",\"targetDir\":\"" << CliOutput::escapeJson(req.targetDir)
             << "\",\"filename\":\"" << CliOutput::escapeJson(rendered) << "\"}\n";
    } else {
        out_ << "Artwork (" << kindSlug << ") -> " << joinPath(req.targetDir, rendered) << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runTrailer(const CliRequest& req) {
    tfm::scraper::ArtworkNamingConfig cfg{};
    if (!req.templateStr.empty()) {
        cfg.trailerTemplate = req.templateStr;
    }
    if (req.artworkAction == ArtworkAction::Search) {
        std::string preview{};
        if (tfm::scraper::ArtworkDownloader::renderName(
                cfg.trailerTemplate, req.artworkStem, tfm::media::ArtworkKind::Thumb,
                req.subsLang, "strm", 0U, preview) != tfm::scraper::ArtworkError::Ok) {
            err_ << "Invalid trailer naming template\n";
            return CliExitCode::RuntimeError;
        }
        if (req.jsonOutput) {
            out_ << "{\"status\":\"ready\",\"targetDir\":\"" << CliOutput::escapeJson(req.targetDir)
                 << "\",\"filename\":\"" << CliOutput::escapeJson(preview) << "\"}\n";
        } else {
            out_ << "Trailer target -> " << joinPath(req.targetDir, preview) << "\n";
        }
        return CliExitCode::Ok;
    }

    tfm::scraper::TrailerResult tr{};
    tr.url = req.artworkUrl;
    tr.language = req.subsLang;
    std::string savedPath{};
    const tfm::scraper::ArtworkCollisionPolicy pol{
        req.subsOverwrite ? tfm::scraper::ArtworkCollisionPolicy::Overwrite
                          : tfm::scraper::ArtworkCollisionPolicy::SkipExisting};
    tfm::scraper::ArtworkError err{tfm::scraper::ArtworkError::Ok};
    if (req.trailerMode == tfm::scraper::TrailerSaveMode::ExternalYtDlp) {
        tfm::scraper::YtDlpOptions ytOpts{};
        ytOpts.binaryPath = req.ytDlpPath;
        if (req.stillMaxHeight >= 240U) {
            ytOpts.maxHeight = req.stillMaxHeight;
        }
        tfm::file::CancelToken cancel{};
        err = tfm::scraper::ArtworkDownloader::downloadTrailerYtDlp(
            fs_, req.targetDir, req.artworkStem, tr, cfg, pol, ytOpts, cancel, savedPath);
    } else {
        err = tfm::scraper::ArtworkDownloader::saveTrailerStrm(
            fs_, req.targetDir, req.artworkStem, tr, cfg, pol, savedPath);
    }
    if (err != tfm::scraper::ArtworkError::Ok) {
        err_ << "Failed to save trailer\n";
        return CliExitCode::RuntimeError;
    }
    if (req.jsonOutput) {
        out_ << "{\"status\":\"saved\",\"savedPath\":\"" << CliOutput::escapeJson(savedPath) << "\"}\n";
    } else {
        out_ << "Saved trailer -> " << savedPath << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runFilter(const CliRequest& req) {
    tfm::file::ScanOptions opts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, opts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for filter root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = req.probeMedia;
    const std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
    const tfm::media::FacetCounts counts{tfm::media::MediaFilter::computeMovieCounts(movies)};

    std::vector<const tfm::media::Movie*> matched{};
    for (const tfm::media::Movie& m : movies) {
        if (tfm::media::MediaFilter::matchesMovie(m, req.filterCriteria)) {
            matched.push_back(&m);
        }
    }

    if (req.jsonOutput) {
        out_ << "{\"total\":" << counts.total
             << ",\"matched\":" << matched.size()
             << ",\"missingNfo\":" << counts.missingNfo
             << ",\"missingArtwork\":" << counts.missingArtwork
             << ",\"missingSubtitles\":" << counts.missingSubtitles
             << ",\"missingTrailer\":" << counts.missingTrailer
             << ",\"inMovieSet\":" << counts.inMovieSet
             << ",\"unwatched\":" << counts.unwatched
             << ",\"items\":[";
        for (std::size_t i{0U}; i < matched.size(); ++i) {
            if (i > 0U) {
                out_ << ",";
            }
            out_ << "{\"title\":\"" << CliOutput::escapeJson(matched[i]->title) << "\"}";
        }
        out_ << "]}\n";
    } else {
        out_ << "Matched " << matched.size() << " / " << counts.total
             << " movie(s) (missing NFO: " << counts.missingNfo
             << ", missing art: " << counts.missingArtwork
             << ", missing subs: " << counts.missingSubtitles << ")\n";
        for (const tfm::media::Movie* m : matched) {
            out_ << "  " << m->title << "\n";
        }
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runBatch(const CliRequest& req) {
    tfm::file::ScanOptions opts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, opts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for batch root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};

    std::vector<std::size_t> allIdx{};
    allIdx.reserve(movies.size());
    for (std::size_t i{0U}; i < movies.size(); ++i) {
        allIdx.push_back(i);
    }

    const tfm::media::BulkEditReport editRep{
        tfm::media::BulkMetadataEditor::applyMovies(movies, allIdx, req.batchPatch)};

    std::size_t nfoWritten{0U};
    if (req.batchWriteNfo && req.applyChanges) {
        const tfm::media::NfoWriteOpts nfoOpts{req.nfoDialect, req.nfoLockData, true};
        const tfm::media::BatchRunResult nfoRes{tfm::media::BatchMediaRunner::writeMovieNfos(
            fs_, req.targetDir, movies, cancel, {}, nfoOpts, req.nfoNamingPolicy)};
        nfoWritten = nfoRes.succeeded;
    }

    if (req.jsonOutput) {
        out_ << "{\"evaluated\":" << editRep.itemsEvaluated
             << ",\"modified\":" << editRep.itemsModified
             << ",\"fieldsChanged\":" << editRep.fieldsChanged
             << ",\"nfoWritten\":" << nfoWritten << "}\n";
    } else {
        out_ << "Batch edit: evaluated=" << editRep.itemsEvaluated
             << " modified=" << editRep.itemsModified
             << " nfoWritten=" << nfoWritten << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runExport(const CliRequest& req) {
    tfm::file::ScanOptions opts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, opts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for export root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::ExportOptions expOpts{};
    expOpts.format = req.exportFormat;
    if (expOpts.format == tfm::media::ExportFormat::CustomTemplate) {
        expOpts.customTemplate.row = req.templateStr;
        expOpts.customTemplate.escapeFormat = tfm::media::ExportFormat::Markdown;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = req.probeMedia;
    std::vector<tfm::media::ExportRow> rows{};
    if (req.libraryKind == LibraryKind::Files) {
        expOpts.catalogKind = tfm::media::ExportCatalogKind::Files;
        rows = tfm::media::CatalogExporter::fromFiles(entries);
    } else if (req.libraryKind == LibraryKind::TvShows) {
        expOpts.catalogKind = tfm::media::ExportCatalogKind::TvShows;
        const auto shows{tfm::media::MediaLibraryIndexer::indexTvShows(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
        rows = tfm::media::CatalogExporter::fromShows(shows);
    } else if (req.libraryKind == LibraryKind::Music) {
        expOpts.catalogKind = tfm::media::ExportCatalogKind::Music;
        const auto music{tfm::media::MediaLibraryIndexer::indexMusic(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
        rows = tfm::media::CatalogExporter::fromSongs(music.songs);
    } else {
        expOpts.catalogKind = tfm::media::ExportCatalogKind::Movies;
        const auto movies{tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
        std::vector<tfm::media::Movie> filtered{};
        for (const tfm::media::Movie& m : movies) {
            if (tfm::media::MediaFilter::matchesMovie(m, req.filterCriteria)) {
                filtered.push_back(m);
            }
        }
        rows = tfm::media::CatalogExporter::fromMovies(filtered);
    }

    if (!req.exportOutPath.empty()) {
        if (tfm::media::CatalogExporter::exportToFile(fs_, req.exportOutPath, rows, expOpts) !=
            tfm::file::FileError::Ok) {
            err_ << "Failed to write export file: " << req.exportOutPath << "\n";
            return CliExitCode::RuntimeError;
        }
        out_ << "Exported " << rows.size() << " row(s) -> " << req.exportOutPath << "\n";
        return CliExitCode::Ok;
    }

    std::string rendered{};
    if (!tfm::media::CatalogExporter::render(rows, expOpts, rendered)) {
        err_ << "Failed to render catalog export (invalid custom template)\n";
        return CliExitCode::RuntimeError;
    }
    out_ << rendered;
    return CliExitCode::Ok;
}

CliExitCode CliApp::runAspect(const CliRequest& req) {
    tfm::media::CompositeMediaProbe probe{};
    tfm::media::TechInfo tech{};
    (void)probe.probe(fs_, req.filePath, tech);

    tfm::media::AspectDetectOpts opts{};
    opts.backend = req.aspectBackend;
    opts.mode = req.aspectMode;
    opts.lumaLimit = req.aspectLumaLimit;
    opts.ffmpegBinary = req.ffmpegPath;
    opts.gstLaunchBinary = req.gstLaunchPath;

    tfm::file::CancelToken cancel{};
    tfm::media::AspectRatioResult res{};
    const tfm::media::AspectDetectError err{
        tfm::media::AspectRatioDetector::detect(fs_, req.filePath, tech, opts, cancel, res)};
    if (err != tfm::media::AspectDetectError::Ok) {
        err_ << "Aspect ratio detection failed for: " << req.filePath << "\n";
        return CliExitCode::RuntimeError;
    }

    if (req.jsonOutput) {
        out_ << "{\"rawAspectRatio\":" << res.rawAspectRatio
             << ",\"snappedAspectRatio\":" << res.snappedAspectRatio
             << ",\"label\":\"" << CliOutput::escapeJson(res.aspectLabel)
             << "\",\"cropWidth\":" << res.activeCrop.width
             << ",\"cropHeight\":" << res.activeCrop.height
             << ",\"cropX\":" << res.activeCrop.x
             << ",\"cropY\":" << res.activeCrop.y
             << ",\"hasLetterbox\":" << (res.hasLetterbox ? "true" : "false")
             << ",\"hasPillarbox\":" << (res.hasPillarbox ? "true" : "false")
             << ",\"isVariableAspect\":" << (res.isVariableAspect ? "true" : "false")
             << ",\"backend\":\"" << CliOutput::escapeJson(res.backendUsed) << "\"}\n";
    } else {
        out_ << "Aspect: " << (res.aspectLabel.empty() ? std::to_string(res.rawAspectRatio) : res.aspectLabel)
             << " (crop=" << res.activeCrop.width << "x" << res.activeCrop.height
             << "+" << res.activeCrop.x << "+" << res.activeCrop.y
             << ", letterbox=" << (res.hasLetterbox ? "yes" : "no")
             << ", pillarbox=" << (res.hasPillarbox ? "yes" : "no")
             << ", variable=" << (res.isVariableAspect ? "yes" : "no")
             << ", backend=" << res.backendUsed << ")\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runStill(const CliRequest& req) {
    tfm::media::CompositeMediaProbe probe{};
    tfm::media::TechInfo tech{};
    (void)probe.probe(fs_, req.filePath, tech);

    tfm::media::StillGrabOpts opts{};
    opts.backend = req.stillBackend;
    opts.format = req.stillFormat;
    opts.collision = req.subsOverwrite ? tfm::media::StillCollisionPolicy::Overwrite
                                       : tfm::media::StillCollisionPolicy::SkipExisting;
    opts.maxWidth = req.stillMaxWidth;
    opts.maxHeight = req.stillMaxHeight;
    opts.jpegQuality = req.stillQuality;
    opts.ffmpegBinary = req.ffmpegPath;
    opts.gstLaunchBinary = req.gstLaunchPath;

    tfm::file::CancelToken cancel{};
    if (req.stillCount > 1U) {
        std::string stem{req.artworkStem};
        if (stem.empty()) {
            const std::size_t slash{req.filePath.find_last_of("/\\")};
            const std::string base{(slash == std::string::npos) ? req.filePath : req.filePath.substr(slash + 1U)};
            const std::size_t dot{base.rfind('.')};
            stem = (dot == std::string::npos || dot == 0U) ? base : base.substr(0U, dot);
        }
        std::vector<tfm::media::StillGrabResult> results{};
        const tfm::media::StillGrabError err{tfm::media::StillFrameGrabber::grabBatch(
            fs_, req.filePath, tech.durationMs, req.stillCount, req.exportOutPath, stem, opts, cancel, results)};
        if (err != tfm::media::StillGrabError::Ok) {
            err_ << "Batch still grab failed for: " << req.filePath << "\n";
            return CliExitCode::RuntimeError;
        }
        if (req.jsonOutput) {
            out_ << "{\"saved\":[";
            for (std::size_t i{0U}; i < results.size(); ++i) {
                if (i > 0U) {
                    out_ << ",";
                }
                out_ << "{\"path\":\"" << CliOutput::escapeJson(results[i].savedPath)
                     << "\",\"bytes\":" << results[i].bytesWritten << "}";
            }
            out_ << "]}\n";
        } else {
            out_ << "Grabbed " << results.size() << " still(s) into " << req.exportOutPath << "\n";
        }
        return CliExitCode::Ok;
    }

    const std::uint64_t tsMs{req.stillHasAtMs ? req.stillAtMs : (tech.durationMs / 2ULL)};
    tfm::media::StillGrabResult one{};
    const tfm::media::StillGrabError err{tfm::media::StillFrameGrabber::grabStill(
        fs_, req.filePath, tsMs, req.exportOutPath, opts, cancel, one)};
    if (err != tfm::media::StillGrabError::Ok && err != tfm::media::StillGrabError::SkippedExisting) {
        err_ << "Still frame grab failed for: " << req.filePath << "\n";
        return CliExitCode::RuntimeError;
    }
    if (req.jsonOutput) {
        out_ << "{\"savedPath\":\"" << CliOutput::escapeJson(one.savedPath)
             << "\",\"bytes\":" << one.bytesWritten
             << ",\"skipped\":" << ((err == tfm::media::StillGrabError::SkippedExisting) ? "true" : "false")
             << ",\"backend\":\"" << CliOutput::escapeJson(one.backendUsed) << "\"}\n";
    } else if (err == tfm::media::StillGrabError::SkippedExisting) {
        out_ << "Skipped existing still: " << req.exportOutPath << "\n";
    } else {
        out_ << "Saved still -> " << one.savedPath << " (" << one.bytesWritten
             << " bytes, backend=" << one.backendUsed << ")\n";
    }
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

CliExitCode CliApp::runWatch(const CliRequest& req) {
    tfm::file::OsFileWatcher watcher{};
    for (const std::string& dir : req.scanDirs) {
        std::uint64_t wid{0U};
        if (watcher.addWatch(dir, wid) != tfm::file::WatchError::Ok) {
            err_ << "Cannot watch directory: " << dir << "\n";
            return CliExitCode::RuntimeError;
        }
    }

    tfm::file::DebounceConfig dCfg{};
    dCfg.idleWindowMs = static_cast<std::int64_t>(req.watchDebounceMs);
    dCfg.maxWaitMs = static_cast<std::int64_t>(req.watchDebounceMs) * 4;
    tfm::file::WatchDebouncer debouncer{dCfg};

    const auto startTp{std::chrono::steady_clock::now()};
    auto elapsedMs = [&startTp]() -> std::int64_t {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - startTp)
            .count();
    };

    std::uint32_t emitted{0U};
    std::vector<tfm::file::WatchEvent> events{};
    while (true) {
        const std::int64_t now{elapsedMs()};
        if ((req.watchTimeoutMs > 0U) && (now >= static_cast<std::int64_t>(req.watchTimeoutMs))) {
            break;
        }
        std::uint32_t waitMs{debouncer.nextTimeoutMs(now, 200U)};
        if (req.watchTimeoutMs > 0U) {
            const std::int64_t rem{static_cast<std::int64_t>(req.watchTimeoutMs) - now};
            if (rem < static_cast<std::int64_t>(waitMs)) {
                waitMs = (rem > 0) ? static_cast<std::uint32_t>(rem) : 0U;
            }
        }

        events.clear();
        if (watcher.pollEvents(waitMs, events)) {
            const std::int64_t evNow{elapsedMs()};
            for (const tfm::file::WatchEvent& ev : events) {
                debouncer.ingest(ev, evNow);
            }
        }

        const std::vector<tfm::file::DebouncedBatch> ready{debouncer.flushReady(elapsedMs())};
        for (const tfm::file::DebouncedBatch& batch : ready) {
            if (req.jsonOutput) {
                out_ << "{\"root\":\"" << CliOutput::escapeJson(batch.rootPath)
                     << "\",\"changed\":" << batch.changedRelPaths.size()
                     << ",\"overflowed\":" << (batch.overflowed ? "true" : "false") << "}\n";
            } else {
                out_ << "Watch batch [" << batch.rootPath << "]: "
                     << batch.changedRelPaths.size() << " path(s)"
                     << (batch.overflowed ? " (overflow)" : "") << "\n";
            }
            ++emitted;
            if ((req.watchMaxEvents > 0U) && (emitted >= req.watchMaxEvents)) {
                return CliExitCode::Ok;
            }
        }
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runTrakt(const CliRequest& req) {
    const std::string dataDir{
        req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};
    const std::string authPath{dataDir.empty() ? std::string{"trakt_auth.json"}
                                               : (dataDir + "/trakt_auth.json")};

    if (req.traktAction == TraktAction::Status) {
        tfm::scraper::TraktCredentials creds{};
        tfm::scraper::TraktTokenSet tokens{};
        (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
        if (req.jsonOutput) {
            out_ << "{\"authorized\":" << (tokens.isValid() ? "true" : "false")
                 << ",\"token\":\"" << CliOutput::escapeJson(tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken))
                 << "\",\"authPath\":\"" << CliOutput::escapeJson(authPath) << "\"}\n";
        } else {
            out_ << "Trakt status: " << (tokens.isValid() ? "authorized" : "not authorized")
                 << " (" << tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken) << ")\n";
        }
        return CliExitCode::Ok;
    }

    if (req.traktAction == TraktAction::Logout) {
        tfm::scraper::TraktCredentials creds{};
        tfm::scraper::TraktTokenSet tokens{};
        (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
        if (httpClient_ != nullptr && tokens.isValid()) {
            tfm::scraper::TraktAuthClient auth{*httpClient_};
            (void)auth.revokeToken(creds, tokens.accessToken);
        }
        (void)tfm::scraper::TraktAuthStore::clear(fs_, authPath);
        if (req.jsonOutput) {
            out_ << "{\"status\":\"logged-out\"}\n";
        } else {
            out_ << "Trakt disconnected.\n";
        }
        return CliExitCode::Ok;
    }

    if (httpClient_ == nullptr) {
        err_ << "Error: No HTTP client configured for Trakt network operations\n";
        return CliExitCode::RuntimeError;
    }

    if (req.traktAction == TraktAction::Auth) {
        tfm::scraper::TraktCredentials creds{};
        tfm::scraper::TraktTokenSet tokens{};
        (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
        if (!req.traktClientId.empty()) {
            creds.clientId = req.traktClientId;
        }
        if (!req.traktClientSecret.empty()) {
            creds.clientSecret = req.traktClientSecret;
        }
        tfm::scraper::TraktAuthClient auth{*httpClient_};
        if (req.traktDeviceCode.empty()) {
            tfm::scraper::TraktDeviceCode code{};
            const tfm::scraper::TraktAuthStatus st{auth.requestDeviceCode(creds, code)};
            if (st != tfm::scraper::TraktAuthStatus::Ok) {
                err_ << "Trakt auth error: " << tfm::scraper::TraktAuthClient::statusSlug(st) << "\n";
                return CliExitCode::RuntimeError;
            }
            (void)tfm::scraper::TraktAuthStore::save(fs_, authPath, creds, tokens);
            if (req.jsonOutput) {
                out_ << "{\"verificationUrl\":\"" << CliOutput::escapeJson(code.verificationUrl)
                     << "\",\"userCode\":\"" << CliOutput::escapeJson(code.userCode)
                     << "\",\"deviceCode\":\"" << CliOutput::escapeJson(code.deviceCode) << "\"}\n";
            } else {
                out_ << "Open " << code.verificationUrl << " and enter code: " << code.userCode
                     << "\nThen run: tfm-cli trakt auth --device-code " << code.deviceCode << "\n";
            }
            return CliExitCode::Ok;
        }
        const tfm::scraper::TraktAuthStatus st{
            auth.pollDeviceToken(creds, req.traktDeviceCode, tokens)};
        if (st != tfm::scraper::TraktAuthStatus::Ok) {
            err_ << "Trakt poll status: " << tfm::scraper::TraktAuthClient::statusSlug(st) << "\n";
            return CliExitCode::RuntimeError;
        }
        (void)tfm::scraper::TraktAuthStore::save(fs_, authPath, creds, tokens);
        if (req.jsonOutput) {
            out_ << "{\"authorized\":true,\"token\":\""
                 << CliOutput::escapeJson(tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken))
                 << "\"}\n";
        } else {
            out_ << "Trakt authorized ("
                 << tfm::scraper::TraktTokenSet::redactToken(tokens.accessToken) << ")\n";
        }
        return CliExitCode::Ok;
    }

    // TraktAction::Sync
    tfm::scraper::TraktCredentials creds{};
    tfm::scraper::TraktTokenSet tokens{};
    (void)tfm::scraper::TraktAuthStore::load(fs_, authPath, creds, tokens);
    if (!tokens.isValid()) {
        err_ << "Trakt not authorized. Run `tfm-cli trakt auth` first.\n";
        return CliExitCode::RuntimeError;
    }

    tfm::file::ScanOptions scanOpts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, scanOpts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for Trakt sync root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = false;
    std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
    std::vector<tfm::media::TvShow> shows{
        tfm::media::MediaLibraryIndexer::indexTvShows(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};

    tfm::scraper::TraktSyncClient sync{*httpClient_};
    tfm::scraper::TraktSyncReport rep{};
    const bool ok{sync.syncLibrary(creds, tokens, movies, shows, req.traktOpts, cancel, rep)};
    if (rep.tokenRefreshed) {
        (void)tfm::scraper::TraktAuthStore::save(fs_, authPath, creds, tokens);
    }
    if (!ok) {
        err_ << "Trakt sync failed: " << rep.errorMessage << "\n";
        return CliExitCode::RuntimeError;
    }
    if (req.jsonOutput) {
        out_ << "{\"moviesMatched\":" << rep.moviesMatched
             << ",\"episodesMatched\":" << rep.episodesMatched
             << ",\"pushedCollection\":" << rep.pushedCollection
             << ",\"pulledWatched\":" << rep.pulledWatched
             << ",\"pushedWatched\":" << rep.pushedWatched
             << ",\"pulledRatings\":" << rep.pulledRatings
             << ",\"pushedRatings\":" << rep.pushedRatings
             << ",\"dryRun\":" << (rep.dryRun ? "true" : "false") << "}\n";
    } else {
        out_ << rep.formatSummary() << "\n";
    }
    return CliExitCode::Ok;
}

CliExitCode CliApp::runPostProcess(const CliRequest& req) {
    const std::string dataDir{
        req.dataDir.empty() ? tfm::file::PlatformPaths::configDir() : req.dataDir};
    const std::string storePath{dataDir.empty() ? std::string{"post_process.json"}
                                                : (dataDir + "/post_process.json")};

    tfm::media::PostProcessStore store{};
    if (tfm::media::PostProcessStore::load(fs_, storePath, store) != tfm::file::FileError::Ok) {
        err_ << "Failed to load post_process.json from: " << storePath << "\n";
        return CliExitCode::RuntimeError;
    }

    if (req.postProcessAction == PostProcessCliAction::List) {
        if (req.jsonOutput) {
            out_ << "{\"count\":" << store.actions.size() << ",\"actions\":[";
            for (std::size_t i{0U}; i < store.actions.size(); ++i) {
                if (i > 0U) {
                    out_ << ",";
                }
                out_ << "{\"name\":\"" << CliOutput::escapeJson(store.actions[i].name)
                     << "\",\"mode\":\"" << tfm::media::PostProcessRunner::modeSlug(store.actions[i].mode)
                     << "\",\"trigger\":\"" << tfm::media::PostProcessRunner::triggerSlug(store.actions[i].trigger)
                     << "\",\"enabled\":" << (store.actions[i].enabled ? "true" : "false") << "}";
            }
            out_ << "]}\n";
        } else {
            out_ << "Post-process actions (" << store.actions.size() << "):\n";
            for (const tfm::media::PostProcessAction& a : store.actions) {
                out_ << "  " << a.name << " [" << tfm::media::PostProcessRunner::modeSlug(a.mode)
                     << ", " << tfm::media::PostProcessRunner::triggerSlug(a.trigger) << "]\n";
            }
        }
        return CliExitCode::Ok;
    }

    const tfm::media::PostProcessAction* act{store.findAction(req.postProcessName)};
    if (act == nullptr) {
        err_ << "Unknown post-process action: " << req.postProcessName << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::file::ScanOptions scanOpts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, scanOpts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for postprocess root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = false;
    const std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};

    tfm::media::SystemProcessRunner defaultRunner{};
    tfm::media::IProcessRunner& runner{
        (processRunner_ != nullptr) ? *processRunner_
                                    : static_cast<tfm::media::IProcessRunner&>(defaultRunner)};
    const bool dryRun{!req.applyChanges};
    std::size_t succeeded{0U};
    std::size_t failed{0U};
    for (const tfm::media::Movie& m : movies) {
        const tfm::media::PostProcessContext ctx{
            tfm::media::PostProcessContext::fromMovie(req.targetDir, m)};
        const tfm::media::PostProcessResult res{
            tfm::media::PostProcessRunner::execute(runner, *act, ctx, cancel, dryRun)};
        if (res.status == tfm::media::DecodeError::Ok) {
            ++succeeded;
        } else {
            ++failed;
        }
    }

    if (req.jsonOutput) {
        out_ << "{\"action\":\"" << CliOutput::escapeJson(act->name)
             << "\",\"dryRun\":" << (dryRun ? "true" : "false")
             << ",\"succeeded\":" << succeeded
             << ",\"failed\":" << failed << "}\n";
    } else {
        out_ << "Post-process '" << act->name << "': succeeded=" << succeeded
             << " failed=" << failed << "\n";
    }
    return (failed == 0U) ? CliExitCode::Ok : CliExitCode::RuntimeError;
}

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

CliExitCode CliApp::runSets(const CliRequest& req) {
    tfm::file::ScanOptions opts{};
    tfm::file::CancelToken cancel{};
    std::vector<tfm::file::ScannedEntry> entries{};
    if (tfm::file::FileScanner::scan(fs_, req.targetDir, opts, cancel, entries) !=
        tfm::file::FileError::Ok) {
        err_ << "Scan failed for sets root: " << req.targetDir << "\n";
        return CliExitCode::RuntimeError;
    }

    tfm::media::MediaScanSettings mCfg{};
    mCfg.probeMediaOnScan = false;
    const std::vector<tfm::media::Movie> movies{
        tfm::media::MediaLibraryIndexer::indexMovies(
            fs_, tfm::media::MediaId{1U}, req.targetDir, entries, mCfg)};
    const std::vector<tfm::media::MovieSetGroup> groups{
        tfm::media::MovieSetGrouper::groupMovies(movies)};

    if (req.setAction == "list") {
        if (req.jsonOutput) {
            out_ << "[";
            for (std::size_t i{0U}; i < groups.size(); ++i) {
                if (i > 0U) {
                    out_ << ",";
                }
                const auto& g{groups[i]};
                out_ << "{\"name\":\"" << CliOutput::escapeJson(g.set.name)
                     << "\",\"count\":" << g.movieIndices.size() << ",\"movies\":[";
                for (std::size_t j{0U}; j < g.movieIndices.size(); ++j) {
                    if (j > 0U) {
                        out_ << ",";
                    }
                    out_ << "\"" << CliOutput::escapeJson(movies[g.movieIndices[j]].title) << "\"";
                }
                out_ << "]}";
            }
            out_ << "]\n";
        } else {
            for (const auto& g : groups) {
                out_ << g.set.name << " (" << g.movieIndices.size() << ")\n";
            }
        }
        return CliExitCode::Ok;
    }

    for (const auto& g : groups) {
        if (!tfm::file::equalsIgnoreCase(g.set.name, req.setName)) {
            continue;
        }
        if (req.jsonOutput) {
            out_ << "{\"name\":\"" << CliOutput::escapeJson(g.set.name)
                 << "\",\"count\":" << g.movieIndices.size() << ",\"movies\":[";
            for (std::size_t j{0U}; j < g.movieIndices.size(); ++j) {
                if (j > 0U) {
                    out_ << ",";
                }
                out_ << "\"" << CliOutput::escapeJson(movies[g.movieIndices[j]].title) << "\"";
            }
            out_ << "]}\n";
        } else {
            out_ << g.set.name << ":\n";
            for (const std::size_t idx : g.movieIndices) {
                const tfm::media::Movie& m{movies[idx]};
                out_ << "  - " << m.title;
                if (m.year.has_value()) {
                    out_ << " (" << m.year->value() << ")";
                }
                out_ << "\n";
            }
        }
        return CliExitCode::Ok;
    }

    err_ << "Movie set not found: " << req.setName << "\n";
    return CliExitCode::RuntimeError;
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

    class CliJobSink final : public tfm::media::IApiJobSink {
    public:
        explicit CliJobSink(std::size_t maxJobs) : maxJobs_{maxJobs} {}
        tfm::media::ApiQueueResult enqueue(tfm::media::ApiJobKind kind,
                                           std::string_view) override {
            std::lock_guard<std::mutex> lk{mu_};
            if (jobs_.size() >= maxJobs_) {
                return {false, {}, "Queue full"};
            }
            const std::string id{"job-" + std::to_string(++nextId_)};
            jobs_.push_back({id, static_cast<std::uint8_t>(kind)});
            return {true, id, "queued"};
        }
        std::string statusJson() const override {
            std::lock_guard<std::mutex> lk{mu_};
            return "{\"queued\":" + std::to_string(jobs_.size()) + "}";
        }
    private:
        struct Entry final {
            std::string id{};
            std::uint8_t kind{0U};
        };
        std::size_t maxJobs_{64U};
        std::uint64_t nextId_{0U};
        mutable std::mutex mu_{};
        std::vector<Entry> jobs_{};
    };

    tfm::media::HttpServerConfig sCfg{};
    sCfg.host = req.apiHost.empty() ? cfg.apiHost : req.apiHost;
    sCfg.port = (req.apiPort > 0U) ? req.apiPort : cfg.apiPort;
    CliJobSink sink{sCfg.maxQueuedJobs};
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
