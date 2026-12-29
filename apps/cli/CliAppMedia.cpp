/// @file CliAppMedia.cpp
/// @brief Media CliApp commands: dup, usage, subs, probe, aspect, still.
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
            cand.fullPath = tfm::file::joinRelPath(rr.rootDir, cand.relativePath);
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
        tfm::scraper::SubtitleEncoding encHint{tfm::scraper::SubtitleEncoding::Auto};
        if (tfm::file::equalsIgnoreCase(req.subsEncoding, "auto") || req.subsEncoding.empty()) {
            encHint = tfm::scraper::SubtitleEncoding::Auto;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "utf8")) {
            encHint = tfm::scraper::SubtitleEncoding::Utf8;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "utf16le")) {
            encHint = tfm::scraper::SubtitleEncoding::Utf16Le;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "utf16be")) {
            encHint = tfm::scraper::SubtitleEncoding::Utf16Be;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "cp1253") ||
                   tfm::file::equalsIgnoreCase(req.subsEncoding, "windows-1253")) {
            encHint = tfm::scraper::SubtitleEncoding::Windows1253;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "cp1252") ||
                   tfm::file::equalsIgnoreCase(req.subsEncoding, "windows-1252")) {
            encHint = tfm::scraper::SubtitleEncoding::Windows1252;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "cp1251") ||
                   tfm::file::equalsIgnoreCase(req.subsEncoding, "windows-1251")) {
            encHint = tfm::scraper::SubtitleEncoding::Windows1251;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "cp1250") ||
                   tfm::file::equalsIgnoreCase(req.subsEncoding, "windows-1250")) {
            encHint = tfm::scraper::SubtitleEncoding::Windows1250;
        } else if (tfm::file::equalsIgnoreCase(req.subsEncoding, "latin1") ||
                   tfm::file::equalsIgnoreCase(req.subsEncoding, "iso-8859-1")) {
            encHint = tfm::scraper::SubtitleEncoding::Iso88591;
        } else {
            err_ << "Error: Invalid subtitle encoding: " << req.subsEncoding << "\n";
            return CliExitCode::UsageError;
        }
        const tfm::file::FileError saveErr{tfm::scraper::SubtitleDownloader::saveSidecar(
            fs_, req.filePath, meta, srtText,
            req.subsOverwrite ? tfm::scraper::SubtitleCollisionPolicy::Overwrite
                              : tfm::scraper::SubtitleCollisionPolicy::SkipExisting,
            tfm::scraper::HiSuffixPolicy::OmitHi,
            tfm::scraper::EncodingPolicy::NormalizeToUtf8,
            encHint, savedPath)};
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


} // namespace tfm::cli
