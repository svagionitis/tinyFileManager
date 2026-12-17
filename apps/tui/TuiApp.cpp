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
#include "StillFrameGrabber.h"
#include "TuiRenderer.h"
#include "TuiState.h"

namespace tfm::tui {

TuiApp::TuiApp(ITerminal& terminal, TuiState initialState)
    : terminal_{terminal}, state_{std::move(initialState)} {}

int TuiApp::run(std::size_t maxIterations) {
    static_cast<void>(terminal_.enterRawMode());

    std::uint16_t cols{80U};
    std::uint16_t rows{24U};
    static_cast<void>(terminal_.size(cols, rows));
    screen_.resize(cols, rows);

    std::size_t iter{0U};
    while (!state_.quitRequested) {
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
            TuiController::handleKey(state_, ev);
            if (state_.pendingAction != TuiPendingAction::None) {
                executePendingAction();
            }
        }
    }

    terminal_.leaveRawMode();
    return 0;
}

void TuiApp::executePendingAction() {
    const TuiPendingAction action{state_.pendingAction};
    state_.pendingAction = TuiPendingAction::None;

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

    for (std::size_t g{0U}; g < report.groups.size(); ++g) {
        const tfm::file::ExactDupGroup& grp{report.groups[g]};
        const std::string sizeStr{tfm::file::formatFileSize(grp.fileSize.value())};
        for (std::size_t k{0U}; k < grp.items.size(); ++k) {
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
            detail.append(" | " + std::to_string(m.runtime->value()) + " min");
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

} // namespace tfm::tui
