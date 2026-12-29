/// @file TuiActions.cpp
/// @brief Implementation of zero-Qt Tier 1 action handlers for tfm-tui parity features.
#include "TuiActions.h"

#include "AsciiUtils.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ActorThumbCache.h"
#include "ArtworkDownloader.h"
#include "BoundedApiJobQueue.h"
#include "BulkMetadataEditor.h"
#include "CancelToken.h"
#include "CatalogExporter.h"
#include "CompositeMediaProbe.h"
#include "DisplayFormat.h"
#include "ExternalWhisperGenerator.h"
#include "FileValueObjects.h"
#include "HttpApiRouter.h"
#include "HttpApiServer.h"
#include "IScraper.h"
#include "LocalFolderSyncChannel.h"
#include "MediaDuplicateFinder.h"
#include "MovieSetGrouper.h"
#include "MediaFilter.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"
#include "RenameJournal.h"
#include "ScraperConfigStore.h"
#include "ScraperDoctor.h"
#include "TempFileCleaner.h"
#include "TraktAuth.h"
#include "TraktSyncClient.h"
#include "OpenSubtitlesHash.h"
#include "ProcessPipe.h"
#include "SubtitleDownloader.h"
#include "SyncEngine.h"
#include "SyncPlanOverrides.h"
#include "SyncValueObjects.h"
#include "TuiState.h"

namespace tfm::tui {
namespace {

[[nodiscard]] std::string resolveSourceRoot(const tfm::media::LibraryWorkspace* ws,
                                            tfm::media::DataSourceKind kind) {
    if (ws == nullptr) {
        return {};
    }
    for (const tfm::media::ManagedDataSource& src : ws->sources()) {
        if (src.source.kind == kind) {
            return src.source.rootPath;
        }
    }
    if (!ws->sources().empty()) {
        return ws->sources()[0U].source.rootPath;
    }
    return {};
}

[[nodiscard]] std::vector<std::size_t> collectTargetRows(const TuiState& state,
                                                         std::size_t totalCount) {
    std::vector<std::size_t> rows{};
    for (std::size_t i{0U}; (i < state.multiSelected.size()) && (i < totalCount); ++i) {
        if (state.multiSelected[i] != 0U) {
            rows.push_back(i);
        }
    }
    if (rows.empty() && (state.selectedIdx < totalCount)) {
        rows.push_back(state.selectedIdx);
    }
    return rows;
}

[[nodiscard]] bool probeToolAvailable(std::string_view binary) {
    std::string resolved{};
    return tfm::media::findExecutableInPath(binary, resolved);
}

[[nodiscard]] bool hasFacetSyntax(std::string_view query) noexcept {
    return query.find(':') != std::string_view::npos;
}

} // namespace

void TuiActions::buildRenamePreview(TuiState& state, TuiActionContext& ctx) {
    ctx.renamePlan = tfm::file::RenamePlan{};
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr) || ctx.workspace->movies().empty()) {
        return;
    }
    if (state.selectedIdx >= ctx.workspace->movies().size()) {
        return;
    }
    const tfm::media::Movie& m{ctx.workspace->movies()[state.selectedIdx]};
    if (m.files.empty()) {
        state.modalLines = {"No primary file attached to selected movie"};
        return;
    }
    const std::optional<tfm::file::RelativePath> prim{
        tfm::file::RelativePath::create(m.files[0U].relativePath)};
    if (!prim.has_value()) {
        state.modalLines = {"Invalid relative path on selected movie"};
        return;
    }

    std::vector<tfm::file::RelativePath> sidecars{};
    for (std::size_t i{1U}; i < m.files.size(); ++i) {
        const auto sc{tfm::file::RelativePath::create(m.files[i].relativePath)};
        if (sc.has_value()) {
            sidecars.push_back(*sc);
        }
    }
    tfm::file::RenameMetadata meta{};
    meta.title = m.title;
    meta.year = m.year.has_value() ? m.year->value() : 0U;
    const tfm::file::RenameRequest req{
        resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies),
        std::string{},
        state.renameTemplate.empty() ? std::string{"${title} (${year})"} : state.renameTemplate,
        *prim,
        std::move(sidecars),
        std::move(meta)};

    ctx.renamePlan = tfm::file::RenamerEngine::buildPlan(req, *ctx.fs);
    state.modalLines.clear();
    if (ctx.renamePlan.error != tfm::file::RenameError::Ok) {
        state.modalLines.push_back("Rename error: " + ctx.renamePlan.detail);
        return;
    }
    for (const tfm::file::RenameItem& item : ctx.renamePlan.items) {
        state.modalLines.push_back(item.fromPath + " -> " + item.toPath);
    }
    if (state.modalLines.empty()) {
        state.modalLines.push_back("No rename changes needed");
    }
}

void TuiActions::applyRenamePlan(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.fs == nullptr) || ctx.renamePlan.items.empty() ||
        (ctx.renamePlan.error != tfm::file::RenameError::Ok)) {
        return;
    }
    const std::string journalPath{
        (ctx.workspace != nullptr)
            ? tfm::file::RenameJournalStore::defaultPath(ctx.workspace->dataDir())
            : std::string{}};
    const tfm::file::RenameResult res{
        tfm::file::RenamerEngine::applyPlan(ctx.renamePlan, *ctx.fs, journalPath)};
    if (res.error == tfm::file::RenameError::Ok) {
        state.statusText =
            "Rename applied (" + std::to_string(res.appliedCount) + " file(s))";
    } else if ((res.error == tfm::file::RenameError::Collision) &&
               !journalPath.empty() && ctx.fs->exists(journalPath)) {
        state.statusText = "Rename blocked: pending recovery journal exists";
    } else {
        state.statusText = "Rename failed (rolled back)";
    }
    ctx.renamePlan = tfm::file::RenamePlan{};
}

void TuiActions::searchArtwork(TuiState& state, TuiActionContext& ctx) {
    ctx.artCandidates.clear();
    ctx.trailerCandidates.clear();
    if (ctx.registry == nullptr) {
        return;
    }

    tfm::media::ExternalId extId{"603", tfm::media::ExternalProvider::Tmdb, true};
    if ((ctx.workspace != nullptr) && (state.selectedIdx < ctx.workspace->movies().size())) {
        const tfm::media::Movie& m{ctx.workspace->movies()[state.selectedIdx]};
        if (!m.externalIds.empty()) {
            extId = m.externalIds[0U];
        }
    }

    std::vector<tfm::scraper::IArtworkScraper*> artProvs{};
    std::vector<tfm::scraper::ITrailerScraper*> trProvs{};
    const auto allProvs{ctx.registry->listAll()};
    for (const auto& p : allProvs) {
        if (!p) {
            continue;
        }
        const auto artP{std::dynamic_pointer_cast<tfm::scraper::IArtworkScraper>(p)};
        if (artP) {
            artProvs.push_back(artP.get());
        }
        const auto trP{std::dynamic_pointer_cast<tfm::scraper::ITrailerScraper>(p)};
        if (trP) {
            trProvs.push_back(trP.get());
        }
    }

    if (!artProvs.empty()) {
        static_cast<void>(tfm::scraper::ArtworkDownloader::aggregateArtwork(
            artProvs, extId, tfm::scraper::ScraperMediaKind::Movie,
            tfm::scraper::LanguageCode::english(), ctx.artCandidates));
        tfm::scraper::ArtworkQualityPolicy artPolicy{};
        artPolicy.preferTextless = true;
        tfm::scraper::ArtworkDownloader::rankArtwork(
            ctx.artCandidates, tfm::scraper::LanguageCode::english(), artPolicy);
    }
    if (!trProvs.empty()) {
        static_cast<void>(tfm::scraper::ArtworkDownloader::aggregateTrailers(
            trProvs, extId, tfm::scraper::ScraperMediaKind::Movie,
            tfm::scraper::LanguageCode::english(), ctx.trailerCandidates));
    }

    state.modalLines.clear();
    for (const tfm::scraper::ArtworkCandidate& c : ctx.artCandidates) {
        std::string line{"["};
        line.append(tfm::scraper::ArtworkDownloader::artworkKindSlug(c.kind));
        line.append("] ");
        if (c.width > 0U && c.height > 0U) {
            line.append(std::to_string(c.width) + "x" + std::to_string(c.height) + " ");
        }
        line.append(c.url);
        state.modalLines.push_back(std::move(line));
    }
    for (const tfm::scraper::TrailerResult& t : ctx.trailerCandidates) {
        state.modalLines.push_back("[TRAILER] " + t.name + " (" + t.quality + ") -> " + t.url);
    }
    if (state.modalLines.empty()) {
        state.modalLines.push_back("No artwork or trailers found");
    }
}

void TuiActions::saveArtwork(TuiState& state, TuiActionContext& ctx) {
    if (ctx.fs == nullptr) {
        return;
    }
    const std::string targetDir{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
    const std::string dir{targetDir.empty() ? "." : targetDir};
    std::string stem{"media"};
    if ((ctx.workspace != nullptr) && (state.selectedIdx < ctx.workspace->movies().size())) {
        stem = ctx.workspace->movies()[state.selectedIdx].title;
    }
    tfm::scraper::ArtworkNamingConfig cfg{};
    std::string saved{};

    if (state.actionIndex < ctx.artCandidates.size()) {
        if (ctx.http == nullptr) {
            state.statusText = "Artwork: no HTTP client configured";
            return;
        }
        const tfm::scraper::ArtworkError err{tfm::scraper::ArtworkDownloader::downloadArtwork(
            *ctx.http, *ctx.fs, dir, stem, ctx.artCandidates[state.actionIndex],
            tfm::scraper::ScraperMediaKind::Movie, cfg,
            tfm::scraper::ArtworkCollisionPolicy::Overwrite, saved)};
        state.statusText = (err == tfm::scraper::ArtworkError::Ok)
                               ? ("Saved artwork -> " + saved)
                               : "Artwork save failed";
        return;
    }

    const std::size_t trIdx{state.actionIndex - ctx.artCandidates.size()};
    if (trIdx < ctx.trailerCandidates.size()) {
        const tfm::scraper::ArtworkError err{tfm::scraper::ArtworkDownloader::saveTrailerStrm(
            *ctx.fs, dir, stem, ctx.trailerCandidates[trIdx], cfg,
            tfm::scraper::ArtworkCollisionPolicy::Overwrite, saved)};
        state.statusText = (err == tfm::scraper::ArtworkError::Ok)
                               ? ("Saved trailer -> " + saved)
                               : "Trailer save failed";
    }
}

void TuiActions::searchSubtitles(TuiState& state, TuiActionContext& ctx) {
    ctx.subCandidates.clear();
    if ((ctx.registry == nullptr) || (ctx.fs == nullptr)) {
        return;
    }
    std::string videoPath{};
    if ((ctx.workspace != nullptr) && (state.selectedIdx < ctx.workspace->movies().size()) &&
        !ctx.workspace->movies()[state.selectedIdx].files.empty()) {
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
        const std::string& rel{ctx.workspace->movies()[state.selectedIdx].files[0U].relativePath};
        videoPath = root.empty() ? rel : (root + "/" + rel);
    } else {
        const std::vector<std::size_t> vis{TuiController::visibleIndices(state)};
        if (state.selectedIdx < vis.size()) {
            videoPath = state.items[vis[state.selectedIdx]].filePath;
        }
    }
    std::vector<tfm::scraper::ISubtitleScraper*> subProvs{};
    const auto allProvs{ctx.registry->listAll()};
    for (const auto& p : allProvs) {
        const auto sp{std::dynamic_pointer_cast<tfm::scraper::ISubtitleScraper>(p)};
        if (sp) {
            subProvs.push_back(sp.get());
        }
    }
    if (subProvs.empty()) {
        state.modalLines = {"No subtitle providers registered"};
        return;
    }

    tfm::scraper::SubtitleQuery q{tfm::scraper::SubtitleDownloader::parseQueryFromPath(videoPath)};
    static_cast<void>(tfm::scraper::SubtitleDownloader::aggregateSearch(
        *ctx.fs, subProvs, videoPath, std::move(q), ctx.subCandidates));
    tfm::scraper::SubtitleMatchContext matchCtx{};
    matchCtx.videoFileName = videoPath;
    if ((ctx.workspace != nullptr) && (state.selectedIdx < ctx.workspace->movies().size()) &&
        !ctx.workspace->movies()[state.selectedIdx].files.empty()) {
        const double fps{ctx.workspace->movies()[state.selectedIdx].files[0U].tech.frameRateFps};
        if (fps > 0.0) {
            matchCtx.videoFps = static_cast<float>(fps);
        }
    }
    tfm::scraper::SubtitleDownloader::rankCandidates(ctx.subCandidates, matchCtx);

    state.modalLines.clear();
    for (const tfm::scraper::SubtitleResult& s : ctx.subCandidates) {
        std::string line{s.hashMatched ? "[HASH] " : "[NAME] "};
        line.append("[");
        line.append(s.language.view());
        line.append("] ");
        line.append(s.releaseName.empty() ? s.fileName : s.releaseName);
        state.modalLines.push_back(std::move(line));
    }
    if (state.modalLines.empty()) {
        state.modalLines.push_back("No subtitles found (press G for local Whisper ASR)");
    }
}

void TuiActions::downloadSubtitle(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.registry == nullptr) || (ctx.fs == nullptr) ||
        (state.actionIndex >= ctx.subCandidates.size())) {
        return;
    }
    const tfm::scraper::SubtitleResult& cand{ctx.subCandidates[state.actionIndex]};
    std::shared_ptr<tfm::scraper::IScraperProvider> base{};
    if (cand.providerId.has_value()) {
        base = ctx.registry->findById(cand.providerId->view());
    }
    const auto sp{std::dynamic_pointer_cast<tfm::scraper::ISubtitleScraper>(base)};
    if (!sp) {
        state.statusText = "Subtitle: provider unavailable";
        return;
    }
    std::string payload{};
    if (sp->downloadSubtitle(cand, payload, nullptr) != tfm::scraper::ScraperError::Ok) {
        state.statusText = "Subtitle download failed";
        return;
    }
    std::string videoPath{"video.mkv"};
    if ((ctx.workspace != nullptr) && (state.selectedIdx < ctx.workspace->movies().size()) &&
        !ctx.workspace->movies()[state.selectedIdx].files.empty()) {
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
        const std::string& rel{ctx.workspace->movies()[state.selectedIdx].files[0U].relativePath};
        videoPath = root.empty() ? rel : (root + "/" + rel);
    } else {
        const std::vector<std::size_t> vis{TuiController::visibleIndices(state)};
        if ((state.selectedIdx < vis.size()) && !state.items[vis[state.selectedIdx]].filePath.empty()) {
            videoPath = state.items[vis[state.selectedIdx]].filePath;
        }
    }
    std::string saved{};
    const tfm::file::FileError fErr{tfm::scraper::SubtitleDownloader::saveSidecar(
        *ctx.fs, videoPath, cand, payload,
        tfm::scraper::SubtitleCollisionPolicy::Overwrite,
        tfm::scraper::HiSuffixPolicy::OmitHi,
        tfm::scraper::EncodingPolicy::NormalizeToUtf8,
        tfm::scraper::SubtitleEncoding::Auto, saved)};
    state.statusText = (fErr == tfm::file::FileError::Ok)
                           ? ("Saved subtitle -> " + saved)
                           : "Subtitle save failed";
}

void TuiActions::generateSubtitle(TuiState& state, TuiActionContext&) {
    state.statusText = "Whisper ASR: configure whisper-cli and model via tfm-cli subs generate";
}

void TuiActions::planSync(TuiState& state, TuiActionContext& ctx) {
    ctx.hasSyncPlan = false;
    state.syncRowSkipped.clear();
    if ((ctx.fs == nullptr) || ctx.syncLocalDir.empty() || ctx.syncRemoteDir.empty()) {
        return;
    }
    const auto nodeId{tfm::sync::NodeId::create("tfm-tui")};
    if (!nodeId.has_value()) {
        return;
    }
    tfm::sync::LocalFolderConfig folderCfg{};
    folderCfg.remoteRoot = ctx.syncRemoteDir;
    tfm::sync::LocalFolderSyncChannel channel{*ctx.fs, std::move(folderCfg)};
    tfm::sync::SyncConfig cfg{};
    cfg.variant = ctx.syncVariant;
    cfg.conflictPolicy = ctx.syncConflict;
    tfm::sync::SyncEngine engine{*ctx.fs, ctx.syncLocalDir, channel, *nodeId, cfg};
    std::size_t filtered{0U};
    if (engine.planOnce(ctx.syncPlan, filtered) != tfm::sync::SyncError::Ok) {
        state.modalLines = {"Sync planning failed"};
        return;
    }
    ctx.hasSyncPlan = true;
    state.modalLines.clear();
    state.syncRowSkipped.assign(ctx.syncPlan.actions.size(), 0U);
    for (const tfm::sync::SyncAction& act : ctx.syncPlan.actions) {
        const char* tag{"SYNC"};
        if (act.kind == tfm::sync::SyncActionKind::PushFile) {
            tag = "PUSH";
        } else if (act.kind == tfm::sync::SyncActionKind::PullFile) {
            tag = "PULL";
        } else if (act.kind == tfm::sync::SyncActionKind::Conflict) {
            tag = "CONF";
        }
        const std::string relPath{
            act.localEntry.has_value()
                ? act.localEntry->path.str()
                : (act.remoteEntry.has_value() ? act.remoteEntry->path.str() : std::string{})};
        state.modalLines.push_back(std::string{"[x] ["} + tag + "] " + relPath);
    }
    if (state.modalLines.empty()) {
        state.modalLines.push_back("Folders are already in sync");
    }
}

void TuiActions::applySync(TuiState& state, TuiActionContext& ctx) {
    if (!ctx.hasSyncPlan || (ctx.fs == nullptr) || ctx.syncLocalDir.empty() ||
        ctx.syncRemoteDir.empty()) {
        return;
    }
    std::vector<tfm::sync::SyncActionOverride> ovrs(
        ctx.syncPlan.actions.size(), tfm::sync::SyncActionOverride::Default);
    for (std::size_t i{0U}; (i < state.syncRowSkipped.size()) && (i < ovrs.size()); ++i) {
        if (state.syncRowSkipped[i] != 0U) {
            ovrs[i] = tfm::sync::SyncActionOverride::Skip;
        }
    }
    const tfm::sync::SyncPlan effective{
        tfm::sync::SyncPlanOverrides::applyAll(ctx.syncPlan, ovrs)};
    const auto nodeId{tfm::sync::NodeId::create("tfm-tui")};
    if (!nodeId.has_value()) {
        return;
    }
    tfm::sync::LocalFolderConfig folderCfg{};
    folderCfg.remoteRoot = ctx.syncRemoteDir;
    tfm::sync::LocalFolderSyncChannel channel{*ctx.fs, std::move(folderCfg)};
    tfm::sync::SyncConfig cfg{};
    cfg.variant = ctx.syncVariant;
    cfg.conflictPolicy = ctx.syncConflict;
    tfm::sync::SyncEngine engine{*ctx.fs, ctx.syncLocalDir, channel, *nodeId, cfg};
    tfm::sync::SyncSummary summary{};
    const tfm::sync::SyncError err{engine.executePlan(effective, summary)};
    ctx.hasSyncPlan = false;
    if (err == tfm::sync::SyncError::Ok || err == tfm::sync::SyncError::ConflictPending) {
        state.syncStatus = "Pushed:" + std::to_string(summary.pushedFiles) +
                           " Pulled:" + std::to_string(summary.pulledFiles);
        state.statusText = "Sync complete (" + state.syncStatus + ")";
    } else {
        state.statusText = "Sync execution failed";
    }
}

bool TuiActions::applyBulkEdit(TuiState& state, TuiActionContext& ctx) {
    if (ctx.workspace == nullptr) {
        state.statusText = "Bulk edit: no workspace attached";
        return false;
    }
    tfm::media::BulkEditPatch patch{};
    if (state.bulkWatchedMode == 1U) {
        patch.watchedEdit = tfm::media::WatchedEdit::MarkWatched;
    } else if (state.bulkWatchedMode == 2U) {
        patch.watchedEdit = tfm::media::WatchedEdit::MarkUnwatched;
    }
    if (!state.bulkTagInput.empty()) {
        patch.tagsMode = tfm::media::ListEditMode::Add;
        patch.tags = tfm::media::BulkMetadataEditor::parseTokenList(state.bulkTagInput);
    }
    if (tfm::media::BulkMetadataEditor::isNoOp(patch)) {
        state.statusText = "Bulk edit: no changes specified";
        return false;
    }

    tfm::media::BulkEditReport rep{};
    if (state.activeTab == TuiTab::Movies) {
        std::vector<tfm::media::Movie> movies{ctx.workspace->movies()};
        const auto rows{collectTargetRows(state, movies.size())};
        rep = tfm::media::BulkMetadataEditor::applyMovies(movies, rows, patch);
        if (rep.itemsModified > 0U) {
            ctx.workspace->replaceMovies(movies);
        }
    } else if (state.activeTab == TuiTab::TvShows) {
        std::vector<tfm::media::TvShow> shows{ctx.workspace->shows()};
        const auto rows{collectTargetRows(state, shows.size())};
        rep = tfm::media::BulkMetadataEditor::applyShows(shows, rows, patch);
        if (rep.itemsModified > 0U) {
            ctx.workspace->replaceShows(shows);
        }
    } else if (state.activeTab == TuiTab::Music) {
        std::vector<tfm::media::Song> songs{ctx.workspace->songs()};
        const auto rows{collectTargetRows(state, songs.size())};
        rep = tfm::media::BulkMetadataEditor::applySongs(songs, rows, patch);
        if (rep.itemsModified > 0U) {
            ctx.workspace->replaceSongs(songs);
        }
    }

    state.multiSelected.clear();
    state.statusText =
        "Bulk edit applied (" + std::to_string(rep.itemsModified) + " item(s) modified)";
    return rep.itemsModified > 0U;
}

void TuiActions::exportCatalog(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr) || state.exportPath.empty()) {
        state.statusText = "Export: missing workspace, filesystem, or path";
        return;
    }
    tfm::media::ExportOptions opts{};
    opts.format = state.exportFormat;
    std::vector<tfm::media::ExportRow> rows{};
    if (state.activeTab == TuiTab::Movies) {
        opts.catalogKind = tfm::media::ExportCatalogKind::Movies;
        rows = tfm::media::CatalogExporter::fromMovies(ctx.workspace->movies());
    } else if (state.activeTab == TuiTab::TvShows) {
        opts.catalogKind = tfm::media::ExportCatalogKind::TvShows;
        rows = tfm::media::CatalogExporter::fromShows(ctx.workspace->shows());
    } else if (state.activeTab == TuiTab::Music) {
        opts.catalogKind = tfm::media::ExportCatalogKind::Music;
        rows = tfm::media::CatalogExporter::fromSongs(ctx.workspace->songs());
    } else {
        opts.catalogKind = tfm::media::ExportCatalogKind::Files;
        rows = tfm::media::CatalogExporter::fromFiles(ctx.workspace->files());
    }

    const tfm::file::FileError err{
        tfm::media::CatalogExporter::exportToFile(*ctx.fs, state.exportPath, rows, opts)};
    state.statusText = (err == tfm::file::FileError::Ok)
                           ? ("Exported " + std::to_string(rows.size()) + " row(s) -> " + state.exportPath)
                           : "Catalog export failed";
}

void TuiActions::scanMediaDups(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr)) {
        state.statusText = "Media duplicates: no workspace attached";
        return;
    }
    const std::string movRoot{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
    std::vector<tfm::media::MediaDupCandidate> cands{
        tfm::media::MediaDuplicateFinder::fromMovies(movRoot, ctx.workspace->movies())};
    const std::string musRoot{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Music)};
    std::vector<tfm::media::MediaDupCandidate> songCands{
        tfm::media::MediaDuplicateFinder::fromSongs(musRoot, ctx.workspace->songs())};
    cands.insert(cands.end(), songCands.begin(), songCands.end());

    tfm::media::MediaDupOptions opts{};
    tfm::file::CancelToken cancel{};
    tfm::media::MediaDupReport rep{};
    const tfm::file::FileError err{tfm::media::MediaDuplicateFinder::find(
        *ctx.fs, nullptr, nullptr, cands, opts, cancel, rep)};
    if (err != tfm::file::FileError::Ok) {
        state.statusText = "Media duplicate scan failed";
        return;
    }
    state.dupCandidatePaths.clear();
    state.dupMarked.clear();
    for (const tfm::media::MediaDupGroup& grp : rep.groups) {
        for (const tfm::media::MediaDupItem& item : grp.items) {
            state.dupCandidatePaths.push_back(item.candidate.fullPath);
            state.dupMarked.push_back(item.recommendedKeep ? 0U : 1U);
        }
    }
    state.dupSummary = "Media Dup Groups: " + std::to_string(rep.groups.size());
    state.statusText = "Media duplicates: " + std::to_string(rep.groups.size()) + " group(s)";
}

void TuiActions::deleteMarkedDups(TuiState& state, TuiActionContext& ctx) {
    if (ctx.fs == nullptr) {
        state.statusText = "Delete: no filesystem attached";
        return;
    }
    std::size_t deleted{0U};
    for (std::size_t i{0U};
         (i < state.dupCandidatePaths.size()) && (i < state.dupMarked.size()); ++i) {
        if (state.dupMarked[i] != 0U) {
            if (ctx.fs->removeFile(state.dupCandidatePaths[i]) == tfm::file::FileError::Ok) {
                ++deleted;
                state.dupMarked[i] = 0U;
            }
        }
    }
    state.statusText = "Deleted " + std::to_string(deleted) + " duplicate file(s)";
}

bool TuiActions::reprobeSelected(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr)) {
        state.statusText = "Re-probe: no workspace attached";
        return false;
    }
    const tfm::media::CompositeMediaProbe probe{};
    if ((state.activeTab == TuiTab::Movies) && (state.selectedIdx < ctx.workspace->movies().size())) {
        std::vector<tfm::media::Movie> movies{ctx.workspace->movies()};
        tfm::media::Movie& m{movies[state.selectedIdx]};
        if (m.files.empty()) {
            state.statusText = "Re-probe: movie has no media file";
            return false;
        }
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
        const std::string full{root.empty() ? m.files[0U].relativePath
                                            : (root + "/" + m.files[0U].relativePath)};
        tfm::media::TechInfo tech{};
        if (probe.probe(*ctx.fs, full, tech) == tfm::media::ProbeError::Ok) {
            m.files[0U].tech = std::move(tech);
            ctx.workspace->replaceMovies(movies);
            state.statusText = "Re-probed movie: " + m.title;
            return true;
        }
        state.statusText = "Re-probe failed for movie";
        return false;
    }
    if ((state.activeTab == TuiTab::Music) && (state.selectedIdx < ctx.workspace->songs().size())) {
        std::vector<tfm::media::Song> songs{ctx.workspace->songs()};
        tfm::media::Song& s{songs[state.selectedIdx]};
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Music)};
        const std::string full{root.empty() ? s.file.relativePath
                                            : (root + "/" + s.file.relativePath)};
        tfm::media::TechInfo tech{};
        if (probe.probe(*ctx.fs, full, tech) == tfm::media::ProbeError::Ok) {
            s.file.tech = std::move(tech);
            ctx.workspace->replaceSongs(songs);
            state.statusText = "Re-probed song: " + s.title;
            return true;
        }
        state.statusText = "Re-probe failed for song";
        return false;
    }
    state.statusText = "Re-probe: select a Movie or Song";
    return false;
}

void TuiActions::loadNfoPreview(TuiState& state, TuiActionContext& ctx) {
    state.modalLines.clear();
    if (ctx.workspace == nullptr) {
        state.modalLines.push_back("No workspace attached");
        return;
    }
    tfm::media::NfoWriteOpts opts{};
    opts.dialect = state.nfoDialect;
    std::string xml{};
    if ((state.activeTab == TuiTab::Movies) && (state.selectedIdx < ctx.workspace->movies().size())) {
        xml = tfm::media::NfoCodec::writeMovieNfo(ctx.workspace->movies()[state.selectedIdx], opts);
    } else if ((state.activeTab == TuiTab::TvShows) &&
               (state.selectedIdx < ctx.workspace->shows().size())) {
        xml = tfm::media::NfoCodec::writeTvShowNfo(ctx.workspace->shows()[state.selectedIdx], opts);
    } else {
        state.modalLines.push_back("Select a Movie or TV Show to preview NFO");
        return;
    }

    state.modalLines.push_back(
        "Dialect: " + std::string{tfm::media::NfoCodec::dialectSlug(state.nfoDialect)});
    std::istringstream iss{xml};
    std::string line{};
    while (std::getline(iss, line) && (state.modalLines.size() < 40U)) {
        state.modalLines.push_back(std::move(line));
    }
}

void TuiActions::writeNfoFile(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr)) {
        state.statusText = "NFO write: no workspace or filesystem";
        return;
    }
    if ((state.activeTab != TuiTab::Movies) || (state.selectedIdx >= ctx.workspace->movies().size())) {
        state.statusText = "NFO write: select a Movie";
        return;
    }
    const tfm::media::Movie& m{ctx.workspace->movies()[state.selectedIdx]};
    if (m.files.empty()) {
        state.statusText = "NFO write: movie has no file";
        return;
    }
    tfm::media::NfoWriteOpts opts{};
    opts.dialect = state.nfoDialect;
    const std::string xml{tfm::media::NfoCodec::writeMovieNfo(m, opts)};
    const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
    const std::string targetRoot{tfm::media::NfoNamingPolicy::movieRootDirOf(m.files[0U].relativePath)};
    std::size_t siblings{0U};
    for (const tfm::media::Movie& other : ctx.workspace->movies()) {
        if (!other.files.empty() &&
            tfm::media::NfoNamingPolicy::movieRootDirOf(other.files[0U].relativePath) == targetRoot) {
            ++siblings;
        }
    }
    const tfm::media::NfoNamingPolicy pol{ctx.workspace->moduleConfigs().movies.toNfoNamingPolicy()};
    const std::vector<std::string> targets{
        tfm::media::NfoNamingPolicy::resolveMoviePaths(m, pol, siblings > 1U)};
    std::vector<std::uint8_t> bytes{};
    bytes.reserve(xml.size());
    for (const char ch : xml) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    bool allOk{!targets.empty()};
    std::string firstOut{};
    for (const std::string& relTarget : targets) {
        const std::string outPath{root.empty() ? relTarget : (root + "/" + relTarget)};
        const std::size_t slash{outPath.find_last_of("/\\")};
        if ((slash != std::string::npos) && (slash > 0U)) {
            (void)ctx.fs->createDirs(outPath.substr(0U, slash));
        }
        if (ctx.fs->writeAtomic(outPath, bytes) != tfm::file::FileError::Ok) {
            allOk = false;
        } else if (firstOut.empty()) {
            firstOut = outPath;
        }
    }
    state.statusText = allOk ? ("Wrote NFO -> " + firstOut) : "NFO write failed";
}

void TuiActions::runDoctor(TuiState& state, TuiActionContext& ctx) {
    const std::string pendingPath{
        (ctx.workspace != nullptr) ? ctx.workspace->pendingRenameJournalPath() : std::string{}};
    state.pendingRenameJournal = !pendingPath.empty();
    const std::string journalLine{
        pendingPath.empty() ? std::string{"journal     : OK (none)"}
                            : ("journal     : PENDING (" + pendingPath + ")")};
    state.modalLines = {
        std::string{"ffmpeg      : "} + (probeToolAvailable("ffmpeg") ? "OK" : "missing"),
        std::string{"gst-launch  : "} + (probeToolAvailable("gst-launch-1.0") ? "OK" : "missing"),
        std::string{"whisper-cli : "} + (probeToolAvailable("whisper-cli") ? "OK" : "missing"),
        std::string{"yt-dlp      : "} + (probeToolAvailable("yt-dlp") ? "OK" : "missing"),
        journalLine,
        "r=Rollback  R=Resume  c=CleanTemp  Enter/Esc=Close"
    };
    state.statusText = state.pendingRenameJournal
                           ? "Diagnostics: pending rename journal detected"
                           : "Diagnostics complete";
}

void TuiActions::recoverRenameJournal(TuiState& state,
                                      TuiActionContext& ctx,
                                      tfm::file::JournalRecoveryMode mode) {
    if (ctx.workspace == nullptr) {
        state.statusText = "Recovery unavailable: workspace not attached";
        return;
    }
    const tfm::file::RecoveryReport rep{ctx.workspace->recoverRenameJournal(mode)};
    state.pendingRenameJournal = !ctx.workspace->pendingRenameJournalPath().empty();
    if (state.modal == TuiModalKind::Doctor) {
        runDoctor(state, ctx);
    }
    if (!rep.foundJournal) {
        state.statusText = "No pending rename journal found";
        return;
    }
    state.statusText = std::string{"Journal recovery "} + (rep.ok ? "complete" : "incomplete") +
                       " (reverted: " + std::to_string(rep.reverted) +
                       ", resumed: " + std::to_string(rep.resumed) +
                       ", conflicts: " + std::to_string(rep.conflicts) + ")";
}

void TuiActions::cleanTempFiles(TuiState& state, TuiActionContext& ctx) {
    if (ctx.workspace == nullptr) {
        state.statusText = "Temp cleanup unavailable: workspace not attached";
        return;
    }
    const tfm::file::SweepReport rep{ctx.workspace->sweepOrphanTempFiles(0, 0)};
    if (state.modal == TuiModalKind::Doctor) {
        runDoctor(state, ctx);
    }
    state.statusText = "Cleaned " + std::to_string(rep.removedFiles) +
                       " orphan temp file(s) (" +
                       tfm::file::formatFileSize(rep.reclaimedBytes) + ")";
}

void TuiActions::runTraktSync(TuiState& state, TuiActionContext& ctx, bool dryRun) {
    state.modalLines.clear();
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr) || (ctx.http == nullptr)) {
        state.modalLines.push_back("Trakt sync unavailable: missing filesystem/workspace/HTTP seam");
        state.statusText = "Trakt sync unavailable";
        return;
    }
    const std::string& dir{ctx.workspace->dataDir()};
    const std::string authPath{dir.empty() ? std::string{"trakt_auth.json"}
                                           : (dir + "/trakt_auth.json")};
    tfm::scraper::TraktCredentials creds{};
    tfm::scraper::TraktTokenSet tokens{};
    (void)tfm::scraper::TraktAuthStore::load(*ctx.fs, authPath, creds, tokens);
    if (!tokens.isValid()) {
        state.modalLines.push_back("Trakt not authorized. Authorize via `tfm-cli trakt auth` or GUI.");
        state.statusText = "Trakt not authorized";
        return;
    }
    std::vector<tfm::media::Movie> movies{ctx.workspace->movies()};
    std::vector<tfm::media::TvShow> shows{ctx.workspace->shows()};
    tfm::scraper::TraktSyncOptions opts{};
    opts.dryRun = dryRun;
    tfm::file::CancelToken cancel{};
    tfm::scraper::TraktSyncClient sync{*ctx.http};
    tfm::scraper::TraktSyncReport rep{};
    const bool ok{sync.syncLibrary(creds, tokens, movies, shows, opts, cancel, rep)};
    if (rep.tokenRefreshed) {
        (void)tfm::scraper::TraktAuthStore::save(*ctx.fs, authPath, creds, tokens);
    }
    if (ok && !dryRun) {
        ctx.workspace->replaceMovies(movies);
        ctx.workspace->replaceShows(shows);
    }
    const std::string msg{ok ? rep.formatSummary() : ("Trakt sync failed: " + rep.errorMessage)};
    state.modalLines.push_back(msg);
    state.statusText = msg;
}

void TuiActions::cacheSelectedActors(TuiState& state, TuiActionContext& ctx, bool overwrite) {
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr) || (ctx.http == nullptr)) {
        state.statusText = "Actor cache unavailable: missing filesystem/workspace/HTTP seam";
        return;
    }
    tfm::scraper::ActorCacheOptions opts{};
    opts.overwriteExisting = overwrite;
    tfm::file::CancelToken cancel{};
    tfm::scraper::ActorCacheReport rep{};
    if ((state.activeTab == TuiTab::Movies) && (state.selectedIdx < ctx.workspace->movies().size())) {
        std::vector<tfm::media::Movie> movies{ctx.workspace->movies()};
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
        rep = tfm::scraper::ActorThumbCache::cacheMovieActors(
            *ctx.http, *ctx.fs, root, movies[state.selectedIdx], opts, cancel);
    } else if ((state.activeTab == TuiTab::TvShows) &&
               (state.selectedIdx < ctx.workspace->shows().size())) {
        std::vector<tfm::media::TvShow> shows{ctx.workspace->shows()};
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::TvShows)};
        const std::string showDir{root.empty() ? shows[state.selectedIdx].title
                                               : (root + "/" + shows[state.selectedIdx].title)};
        rep = tfm::scraper::ActorThumbCache::cacheTvShowActors(
            *ctx.http, *ctx.fs, showDir, shows[state.selectedIdx], opts, cancel);
    } else {
        state.statusText = "Actor cache: select a Movie or TV Show";
        return;
    }
    state.statusText = "Actors cached: " + std::to_string(rep.downloaded) +
                       " downloaded, " + std::to_string(rep.skippedExisting) + " skipped";
}

void TuiActions::applyFacetFilter(TuiState& state, TuiActionContext& ctx) {
    if ((ctx.workspace == nullptr) || !hasFacetSyntax(state.filterText)) {
        return;
    }
    tfm::media::MediaFilterCriteria crit{};
    tfm::media::MediaFilter::parseQueryExpr(state.filterText, crit);
    std::size_t matched{0U};
    if (state.activeTab == TuiTab::Movies) {
        for (const tfm::media::Movie& m : ctx.workspace->movies()) {
            if (tfm::media::MediaFilter::matchesMovie(m, crit)) {
                ++matched;
            }
        }
        state.statusText = "Facet filter: " + std::to_string(matched) + " movie(s) matched";
    } else if (state.activeTab == TuiTab::TvShows) {
        for (const tfm::media::TvShow& s : ctx.workspace->shows()) {
            if (tfm::media::MediaFilter::matchesShow(s, crit)) {
                ++matched;
            }
        }
        state.statusText = "Facet filter: " + std::to_string(matched) + " show(s) matched";
    }
}

void TuiActions::saveSettings(TuiState& state, TuiActionContext& ctx) {
    if (ctx.workspace == nullptr) {
        return;
    }
    ctx.workspace->setScanSettings(state.scanSettings);
    ctx.workspace->setMediaScanSettings(state.mediaScanSettings);
    tfm::media::MoviesConfig mc{ctx.workspace->moduleConfigs().movies};
    mc.nfoFormat = std::string{tfm::media::NfoCodec::dialectSlug(state.nfoDialect)};
    mc.scrape.overwritePolicy = state.overwritePolicy;
    mc.scrape.language = state.scrapeLanguage;
    ctx.workspace->setMoviesConfig(mc);
}

void TuiActions::showScraperCfg(TuiState& state, TuiActionContext& ctx) {
    state.modalLines.clear();
    if (ctx.registry == nullptr) {
        state.statusText = "Provider summary unavailable: no scraper registry";
        return;
    }
    const auto providers{ctx.registry->listAll()};
    const std::string cfgDir{
        (ctx.workspace != nullptr && !ctx.workspace->dataDir().empty())
            ? (ctx.workspace->dataDir() + "/scrapers")
            : std::string{}};
    tfm::scraper::ScraperConfigStore store{cfgDir};

    state.modalLines.reserve(providers.size());
    for (const auto& p : providers) {
        if (!p) {
            continue;
        }
        const std::string slug{p->id().view()};
        const auto schema{p->configSchema()};
        std::string line{slug + "  opts=" + std::to_string(schema.size())};
        if ((ctx.fs != nullptr) && !cfgDir.empty()) {
            tfm::scraper::ScraperConfig cfg{};
            if (store.load(*ctx.fs, slug, schema, cfg) == tfm::file::FileError::Ok) {
                line.append(cfg.apiKey.raw().empty() ? "  apiKey=<EMPTY>" : "  apiKey=<SET>");
                if (!cfg.baseUrl.empty()) {
                    line.append("  url=" + cfg.baseUrl);
                }
            } else {
                line.append("  apiKey=<EMPTY>");
            }
        }
        state.modalLines.push_back(std::move(line));
    }
    state.modal = TuiModalKind::Doctor;
    state.modalIdx = 0U;
    state.statusText = "Providers: " + std::to_string(state.modalLines.size()) +
                       " (read-only, secrets redacted)";
}

void TuiActions::runPostProcess(TuiState& state,
                                TuiActionContext& ctx,
                                std::string_view actionName,
                                tfm::media::IProcessRunner* runner,
                                bool dryRun) {
    state.modalLines.clear();
    if ((ctx.fs == nullptr) || (ctx.workspace == nullptr)) {
        state.statusText = "Post-process unavailable: missing filesystem/workspace";
        return;
    }
    const std::string& dir{ctx.workspace->dataDir()};
    const std::string path{dir.empty() ? std::string{"post_process.json"}
                                       : (dir + "/post_process.json")};
    tfm::media::PostProcessStore store{};
    (void)tfm::media::PostProcessStore::load(*ctx.fs, path, store);
    const tfm::media::PostProcessAction* act{store.findAction(actionName)};
    if (act == nullptr) {
        state.statusText = "Unknown post-process action";
        return;
    }
    tfm::media::PostProcessContext ppCtx{};
    if ((state.activeTab == TuiTab::Movies) && (state.selectedIdx < ctx.workspace->movies().size())) {
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Movies)};
        ppCtx = tfm::media::PostProcessContext::fromMovie(root, ctx.workspace->movies()[state.selectedIdx]);
    } else if ((state.activeTab == TuiTab::TvShows) &&
               (state.selectedIdx < ctx.workspace->shows().size())) {
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::TvShows)};
        ppCtx = tfm::media::PostProcessContext::fromTvShow(root, ctx.workspace->shows()[state.selectedIdx]);
    } else if ((state.activeTab == TuiTab::Music) &&
               (state.selectedIdx < ctx.workspace->songs().size())) {
        const std::string root{resolveSourceRoot(ctx.workspace, tfm::media::DataSourceKind::Music)};
        ppCtx = tfm::media::PostProcessContext::fromSong(root, ctx.workspace->songs()[state.selectedIdx]);
    } else {
        state.statusText = "Post-process: select a Movie, TV Show, or Song";
        return;
    }
    tfm::media::SystemProcessRunner defaultRunner{};
    tfm::media::IProcessRunner& activeRunner{
        (runner != nullptr) ? *runner : static_cast<tfm::media::IProcessRunner&>(defaultRunner)};
    tfm::file::CancelToken cancel{};
    const tfm::media::PostProcessResult res{
        tfm::media::PostProcessRunner::execute(activeRunner, *act, ppCtx, cancel, dryRun)};
    state.modalLines.push_back(res.output.empty() ? "Post-process finished" : res.output);
    state.statusText = (res.status == tfm::media::DecodeError::Ok)
                           ? ("Post-process OK: " + act->name)
                           : ("Post-process failed: " + res.errorMessage);
}

void TuiActions::runKodiRpc(TuiState& state,
                            TuiActionContext& ctx,
                            const tfm::scraper::KodiRpcConfig& cfg,
                            std::string_view action,
                            std::string_view directory) {
    state.modalLines.clear();
    if (ctx.http == nullptr) {
        state.modalLines.push_back("Kodi RPC unavailable: missing HTTP seam");
        state.statusText = "Kodi RPC unavailable";
        return;
    }
    if (!tfm::scraper::KodiRpcClient::validateConfig(cfg)) {
        state.modalLines.push_back("Invalid Kodi server URL");
        state.statusText = "Invalid Kodi URL";
        return;
    }

    const tfm::scraper::KodiRpcClient client{*ctx.http, cfg};
    tfm::scraper::KodiRpcResult res{};
    if (tfm::file::equalsIgnoreCase(action, "ping")) {
        res = client.ping();
    } else if (tfm::file::equalsIgnoreCase(action, "scan-video")) {
        res = client.scanVideo(directory);
    } else if (tfm::file::equalsIgnoreCase(action, "scan-audio")) {
        res = client.scanAudio(directory);
    } else if (tfm::file::equalsIgnoreCase(action, "clean-video")) {
        res = client.cleanVideo();
    } else if (tfm::file::equalsIgnoreCase(action, "clean-audio")) {
        res = client.cleanAudio();
    } else {
        state.modalLines.push_back("Unknown Kodi action: " + std::string{action});
        state.statusText = "Invalid Kodi action";
        return;
    }

    const bool ok{res.error == tfm::scraper::KodiRpcError::Ok};
    state.modalLines.push_back(res.detail.empty() ? (ok ? "Kodi RPC OK" : "Kodi RPC failed")
                                                  : res.detail);
    state.statusText = ok ? ("Kodi OK: " + std::string{action})
                          : ("Kodi failed: " + res.detail);
}

void TuiActions::runServerRefresh(TuiState& state,
                                  TuiActionContext& ctx,
                                  const tfm::scraper::MediaServerConfig& cfg) {
    state.modalLines.clear();
    if (ctx.http == nullptr) {
        state.modalLines.push_back("Server refresh unavailable: missing HTTP seam");
        state.statusText = "Server refresh unavailable";
        return;
    }
    const tfm::scraper::ServerRefreshResult res{
        tfm::scraper::MediaServerRefresh::refresh(*ctx.http, cfg)};
    const bool ok{res.error == tfm::scraper::ServerRefreshError::Ok};
    state.modalLines.push_back(res.detail);
    state.statusText = ok ? res.detail : ("Refresh failed: " + res.detail);
}

void TuiActions::listMovieSets(TuiState& state, TuiActionContext& ctx) {
    state.modalLines.clear();
    if (ctx.workspace == nullptr) {
        state.modalLines.push_back("Movie sets unavailable: missing workspace");
        state.statusText = "Movie sets unavailable";
        return;
    }
    const auto& movies{ctx.workspace->movies()};
    const auto groups{tfm::media::MovieSetGrouper::groupMovies(movies)};
    if (groups.empty()) {
        state.modalLines.push_back("No movie sets found");
        state.statusText = "0 movie sets";
        return;
    }
    for (const auto& g : groups) {
        state.modalLines.push_back(g.set.name + " (" + std::to_string(g.movieIndices.size()) + ")");
        for (const std::size_t idx : g.movieIndices) {
            const tfm::media::Movie& m{movies[idx]};
            std::string line{"  - " + m.title};
            if (m.year.has_value()) {
                line += " (" + std::to_string(m.year->value()) + ")";
            }
            if (m.lockData) {
                line += " [Locked]";
            }
            state.modalLines.push_back(std::move(line));
        }
    }
    state.statusText = "Loaded " + std::to_string(groups.size()) + " movie set(s)";
}

bool TuiActions::startApiServer(TuiState& state,
                                TuiActionContext& ctx,
                                const tfm::media::HttpServerConfig& cfg,
                                std::string_view apiKey) {
    state.modalLines.clear();
    if (apiKey.empty()) {
        state.modalLines.push_back("HTTP API denied: empty apiKey");
        state.statusText = "HTTP API requires apiKey";
        return false;
    }
    stopApiServer(state, ctx);

    tfm::media::ApiJobQueueConfig qCfg{};
    qCfg.maxPending = cfg.maxQueuedJobs;
    auto queue{std::make_unique<tfm::media::BoundedApiJobQueue>(qCfg)};
    queue->start();
    ctx.apiSink = std::move(queue);
    ctx.apiRouter = std::make_unique<tfm::media::HttpApiRouter>(
        tfm::media::ApiAuthConfig{std::string{apiKey}}, *ctx.apiSink);
    ctx.apiServer = std::make_unique<tfm::media::HttpApiServer>(cfg, *ctx.apiRouter);
    if (!ctx.apiServer->start()) {
        stopApiServer(state, ctx);
        state.statusText = "HTTP API bind failed";
        return false;
    }
    state.statusText = "HTTP API listening on " + cfg.host + ":" +
                       std::to_string(ctx.apiServer->boundPort());
    return true;
}

void TuiActions::stopApiServer(TuiState& state, TuiActionContext& ctx) noexcept {
    ctx.apiServer.reset();
    ctx.apiRouter.reset();
    ctx.apiSink.reset();
    state.statusText.assign("HTTP API stopped");
}

void TuiActions::runScraperDoctor(TuiState& state,
                                  TuiActionContext& ctx,
                                  std::string_view providerId) {
    state.modalLines.clear();
    if (ctx.registry == nullptr || ctx.fs == nullptr) {
        state.modalLines.emplace_back("Scraper registry or filesystem not available");
        state.statusText = "Scraper doctor unavailable";
        return;
    }

    std::vector<std::shared_ptr<tfm::scraper::IScraperProvider>> targets{};
    if (!providerId.empty()) {
        const auto single{ctx.registry->findById(providerId)};
        if (!single) {
            state.modalLines.emplace_back("Unknown scraper provider: " + std::string{providerId});
            state.statusText = "Unknown scraper provider";
            return;
        }
        targets.push_back(single);
    } else {
        targets = ctx.registry->listAll();
    }

    const std::string cfgDir{
        (ctx.workspace != nullptr && !ctx.workspace->dataDir().empty())
            ? (ctx.workspace->dataDir() + "/scrapers")
            : std::string{"data/scrapers"}};
    const tfm::scraper::ScraperConfigStore store{cfgDir};

    std::size_t unhealthy{0U};
    for (const auto& provider : targets) {
        if (!provider) {
            continue;
        }
        tfm::scraper::ScraperConfig cfg{};
        const auto schema{provider->configSchema()};
        tfm::scraper::ProviderDiag diag{};
        if (store.load(*ctx.fs, provider->id().str(), schema, cfg) != tfm::file::FileError::Ok) {
            diag.providerId = provider->id().str();
            diag.displayName = std::string{provider->displayName()};
            diag.status = tfm::scraper::ProviderHealth::BlockedUrl;
            diag.detail = "Invalid config or blocked baseUrl";
        } else {
            diag = tfm::scraper::ScraperDoctor::probeOne(*provider, cfg, ctx.http != nullptr);
        }
        if ((diag.status != tfm::scraper::ProviderHealth::Ok) &&
            (diag.status != tfm::scraper::ProviderHealth::Unconfigured)) {
            ++unhealthy;
        }
        state.modalLines.push_back(
            diag.providerId + " | " + std::string{tfm::scraper::healthLabel(diag.status)} +
            " | " + std::to_string(diag.latencyMs) + "ms | " +
            (diag.hasApiKey ? "key=set" : "key=empty") + " | " + diag.detail);
    }
    state.statusText = "Scraper doctor: checked " + std::to_string(targets.size()) +
                       " (" + std::to_string(unhealthy) + " unhealthy)";
}

} // namespace tfm::tui
