/// @file CliAppCatalog.cpp
/// @brief Catalog CliApp commands: nfo, rename, filter, batch, export, sets.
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
            if (probe.probe(fs_, tfm::file::joinRelPath(req.targetDir, grp.primary.path.view()), tech) ==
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


} // namespace tfm::cli
