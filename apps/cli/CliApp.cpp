/// @file CliApp.cpp
/// @brief Core CliApp constructor, dispatch, init, scan, and watch commands.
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
        case CliCommandKind::Scraper:
            return runScraper(parsed.request);
    }

    return CliExitCode::UsageError;
}

CliExitCode CliApp::runInit(const CliRequest& req) {
    const std::string metaDir{tfm::file::joinRelPath(req.targetDir, ".tfm")};
    if (fs_.createDirs(metaDir) != tfm::file::FileError::Ok) {
        err_ << "Failed to create " << metaDir << "\n";
        return CliExitCode::RuntimeError;
    }

    const std::string cfgJson{
        "{\n  \"version\": 1,\n  \"type\": \"" +
        std::string{libraryKindLabel(req.libraryKind)} +
        "\"\n}\n"};
    const std::string cfgPath{tfm::file::joinRelPath(metaDir, "config.json")};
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
            const std::string full{tfm::file::joinRelPath(allEntries[i].root, allEntries[i].entry.path.view())};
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


} // namespace tfm::cli
