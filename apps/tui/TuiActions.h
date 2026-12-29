/// @file TuiActions.h
/// @brief Pure C++17 zero-Qt Tier 1 action handlers for tfm-tui parity modals and hotkeys.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "HttpApiRouter.h"
#include "HttpApiServer.h"
#include "IFileSystem.h"
#include "IHttpClient.h"
#include "KodiRpcClient.h"
#include "MediaServerRefresh.h"
#include "LibraryWorkspace.h"
#include "PostProcessRunner.h"
#include "RenameJournal.h"
#include "RenamerEngine.h"
#include "ResponseCache.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "SyncTypes.h"
#include "TuiTypes.h"

namespace tfm::tui {

/// @struct TuiActionContext
/// @brief Injectable non-owning Tier 1 seams and transient modal state for TuiActions.
struct TuiActionContext final {
    tfm::file::IFileSystem* fs{nullptr};
    tfm::media::LibraryWorkspace* workspace{nullptr};
    tfm::scraper::ScraperRegistry* registry{nullptr};
    tfm::scraper::IHttpClient* http{nullptr};
    tfm::scraper::ResponseCache* responseCache{nullptr};

    std::string syncLocalDir{};
    std::string syncRemoteDir{};
    tfm::sync::SyncVariant syncVariant{tfm::sync::SyncVariant::TwoWay};
    tfm::sync::ConflictPolicy syncConflict{tfm::sync::ConflictPolicy::ManualQueue};

    tfm::file::RenamePlan renamePlan{};
    std::vector<tfm::scraper::ArtworkCandidate> artCandidates{};
    std::vector<tfm::scraper::TrailerResult> trailerCandidates{};
    std::vector<tfm::scraper::SubtitleResult> subCandidates{};
    tfm::sync::SyncPlan syncPlan{};
    bool hasSyncPlan{false};

    std::unique_ptr<tfm::media::IApiJobSink> apiSink{};
    std::unique_ptr<tfm::media::HttpApiRouter> apiRouter{};
    std::unique_ptr<tfm::media::HttpApiServer> apiServer{};
};

/// @class TuiActions
/// @brief Executes TUI parity actions against Tier 1 Core services (Rename, Art, Subs, Sync,
///        Faceted Filter, Bulk Edit, Export, Media Dedup, Safe Delete, Probe, NFO, Doctor).
class TuiActions final {
public:
    /// @brief Build a dry-run RenamePlan for the selected item and populate modalLines.
    static void buildRenamePreview(TuiState& state, TuiActionContext& ctx);

    /// @brief Apply the pending RenamePlan via RenamerEngine::applyPlan().
    static void applyRenamePlan(TuiState& state, TuiActionContext& ctx);

    /// @brief Aggregate artwork & trailers for the selected item via ArtworkDownloader.
    static void searchArtwork(TuiState& state, TuiActionContext& ctx);

    /// @brief Save the selected artwork or trailer candidate atomically.
    static void saveArtwork(TuiState& state, TuiActionContext& ctx);

    /// @brief Compute OpenSubtitlesHash and aggregate subtitle candidates.
    static void searchSubtitles(TuiState& state, TuiActionContext& ctx);

    /// @brief Download and save the selected subtitle candidate atomically.
    static void downloadSubtitle(TuiState& state, TuiActionContext& ctx);

    /// @brief Run local Whisper ASR stub/external generator for the selected video.
    static void generateSubtitle(TuiState& state, TuiActionContext& ctx);

    /// @brief Compute a read-only SyncPlan for configured local/remote roots.
    static void planSync(TuiState& state, TuiActionContext& ctx);

    /// @brief Execute the effective SyncPlan honoring per-row skip overrides.
    static void applySync(TuiState& state, TuiActionContext& ctx);

    /// @brief Apply BulkMetadataEditor patch to multi-selected (or current) media items.
    /// @return True if catalog entities were modified.
    [[nodiscard]] static bool applyBulkEdit(TuiState& state, TuiActionContext& ctx);

    /// @brief Export the active catalog tab atomically via CatalogExporter.
    static void exportCatalog(TuiState& state, TuiActionContext& ctx);

    /// @brief Run MediaDuplicateFinder across workspace sources and populate Duplicates tab.
    static void scanMediaDups(TuiState& state, TuiActionContext& ctx);

    /// @brief Delete only user-marked duplicate files via IFileSystem::removeFile().
    static void deleteMarkedDups(TuiState& state, TuiActionContext& ctx);

    /// @brief Re-probe the selected Movie or Song via CompositeMediaProbe.
    /// @return True if catalog entities were updated.
    [[nodiscard]] static bool reprobeSelected(TuiState& state, TuiActionContext& ctx);

    /// @brief Render NFO preview lines for the selected Movie or TvShow in state.nfoDialect.
    static void loadNfoPreview(TuiState& state, TuiActionContext& ctx);

    /// @brief Write the previewed NFO atomically alongside the selected entity.
    static void writeNfoFile(TuiState& state, TuiActionContext& ctx);

    /// @brief Populate Doctor modal with external tool availability and pending rename journal status.
    static void runDoctor(TuiState& state, TuiActionContext& ctx);

    /// @brief Recover a pending rename journal via workspace (Rollback or Resume) and refresh Doctor lines.
    static void recoverRenameJournal(TuiState& state,
                                     TuiActionContext& ctx,
                                     tfm::file::JournalRecoveryMode mode);

    /// @brief Sweep orphaned `.tfm-tmp-*` files in workspace dataDir/configDir and update status.
    static void cleanTempFiles(TuiState& state, TuiActionContext& ctx);

    /// @brief Run Trakt.tv bi-directional sync against workspace movies/shows into modalLines.
    static void runTraktSync(TuiState& state, TuiActionContext& ctx, bool dryRun = false);

    /// @brief Cache `.actors/` headshots for the selected Movie or TvShow.
    static void cacheSelectedActors(TuiState& state, TuiActionContext& ctx, bool overwrite = false);

    /// @brief Run a named post-process action against the selected workspace entity.
    static void runPostProcess(TuiState& state,
                               TuiActionContext& ctx,
                               std::string_view actionName,
                               tfm::media::IProcessRunner* runner = nullptr,
                               bool dryRun = false);

    /// @brief Trigger a Kodi JSON-RPC 2.0 action ("ping", "scan-video", "scan-audio", "clean-video", "clean-audio").
    static void runKodiRpc(TuiState& state,
                           TuiActionContext& ctx,
                           const tfm::scraper::KodiRpcConfig& cfg,
                           std::string_view action,
                           std::string_view directory = {});

    /// @brief Trigger a Jellyfin / Emby / Plex library refresh over ctx.http.
    static void runServerRefresh(TuiState& state,
                                 TuiActionContext& ctx,
                                 const tfm::scraper::MediaServerConfig& cfg);

    /// @brief Populate modalLines with grouped Movie Sets from ctx.workspace->movies().
    static void listMovieSets(TuiState& state, TuiActionContext& ctx);

    /// @brief Start the embedded HTTP REST API server owned by ctx (fail-closed on empty apiKey).
    [[nodiscard]] static bool startApiServer(TuiState& state,
                                             TuiActionContext& ctx,
                                             const tfm::media::HttpServerConfig& cfg,
                                             std::string_view apiKey);

    /// @brief Stop the embedded HTTP REST API server owned by ctx cleanly.
    static void stopApiServer(TuiState& state, TuiActionContext& ctx) noexcept;

    /// @brief Apply faceted MediaFilter query expression when state.filterText has facet tokens.
    static void applyFacetFilter(TuiState& state, TuiActionContext& ctx);

    /// @brief Persist updated ScanSettings, MediaScanSettings, NfoDialect, and ScrapeSettings.
    static void saveSettings(TuiState& state, TuiActionContext& ctx);

    /// @brief Populate a read-only modal summarizing configured scraper providers (secrets redacted).
    static void showScraperCfg(TuiState& state, TuiActionContext& ctx);

    /// @brief Probe one or all registered scrapers via ScraperDoctor into modalLines (redacted).
    static void runScraperDoctor(TuiState& state,
                                 TuiActionContext& ctx,
                                 std::string_view providerId = {});
};

} // namespace tfm::tui
