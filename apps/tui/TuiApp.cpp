/// @file TuiApp.cpp
/// @brief Implementation of TuiApp event loop over ITerminal.
#include "TuiApp.h"

#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "AspectRatioDetector.h"
#include "CancelToken.h"
#include "DisplayFormat.h"
#include "DiskUsageTree.h"
#include "ExactDuplicateFinder.h"
#include "LocalFileSystem.h"
#include "MediaBadgeFormatter.h"
#include "MediaDuplicateFinder.h"
#include "MediaInfoFormatter.h"
#include "LibraryWorkspace.h"
#include "MetadataMerge.h"
#include "ScrapeMatchSession.h"
#include "ScraperRegistry.h"
#include "StillFrameGrabber.h"
#include "TuiRenderer.h"
#include "TuiState.h"

namespace tfm::tui {

namespace {

[[nodiscard]] const char* sourceKindTag(tfm::media::DataSourceKind kind) noexcept {
    switch (kind) {
        case tfm::media::DataSourceKind::GenericFiles:
            return "Files";
        case tfm::media::DataSourceKind::Movies:
            return "Movies";
        case tfm::media::DataSourceKind::TvShows:
            return "TV";
        case tfm::media::DataSourceKind::Music:
            return "Music";
    }
    return "Files";
}

[[nodiscard]] std::vector<std::string> formatSourceLines(
    const std::vector<tfm::media::ManagedDataSource>& sources) {
    std::vector<std::string> lines{};
    lines.reserve(sources.size());
    for (const tfm::media::ManagedDataSource& src : sources) {
        std::string line{src.enabled ? "[x] [" : "[ ] ["};
        line.append(sourceKindTag(src.source.kind));
        line.append("] ");
        line.append(src.source.rootPath);
        line.append(" (");
        line.append(std::to_string(src.lastItemCount));
        line.push_back(')');
        lines.push_back(std::move(line));
    }
    return lines;
}

[[nodiscard]] const char* taskStateLabel(tfm::file::TaskState st) noexcept {
    switch (st) {
        case tfm::file::TaskState::Queued:
            return "QUEUED";
        case tfm::file::TaskState::Running:
            return "RUN";
        case tfm::file::TaskState::Completed:
            return "DONE";
        case tfm::file::TaskState::Cancelled:
            return "CANCEL";
        case tfm::file::TaskState::Failed:
            return "FAIL";
    }
    return "TASK";
}

} // namespace

TuiApp::TuiApp(ITerminal& terminal, TuiState initialState)
    : terminal_{terminal}, state_{std::move(initialState)} {}

TuiApp::TuiApp(ITerminal& terminal, TuiState initialState, tfm::media::LibraryWorkspace* workspace)
    : terminal_{terminal}, state_{std::move(initialState)}, workspace_{workspace} {
    actionCtx_.workspace = workspace_;
    if (workspace_ != nullptr) {
        state_.sourceLines = formatSourceLines(workspace_->sources());
        state_.scanSettings = workspace_->scanSettings();
        state_.mediaScanSettings = workspace_->mediaScanSettings();
        state_.overwritePolicy = workspace_->moduleConfigs().movies.scrape.overwritePolicy;
        state_.scrapeLanguage = workspace_->moduleConfigs().movies.scrape.language;
        refreshAllTabs();
        if (!workspace_->pendingRenameJournalPath().empty()) {
            state_.pendingRenameJournal = true;
            state_.statusText = "Pending rename journal - press 'D' to Rollback/Resume";
        }
    }
}

int TuiApp::run(std::size_t maxIterations) {
    static_cast<void>(terminal_.enterRawMode());

    std::uint16_t cols{80U};
    std::uint16_t rows{24U};
    static_cast<void>(terminal_.size(cols, rows));
    screen_.resize(cols, rows);

    std::size_t iter{0U};
    while (!state_.quitRequested) {
        syncWorkspace();
        TuiRenderer::render(state_, screen_);
        const std::string diff{screen_.toAnsiDiff()};
        if (!diff.empty()) {
            static_cast<void>(terminal_.writeAnsi(diff));
        }

        if ((maxIterations > 0U) && (iter >= maxIterations)) {
            break;
        }
        ++iter;

        KeyEvent ev{};
        if (!terminal_.pollKey(50U, ev)) {
            break;
        }
        if (ev.kind == KeyKind::Resize) {
            static_cast<void>(terminal_.size(cols, rows));
            screen_.resize(cols, rows);
            continue;
        }
        if (ev.kind != KeyKind::None) {
            const TuiModalKind prevModal{state_.modal};
            TuiController::handleKey(state_, ev);
            if ((prevModal == TuiModalKind::None) && (state_.modal != TuiModalKind::None) &&
                (state_.pendingAction == TuiPendingAction::None)) {
                if (state_.modal == TuiModalKind::RenamePreview) {
                    executeParityAction(TuiPendingAction::RenamePreview);
                } else if (state_.modal == TuiModalKind::ArtworkPicker) {
                    executeParityAction(TuiPendingAction::ArtSearch);
                } else if (state_.modal == TuiModalKind::SubtitlePicker) {
                    executeParityAction(TuiPendingAction::SubSearch);
                } else if (state_.modal == TuiModalKind::ConflictResolver) {
                    executeParityAction(TuiPendingAction::SyncPlan);
                }
            }
            if (state_.pendingAction != TuiPendingAction::None) {
                executePendingAction();
            }
        }
    }

    static_cast<void>(terminal_.writeAnsi("\x1B[0m\x1B[2J\x1B[H"));
    terminal_.leaveRawMode();
    return 0;
}

void TuiApp::executePendingAction() {
    const TuiPendingAction action{state_.pendingAction};
    state_.pendingAction = TuiPendingAction::None;

    if ((action == TuiPendingAction::ScrapeSearch) ||
        (action == TuiPendingAction::ScrapeFetch) ||
        (action == TuiPendingAction::ScrapeApply)) {
        executeScrapeAction(action);
        return;
    }

    if ((action == TuiPendingAction::RenamePreview) ||
        (action == TuiPendingAction::RenameApply) ||
        (action == TuiPendingAction::ArtSearch) ||
        (action == TuiPendingAction::ArtSave) ||
        (action == TuiPendingAction::SubSearch) ||
        (action == TuiPendingAction::SubDownload) ||
        (action == TuiPendingAction::SubGenerate) ||
        (action == TuiPendingAction::SyncPlan) ||
        (action == TuiPendingAction::SyncApply) ||
        (action == TuiPendingAction::BulkApply) ||
        (action == TuiPendingAction::ExportRun) ||
        (action == TuiPendingAction::ScanMediaDups) ||
        (action == TuiPendingAction::DeleteDups) ||
        (action == TuiPendingAction::ReprobeItem) ||
        (action == TuiPendingAction::NfoLoad) ||
        (action == TuiPendingAction::NfoWrite) ||
        (action == TuiPendingAction::ToggleAutoWatch) ||
        (action == TuiPendingAction::RunDoctor) ||
        (action == TuiPendingAction::RecoverRollback) ||
        (action == TuiPendingAction::RecoverResume) ||
        (action == TuiPendingAction::CleanTempFiles) ||
        (action == TuiPendingAction::ApplyFilter) ||
        (action == TuiPendingAction::SaveSettings) ||
        (action == TuiPendingAction::ShowScrapers) ||
        (action == TuiPendingAction::ListMovieSets) ||
        (action == TuiPendingAction::ToggleApiServer)) {
        executeParityAction(action);
        return;
    }

    if ((action != TuiPendingAction::DetectAspect) && (action != TuiPendingAction::GrabStill)) {
        executeWorkspaceAction(action);
        return;
    }

    const std::vector<std::size_t> visible{TuiController::visibleIndices(state_)};
    if (visible.empty() || (state_.selectedIdx >= visible.size())) {
        state_.statusText = (action == TuiPendingAction::DetectAspect)
                                ? "Aspect: no item selected"
                                : "Still: no item selected";
        return;
    }

    TuiItem& sel{state_.items[visible[state_.selectedIdx]]};
    if (sel.filePath.empty()) {
        state_.statusText = (action == TuiPendingAction::DetectAspect)
                                ? "Aspect: no media path selected"
                                : "Still: no media path selected";
        return;
    }

    if (action == TuiPendingAction::DetectAspect) {
        tfm::file::LocalFileSystem fs{};
        tfm::file::CancelToken cancel{};
        tfm::media::TechInfo probeInfo{};
        probeInfo.durationMs = sel.durationMs;
        tfm::media::AspectDetectOpts opts{};
        tfm::media::AspectRatioResult res{};
        const tfm::media::AspectDetectError err{
            tfm::media::AspectRatioDetector::detect(fs, sel.filePath, probeInfo, opts, cancel, res)};
        if (err == tfm::media::AspectDetectError::Ok) {
            const std::string line{"Visual Aspect: " + std::to_string(res.activeCrop.width) + "x" +
                                   std::to_string(res.activeCrop.height) + " (" + res.aspectLabel +
                                   ")"};
            state_.statusText = line;
            sel.techLines.push_back(line);
        } else {
            state_.statusText =
                "Aspect: error " + std::to_string(static_cast<std::uint32_t>(err));
        }
        return;
    }

    if (action == TuiPendingAction::GrabStill) {
        std::string dir{};
        std::string stem{"still"};
        const std::size_t slash{sel.filePath.find_last_of("/\\")};
        const std::string base{
            (slash == std::string::npos) ? sel.filePath : sel.filePath.substr(slash + 1U)};
        if (slash != std::string::npos) {
            dir = sel.filePath.substr(0U, slash);
        }
        const std::size_t dot{base.find_last_of('.')};
        if ((dot != std::string::npos) && (dot > 0U)) {
            stem = base.substr(0U, dot);
        } else if (!base.empty()) {
            stem = base;
        }
        const std::string outPath{
            dir.empty() ? (stem + "-thumb.jpg") : (dir + "/" + stem + "-thumb.jpg")};

        tfm::file::LocalFileSystem fs{};
        tfm::file::CancelToken cancel{};
        tfm::media::StillGrabOpts opts{};
        opts.format = tfm::media::StillImageFormat::Jpeg;
        const std::vector<std::uint64_t> tsList{
            tfm::media::StillFrameGrabber::planStillTimestamps(sel.durationMs, 1U)};
        const std::uint64_t tsMs{tsList.empty() ? 5000U : tsList[0U]};
        tfm::media::StillGrabResult res{};
        const tfm::media::StillGrabError err{
            tfm::media::StillFrameGrabber::grabStill(fs, sel.filePath, tsMs, outPath, opts, cancel, res)};
        if (err == tfm::media::StillGrabError::Ok) {
            state_.statusText = "Still saved: " + res.savedPath;
        } else {
            state_.statusText =
                "Still: error " + std::to_string(static_cast<std::uint32_t>(err));
        }
    }
}

void TuiApp::loadExactDuplicates(const tfm::file::ExactDupReport& report) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Duplicates; }),
        state_.items.end());

    state_.dupCandidatePaths.clear();
    state_.dupMarked.clear();
    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::file::ExactDupGroup& grp{report.groups[g]};
        const std::string sizeStr{tfm::file::formatFileSize(grp.fileSize.value())};
        for (std::size_t k{0U}; k < grp.items.size(); ++k) {
            state_.dupCandidatePaths.push_back(grp.items[k].fullPath);
            state_.dupMarked.push_back(k == 0U ? 0U : 1U);
            const std::string tag{(k == 0U) ? "[KEEP] " : "[DUP ] "};
            const std::string label{tag + "G" + std::to_string(g + 1U) + " " +
                                    grp.items[k].fullPath};
            const std::string detail{"Exact " + sizeStr + " | Reclaimable: " +
                                     tfm::file::formatFileSize(grp.wastedBytes())};
            state_.items.push_back(TuiItem{label, detail, TuiTab::Duplicates});
        }
    }
    state_.dupSummary = std::to_string(report.groups.size()) + " group(s) | Reclaimable: " +
                        tfm::file::formatFileSize(report.totalWastedBytes);
    state_.selectedIdx = 0U;
}

void TuiApp::loadMediaDuplicates(const tfm::media::MediaDupReport& report) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Duplicates; }),
        state_.items.end());

    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::media::MediaDupGroup& grp{report.groups[g]};
        const int pct{static_cast<int>(grp.confidence * 100.0F)};
        for (const tfm::media::MediaDupItem& it : grp.items) {
            const std::string tag{it.recommendedKeep ? "[KEEP] " : "[DUP ] "};
            const std::string label{tag + "G" + std::to_string(g + 1U) + " " +
                                    it.candidate.fullPath};
            const std::string detail{
                std::to_string(pct) + "% | " +
                tfm::file::formatFileSize(it.candidate.fileSize.value()) +
                " | Reclaimable: " +
                tfm::file::formatFileSize(grp.reclaimableBytes())};
            state_.items.push_back(TuiItem{label, detail, TuiTab::Duplicates});
        }
    }
    state_.dupSummary = std::to_string(report.groups.size()) + " group(s) | Reclaimable: " +
                        tfm::file::formatFileSize(report.totalReclaimableBytes);
    state_.selectedIdx = 0U;
}

void TuiApp::loadDiskUsage(const tfm::file::DiskUsageTree& tree, std::uint32_t rootIdx) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Storage; }),
        state_.items.end());

    const tfm::file::DiskNode* const root{tree.nodeAt(rootIdx)};
    if (root == nullptr) {
        state_.storageSummary.clear();
        return;
    }

    const std::uint64_t total{root->totalBytes};
    const auto children{tree.childrenOf(rootIdx)};
    for (std::uint32_t chIdx : children) {
        const tfm::file::DiskNode* const ch{tree.nodeAt(chIdx)};
        if (ch == nullptr) {
            continue;
        }
        const std::size_t filled{
            (total > 0U) ? static_cast<std::size_t>((ch->totalBytes * 10U) / total) : 0U};
        std::string bar(10U, '-');
        for (std::size_t b{0U}; b < filled && b < 10U; ++b) {
            bar[b] = '#';
        }
        const std::uint32_t pct{
            (total > 0U) ? static_cast<std::uint32_t>((ch->totalBytes * 100U) / total) : 0U};
        const std::string label{"[" + bar + "] " + std::to_string(pct) + "% " + ch->name +
                                (ch->isDirectory ? "/" : "")};
        const std::string detail{tfm::file::formatFileSize(ch->totalBytes) + " | " +
                                 std::to_string(ch->fileCount) + " file(s) | " + ch->fullPath};
        state_.items.push_back(TuiItem{label, detail, TuiTab::Storage});
    }

    state_.storageSummary = "Total: " + tfm::file::formatFileSize(total) + " (" +
                            std::to_string(root->fileCount) + " files)";
    state_.selectedIdx = 0U;
}

void TuiApp::loadMovies(const std::vector<tfm::media::Movie>& movies) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Movies; }),
        state_.items.end());

    for (const tfm::media::Movie& m : movies) {
        std::string label{m.title};
        if (m.year.has_value()) {
            label.append(" (" + std::to_string(m.year->value()) + ")");
        }
        std::string detail{m.watched ? "Watched" : "Unwatched"};
        if (m.runtime.has_value()) {
            detail.append(" | " + tfm::media::formatHms(m.runtime->value()));
        }
        std::string badges{};
        std::vector<std::string> techLines{};
        std::string videoPath{};
        std::uint64_t durationMs{0U};
        for (const tfm::media::MediaFile& mf : m.files) {
            if (mf.kind == tfm::file::MediaFileKind::Video) {
                badges = tfm::media::MediaBadgeFormatter::formatBadgeSummary(mf.tech);
                techLines = tfm::media::MediaInfoFormatter::formatTechInfo(mf.tech);
                videoPath = mf.relativePath;
                durationMs = mf.tech.durationMs;
                break;
            }
        }
        TuiItem item{};
        item.label = std::move(label);
        item.detail = std::move(detail);
        item.tab = TuiTab::Movies;
        item.badges = std::move(badges);
        item.techLines = std::move(techLines);
        item.filePath = std::move(videoPath);
        item.durationMs = durationMs;
        state_.items.push_back(std::move(item));
    }
    state_.selectedIdx = 0U;
}

void TuiApp::loadSongs(const std::vector<tfm::media::Song>& songs) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Music; }),
        state_.items.end());

    for (const tfm::media::Song& s : songs) {
        std::string label{};
        if (!s.artistName.empty()) {
            label.append(s.artistName + " - ");
        }
        label.append(s.title);
        std::string detail{};
        if (!s.albumTitle.empty()) {
            detail.append(s.albumTitle);
        }
        if (s.durationSec > 0U) {
            if (!detail.empty()) {
                detail.append(" | ");
            }
            detail.append(std::to_string(s.durationSec) + "s");
        }
        TuiItem item{};
        item.label = std::move(label);
        item.detail = std::move(detail);
        item.tab = TuiTab::Music;
        item.badges = tfm::media::MediaBadgeFormatter::formatBadgeSummary(s.file.tech);
        item.techLines = tfm::media::MediaInfoFormatter::formatTechInfo(s.file.tech);
        state_.items.push_back(std::move(item));
    }
    state_.selectedIdx = 0U;
}

void TuiApp::loadFiles(const std::vector<tfm::file::ScannedEntry>& entries) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Files; }),
        state_.items.end());

    for (const tfm::file::ScannedEntry& e : entries) {
        TuiItem item{};
        item.label = e.path.str();
        item.detail = "Size: " + tfm::file::formatFileSize(e.stat.sizeBytes) +
                      " | Modified: " + tfm::file::formatEpochMs(e.stat.mtimeMs);
        item.tab = TuiTab::Files;
        state_.items.push_back(std::move(item));
    }
    if (state_.activeTab == TuiTab::Files) {
        state_.selectedIdx = 0U;
    }
}

void TuiApp::loadTvShows(const std::vector<tfm::media::TvShow>& shows) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::TvShows; }),
        state_.items.end());

    for (const tfm::media::TvShow& sh : shows) {
        std::string label{sh.title};
        if (sh.year.has_value()) {
            label.append(" (" + std::to_string(sh.year->value()) + ")");
        }
        std::size_t epCount{0U};
        std::string firstVideoPath{};
        std::uint64_t firstDurationMs{0U};
        std::string badges{};
        std::vector<std::string> techLines{};
        for (const tfm::media::Season& sea : sh.seasons) {
            epCount += sea.episodes.size();
            for (const tfm::media::Episode& ep : sea.episodes) {
                if (firstVideoPath.empty()) {
                    for (const tfm::media::MediaFile& mf : ep.files) {
                        if (mf.kind == tfm::file::MediaFileKind::Video) {
                            firstVideoPath = mf.relativePath;
                            firstDurationMs = mf.tech.durationMs;
                            badges = tfm::media::MediaBadgeFormatter::formatBadgeSummary(mf.tech);
                            techLines = tfm::media::MediaInfoFormatter::formatTechInfo(mf.tech);
                            break;
                        }
                    }
                }
            }
        }
        TuiItem item{};
        item.label = std::move(label);
        item.detail = std::to_string(sh.seasons.size()) + " season(s) | " +
                      std::to_string(epCount) + " episode(s)";
        item.tab = TuiTab::TvShows;
        item.badges = std::move(badges);
        item.techLines = std::move(techLines);
        item.filePath = std::move(firstVideoPath);
        item.durationMs = firstDurationMs;
        state_.items.push_back(std::move(item));
    }
    if (state_.activeTab == TuiTab::TvShows) {
        state_.selectedIdx = 0U;
    }
}

void TuiApp::setScraperRegistry(tfm::scraper::ScraperRegistry* registry) {
    scraperRegistry_ = registry;
    actionCtx_.registry = registry;
    state_.scrapeProviders = {"all"};
    state_.scrapeProviderIdx = 0U;
    state_.scrapeProvider = "all";
    if (scraperRegistry_ != nullptr) {
        const tfm::scraper::ScrapeMatchSession session{*scraperRegistry_};
        const std::vector<std::string> meta{
            session.listProviders(tfm::scraper::ScraperMediaKind::Movie)};
        for (const std::string& slug : meta) {
            state_.scrapeProviders.push_back(slug);
        }
    }
}

void TuiApp::executeScrapeAction(TuiPendingAction action) {
    if (scraperRegistry_ == nullptr) {
        state_.statusText = "Scrape: no scraper registry configured";
        state_.modal = TuiModalKind::None;
        return;
    }

    const tfm::scraper::ScraperMediaKind kind{
        (state_.activeTab == TuiTab::TvShows)
            ? tfm::scraper::ScraperMediaKind::TvShow
            : ((state_.activeTab == TuiTab::Music) ? tfm::scraper::ScraperMediaKind::Song
                                                   : tfm::scraper::ScraperMediaKind::Movie)};
    const tfm::scraper::ScrapeMatchSession session{*scraperRegistry_};

    if (action == TuiPendingAction::ScrapeSearch) {
        tfm::scraper::ScraperQuery query{};
        query.title = state_.scrapeQuery;
        query.mediaKind = kind;
        scrapeCandidates_.clear();
        const tfm::scraper::ScraperError err{
            session.search(state_.scrapeProvider, query, scrapeCandidates_, &matchPinStore_)};
        if ((err != tfm::scraper::ScraperError::Ok) || scrapeCandidates_.empty()) {
            state_.statusText = "Scrape: no matching candidates";
            return;
        }
        state_.modalLines.clear();
        for (std::size_t i{0U}; i < scrapeCandidates_.size(); ++i) {
            const tfm::scraper::SearchResult& c{scrapeCandidates_[i]};
            std::string line{"[" + std::to_string(i + 1U) + "] " + c.title};
            if (c.year.has_value()) {
                line.append(" (" + std::to_string(c.year->value()) + ")");
            }
            if (c.providerId.has_value()) {
                line.append(" [" + c.providerId->str() + "]");
            }
            if (!c.overview.empty()) {
                line.append(" - ");
                line.append(c.overview.substr(0U, 40U));
            }
            state_.modalLines.push_back(std::move(line));
        }
        state_.scrapeStage = TuiScrapeStage::Candidates;
        state_.modalIdx = 0U;
        state_.statusText = "Pick candidate (Enter:Fetch Backspace:Back Esc:Cancel)";
        return;
    }

    if (action == TuiPendingAction::ScrapeFetch) {
        if (state_.actionIndex >= scrapeCandidates_.size()) {
            state_.statusText = "Scrape: invalid candidate index";
            return;
        }
        const tfm::scraper::SearchResult& cand{scrapeCandidates_[state_.actionIndex]};
        std::vector<tfm::scraper::FieldDiffRow> diffs{};
        tfm::scraper::ScraperError err{tfm::scraper::ScraperError::NotFound};

        if (kind == tfm::scraper::ScraperMediaKind::Movie) {
            scrapeMovie_ = tfm::media::Movie{};
            err = session.fetchMovie(cand, tfm::scraper::LanguageCode::english(), scrapeMovie_);
            if (err == tfm::scraper::ScraperError::Ok) {
                const tfm::media::Movie emptyM{};
                const tfm::media::Movie* cur{
                    (workspace_ != nullptr && state_.scrapeTargetRow < workspace_->movies().size())
                        ? &workspace_->movies()[state_.scrapeTargetRow]
                        : &emptyM};
                diffs = tfm::scraper::MetadataMerge::diffMovie(*cur, scrapeMovie_);
            }
        } else if (kind == tfm::scraper::ScraperMediaKind::TvShow) {
            scrapeShow_ = tfm::media::TvShow{};
            err = session.fetchTvShow(cand, tfm::scraper::LanguageCode::english(), scrapeShow_);
            if (err == tfm::scraper::ScraperError::Ok) {
                const tfm::media::TvShow emptyS{};
                const tfm::media::TvShow* cur{
                    (workspace_ != nullptr && state_.scrapeTargetRow < workspace_->shows().size())
                        ? &workspace_->shows()[state_.scrapeTargetRow]
                        : &emptyS};
                diffs = tfm::scraper::MetadataMerge::diffTvShow(*cur, scrapeShow_);
            }
        } else {
            scrapeSong_ = tfm::media::Song{};
            err = session.fetchSong(cand, tfm::scraper::LanguageCode::english(), scrapeSong_);
            if (err == tfm::scraper::ScraperError::Ok) {
                const tfm::media::Song emptySong{};
                const tfm::media::Song* cur{
                    (workspace_ != nullptr && state_.scrapeTargetRow < workspace_->songs().size())
                        ? &workspace_->songs()[state_.scrapeTargetRow]
                        : &emptySong};
                diffs = tfm::scraper::MetadataMerge::diffSong(*cur, scrapeSong_);
            }
        }

        if (err != tfm::scraper::ScraperError::Ok) {
            state_.statusText = "Scrape: failed to fetch candidate details";
            return;
        }
        state_.modalLines.clear();
        state_.scrapeFieldKeys.clear();
        state_.scrapeFieldChecked.clear();
        for (const tfm::scraper::FieldDiffRow& d : diffs) {
            const std::uint8_t chk{!d.scrapedEmpty ? std::uint8_t{1U} : std::uint8_t{0U}};
            state_.scrapeFieldKeys.push_back(d.fieldKey);
            state_.scrapeFieldChecked.push_back(chk);
            std::string row{chk != 0U ? "[x] " : "[ ] "};
            row.append(d.fieldLabel);
            row.append(": ");
            row.append(d.currentSummary.empty() ? "(empty)" : d.currentSummary.substr(0U, 20U));
            row.append(" -> ");
            row.append(d.scrapedSummary.empty() ? "(empty)" : d.scrapedSummary.substr(0U, 24U));
            state_.modalLines.push_back(std::move(row));
        }
        state_.scrapeStage = TuiScrapeStage::Fields;
        state_.modalIdx = 0U;
        state_.statusText = "Space:Toggle  o:Mode  a/n:All/None  Enter:Apply";
        return;
    }

    // ScrapeApply
    tfm::scraper::ScrapeFieldMask mask{tfm::scraper::ScrapeFieldMask::none()};
    for (std::size_t i{0U};
         (i < state_.scrapeFieldKeys.size()) && (i < state_.scrapeFieldChecked.size()); ++i) {
        if (state_.scrapeFieldChecked[i] != 0U) {
            (void)mask.setByKey(state_.scrapeFieldKeys[i], true);
        }
    }
    tfm::scraper::MergeReport rep{};
    if (workspace_ != nullptr && mask.anySelected()) {
        if (kind == tfm::scraper::ScraperMediaKind::Movie &&
            state_.scrapeTargetRow < workspace_->movies().size()) {
            std::vector<tfm::media::Movie> movies{workspace_->movies()};
            rep = tfm::scraper::MetadataMerge::mergeMovie(
                movies[state_.scrapeTargetRow], scrapeMovie_, mask, state_.scrapeOverwriteMode);
            if (rep.fieldsUpdated > 0U) {
                workspace_->replaceMovies(movies);
                refreshAllTabs();
            }
        } else if (kind == tfm::scraper::ScraperMediaKind::TvShow &&
                   state_.scrapeTargetRow < workspace_->shows().size()) {
            std::vector<tfm::media::TvShow> shows{workspace_->shows()};
            rep = tfm::scraper::MetadataMerge::mergeTvShow(
                shows[state_.scrapeTargetRow], scrapeShow_, mask, state_.scrapeOverwriteMode);
            if (rep.fieldsUpdated > 0U) {
                workspace_->replaceShows(shows);
                refreshAllTabs();
            }
        } else if (kind == tfm::scraper::ScraperMediaKind::Song &&
                   state_.scrapeTargetRow < workspace_->songs().size()) {
            std::vector<tfm::media::Song> songs{workspace_->songs()};
            rep = tfm::scraper::MetadataMerge::mergeSong(
                songs[state_.scrapeTargetRow], scrapeSong_, mask, state_.scrapeOverwriteMode);
            if (rep.fieldsUpdated > 0U) {
                workspace_->replaceSongs(songs);
                refreshAllTabs();
            }
        }
    }
    state_.modal = TuiModalKind::None;
    state_.statusText =
        "Scrape applied (" + std::to_string(rep.fieldsUpdated) + " field(s) updated)";
}

void TuiApp::setSyncRoots(std::string localDir,
                          std::string remoteDir,
                          tfm::sync::SyncVariant variant,
                          tfm::sync::ConflictPolicy policy) {
    actionCtx_.syncLocalDir = std::move(localDir);
    actionCtx_.syncRemoteDir = std::move(remoteDir);
    actionCtx_.syncVariant = variant;
    actionCtx_.syncConflict = policy;
}

void TuiApp::toggleAutoWatch() {
    if (watchService_.isRunning()) {
        watchService_.stop();
        watchService_.clearRoots();
        state_.autoWatchActive = false;
        state_.statusText = "Auto-watch stopped";
        return;
    }
    if (workspace_ == nullptr) {
        state_.statusText = "Auto-watch: no workspace attached";
        return;
    }
    watchService_.clearRoots();
    std::size_t count{0U};
    for (const tfm::media::ManagedDataSource& src : workspace_->sources()) {
        if (!src.enabled) {
            continue;
        }
        std::uint64_t wid{0U};
        if (watchService_.addRoot(src.source.rootPath, wid) == tfm::file::WatchError::Ok) {
            ++count;
        }
    }
    watchService_.start([this](const tfm::file::DebouncedBatch&) {
        autoWatchDirty_.store(true, std::memory_order_release);
    });
    state_.autoWatchActive = true;
    state_.statusText = "Auto-watch active (" + std::to_string(count) + " source(s))";
}

void TuiApp::executeParityAction(TuiPendingAction action) {
    tfm::file::LocalFileSystem defaultFs{};
    tfm::file::IFileSystem* savedFs{actionCtx_.fs};
    if (actionCtx_.fs == nullptr) {
        actionCtx_.fs = &defaultFs;
    }
    actionCtx_.workspace = workspace_;
    actionCtx_.registry = scraperRegistry_;

    if (action == TuiPendingAction::RenamePreview) {
        TuiActions::buildRenamePreview(state_, actionCtx_);
    } else if (action == TuiPendingAction::RenameApply) {
        TuiActions::applyRenamePlan(state_, actionCtx_);
    } else if (action == TuiPendingAction::ArtSearch) {
        TuiActions::searchArtwork(state_, actionCtx_);
    } else if (action == TuiPendingAction::ArtSave) {
        TuiActions::saveArtwork(state_, actionCtx_);
    } else if (action == TuiPendingAction::SubSearch) {
        TuiActions::searchSubtitles(state_, actionCtx_);
    } else if (action == TuiPendingAction::SubDownload) {
        TuiActions::downloadSubtitle(state_, actionCtx_);
    } else if (action == TuiPendingAction::SubGenerate) {
        TuiActions::generateSubtitle(state_, actionCtx_);
    } else if (action == TuiPendingAction::SyncPlan) {
        TuiActions::planSync(state_, actionCtx_);
    } else if (action == TuiPendingAction::SyncApply) {
        TuiActions::applySync(state_, actionCtx_);
    } else if (action == TuiPendingAction::BulkApply) {
        if (TuiActions::applyBulkEdit(state_, actionCtx_)) {
            refreshAllTabs();
        }
    } else if (action == TuiPendingAction::ExportRun) {
        TuiActions::exportCatalog(state_, actionCtx_);
    } else if (action == TuiPendingAction::ScanMediaDups) {
        TuiActions::scanMediaDups(state_, actionCtx_);
    } else if (action == TuiPendingAction::DeleteDups) {
        TuiActions::deleteMarkedDups(state_, actionCtx_);
    } else if (action == TuiPendingAction::ReprobeItem) {
        if (TuiActions::reprobeSelected(state_, actionCtx_)) {
            refreshAllTabs();
        }
    } else if (action == TuiPendingAction::NfoLoad) {
        TuiActions::loadNfoPreview(state_, actionCtx_);
    } else if (action == TuiPendingAction::NfoWrite) {
        TuiActions::writeNfoFile(state_, actionCtx_);
    } else if (action == TuiPendingAction::ToggleAutoWatch) {
        toggleAutoWatch();
    } else if (action == TuiPendingAction::RunDoctor) {
        TuiActions::runDoctor(state_, actionCtx_);
    } else if (action == TuiPendingAction::RecoverRollback) {
        TuiActions::recoverRenameJournal(state_, actionCtx_, tfm::file::JournalRecoveryMode::Rollback);
    } else if (action == TuiPendingAction::RecoverResume) {
        TuiActions::recoverRenameJournal(state_, actionCtx_, tfm::file::JournalRecoveryMode::Resume);
    } else if (action == TuiPendingAction::CleanTempFiles) {
        TuiActions::cleanTempFiles(state_, actionCtx_);
    } else if (action == TuiPendingAction::ApplyFilter) {
        TuiActions::applyFacetFilter(state_, actionCtx_);
    } else if (action == TuiPendingAction::SaveSettings) {
        TuiActions::saveSettings(state_, actionCtx_);
    } else if (action == TuiPendingAction::ShowScrapers) {
        TuiActions::showScraperCfg(state_, actionCtx_);
    } else if (action == TuiPendingAction::ListMovieSets) {
        TuiActions::listMovieSets(state_, actionCtx_);
    } else if (action == TuiPendingAction::ToggleApiServer) {
        if ((actionCtx_.apiServer != nullptr) && actionCtx_.apiServer->isRunning()) {
            TuiActions::stopApiServer(state_, actionCtx_);
            state_.apiServerActive = false;
        } else {
            tfm::media::HttpServerConfig cfg{};
            cfg.host = state_.apiHost;
            cfg.port = state_.apiPort;
            state_.apiServerActive =
                TuiActions::startApiServer(state_, actionCtx_, cfg, state_.apiKey);
        }
    }

    actionCtx_.fs = savedFs;
}

void TuiApp::loadTasks(const std::vector<tfm::file::TaskInfo>& tasks) {
    state_.items.erase(
        std::remove_if(state_.items.begin(),
                       state_.items.end(),
                       [](const TuiItem& it) { return it.tab == TuiTab::Tasks; }),
        state_.items.end());

    for (const tfm::file::TaskInfo& t : tasks) {
        std::uint64_t pct{0U};
        if (t.total > 0U) {
            pct = (t.completed >= t.total) ? 100U : ((t.completed * 100U) / t.total);
        }
        TuiItem item{};
        item.label = std::string{"["} + taskStateLabel(t.state) + "] " + std::to_string(pct) +
                     "% " + t.name;
        item.detail = t.subtask.empty() ? "Idle" : t.subtask;
        item.tab = TuiTab::Tasks;
        state_.items.push_back(std::move(item));
    }
    if (state_.activeTab == TuiTab::Tasks) {
        const std::vector<std::size_t> vis{TuiController::visibleIndices(state_)};
        if (vis.empty()) {
            state_.selectedIdx = 0U;
        } else if (state_.selectedIdx >= vis.size()) {
            state_.selectedIdx = vis.size() - 1U;
        }
    }
}

void TuiApp::executeWorkspaceAction(TuiPendingAction action) {
    if (workspace_ == nullptr) {
        state_.statusText = "Workspace not attached";
        return;
    }

    if (action == TuiPendingAction::AddSource) {
        const bool added{workspace_->addSource(state_.inputPath, state_.inputKind)};
        state_.inputPath.clear();
        state_.sourceLines = formatSourceLines(workspace_->sources());
        if (added) {
            state_.modalIdx = state_.sourceLines.empty() ? 0U : (state_.sourceLines.size() - 1U);
            state_.statusText = "Source added (Enter to scan)";
        } else {
            state_.statusText = "Source rejected (empty or duplicate)";
        }
        return;
    }

    if (action == TuiPendingAction::RemoveSource) {
        if (workspace_->removeSource(state_.actionIndex)) {
            state_.sourceLines = formatSourceLines(workspace_->sources());
            if (state_.sourceLines.empty()) {
                state_.modalIdx = 0U;
            } else if (state_.modalIdx >= state_.sourceLines.size()) {
                state_.modalIdx = state_.sourceLines.size() - 1U;
            }
            refreshAllTabs();
            state_.statusText = "Source removed";
        } else {
            state_.statusText = "No source selected";
        }
        return;
    }

    if (action == TuiPendingAction::ToggleSource) {
        if (workspace_->toggleSource(state_.actionIndex)) {
            state_.sourceLines = formatSourceLines(workspace_->sources());
            state_.statusText = "Source toggled";
        }
        return;
    }

    if (action == TuiPendingAction::ScanAllSources) {
        workspace_->setScanSettings(state_.scanSettings);
        const std::size_t submitted{workspace_->scanAllSources()};
        if (submitted == 0U) {
            state_.statusText = "No enabled data sources configured";
        } else {
            state_.statusText = "Scanning " + std::to_string(submitted) + " source(s)...";
        }
        return;
    }

    if (action == TuiPendingAction::ScanExactDups) {
        if (workspace_->scanExactDups()) {
            state_.statusText = "Scanning exact duplicates...";
        } else {
            state_.statusText = "No enabled data sources for duplicate scan";
        }
        return;
    }

    if (action == TuiPendingAction::DrillDownStorage) {
        if (workspace_->drillDownStorage(state_.actionIndex)) {
            loadDiskUsage(workspace_->diskUsageTree(), workspace_->diskUsageRoot());
            const tfm::file::DiskNode* const node{
                workspace_->diskUsageTree().nodeAt(workspace_->diskUsageRoot())};
            if (node != nullptr) {
                state_.statusText = "Map: " + node->fullPath;
            }
        }
        return;
    }

    if (action == TuiPendingAction::DrillUpStorage) {
        if (workspace_->drillUpStorage()) {
            loadDiskUsage(workspace_->diskUsageTree(), workspace_->diskUsageRoot());
            const tfm::file::DiskNode* const node{
                workspace_->diskUsageTree().nodeAt(workspace_->diskUsageRoot())};
            if (node != nullptr) {
                state_.statusText = "Map: " + node->fullPath;
            }
        }
        return;
    }

    if (action == TuiPendingAction::CancelTasks) {
        workspace_->cancelAllTasks();
        state_.statusText = "Cancelled active tasks";
    }
}

void TuiApp::syncWorkspace() {
    if (workspace_ == nullptr) {
        return;
    }
    if (autoWatchDirty_.exchange(false, std::memory_order_acq_rel)) {
        static_cast<void>(workspace_->scanAllSources());
        state_.statusText = "Auto-watch triggered rescan";
    }
    const tfm::media::WorkspaceDrainResult drained{workspace_->drainCompleted()};
    if (drained.sourcesChanged) {
        state_.sourceLines = formatSourceLines(workspace_->sources());
    }
    if (drained.catalogChanged) {
        loadFiles(workspace_->files());
        loadMovies(workspace_->movies());
        loadTvShows(workspace_->shows());
        loadSongs(workspace_->songs());
    }
    if (drained.storageChanged) {
        loadDiskUsage(workspace_->diskUsageTree(), workspace_->diskUsageRoot());
    }
    if (drained.dupsChanged) {
        loadExactDuplicates(workspace_->exactDupReport());
    }
    if (!drained.statusText.empty()) {
        state_.statusText = drained.statusText;
    }
    const std::vector<tfm::file::TaskInfo> tasks{workspace_->tasksSnapshot()};
    loadTasks(tasks);

    std::size_t activeCount{0U};
    std::uint64_t sumDone{0U};
    std::uint64_t sumTotal{0U};
    std::string activeLabel{};
    for (const tfm::file::TaskInfo& t : tasks) {
        if ((t.state != tfm::file::TaskState::Queued) &&
            (t.state != tfm::file::TaskState::Running)) {
            continue;
        }
        ++activeCount;
        if (t.total > 0U) {
            sumDone += std::min<std::uint64_t>(t.completed, t.total);
            sumTotal += t.total;
        }
        if (activeLabel.empty()) {
            activeLabel = t.subtask.empty() ? t.name : t.subtask;
        }
    }
    state_.activeTaskCount = activeCount;
    if (activeCount == 0U) {
        state_.activeTaskPercent = -1;
        state_.activeTaskLabel.clear();
    } else {
        ++state_.spinnerTick;
        state_.activeTaskPercent =
            (sumTotal == 0U) ? -1 : static_cast<int>((sumDone * 100ULL) / sumTotal);
        state_.activeTaskLabel = std::move(activeLabel);
    }
}

void TuiApp::refreshAllTabs() {
    if (workspace_ == nullptr) {
        return;
    }
    loadFiles(workspace_->files());
    loadMovies(workspace_->movies());
    loadTvShows(workspace_->shows());
    loadSongs(workspace_->songs());
    loadDiskUsage(workspace_->diskUsageTree(), workspace_->diskUsageRoot());
    const std::vector<tfm::file::TaskInfo> tasks{workspace_->tasksSnapshot()};
    loadTasks(tasks);

    std::size_t activeCount{0U};
    std::uint64_t sumDone{0U};
    std::uint64_t sumTotal{0U};
    std::string activeLabel{};
    for (const tfm::file::TaskInfo& t : tasks) {
        if ((t.state != tfm::file::TaskState::Queued) &&
            (t.state != tfm::file::TaskState::Running)) {
            continue;
        }
        ++activeCount;
        if (t.total > 0U) {
            sumDone += std::min<std::uint64_t>(t.completed, t.total);
            sumTotal += t.total;
        }
        if (activeLabel.empty()) {
            activeLabel = t.subtask.empty() ? t.name : t.subtask;
        }
    }
    state_.activeTaskCount = activeCount;
    if (activeCount == 0U) {
        state_.activeTaskPercent = -1;
        state_.activeTaskLabel.clear();
    } else {
        ++state_.spinnerTick;
        state_.activeTaskPercent =
            (sumTotal == 0U) ? -1 : static_cast<int>((sumDone * 100ULL) / sumTotal);
        state_.activeTaskLabel = std::move(activeLabel);
    }
}

} // namespace tfm::tui
