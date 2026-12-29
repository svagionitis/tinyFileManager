/// @file FileManagerController.h
/// @brief Tier 2 QObject facade bridging Tier 1 Core services to Qt6 GUI views.
#pragma once

#include <cstddef>
#include <cstdint>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <QList>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include "ActorThumbCache.h"
#include "ArtworkCache.h"
#include "ArtworkChooserModel.h"
#include "BatchRetryQueue.h"
#include "BatchRetryRunner.h"
#include "ResponseCache.h"
#include "SqliteResponseCacheStore.h"
#include "ArtworkDownloader.h"
#include "BulkMetadataEditor.h"
#include "CatalogExporter.h"
#include "DataSourceModel.h"
#include "DiskUsageTree.h"
#include "DuplicateTreeModel.h"
#include "EpisodeOrdering.h"
#include "ExactDuplicateFinder.h"
#include "FileTableModel.h"
#include "HttpApiRouter.h"
#include "HttpApiServer.h"
#include "HttpClientConfig.h"
#include "FolderWatchService.h"
#include "IFileSystem.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "KodiRpcClient.h"
#include "LibraryWorkspace.h"
#include "MatchPinStore.h"
#include "MediaServerRefresh.h"
#include "MetaScraper.h"
#include "MissingEpisodeDetector.h"
#include "MissingSetMovieDetector.h"
#include "MediaInspectorBuilder.h"
#include "MediaDuplicateFinder.h"
#include "MediaFilesModel.h"
#include "MediaScanSettings.h"
#include "ModuleConfigs.h"
#include "MovieTableModel.h"
#include "NfoCodec.h"
#include "OsFileWatcher.h"
#include "PostProcessRunner.h"
#include "RenameJournal.h"
#include "RenamerPresets.h"
#include "StillFrameGrabber.h"
#include "MusicTableModel.h"
#include "IHttpClient.h"
#include "FieldProvenance.h"
#include "MetadataMerge.h"
#include "ScanSettings.h"
#include "ScrapeCandidateModel.h"
#include "ScraperConfigSchema.h"
#include "ScraperConfigStore.h"
#include "ScraperDoctor.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "SubtitleTableModel.h"
#include "SyncConflictModel.h"
#include "SyncPlanModel.h"
#include "SyncFilter.h"
#include "SyncTypes.h"
#include "TaskListModel.h"
#include "TaskScheduler.h"
#include "TaskTracker.h"
#include "TrailerTableModel.h"
#include "TraktAuth.h"
#include "TraktSyncClient.h"
#include "TvShowTableModel.h"
#include "UiViewPrefs.h"

namespace tfm::qt {

/// @class FileManagerController
/// @brief Owns Qt models and marshals Tier 1 Core tasks onto the Qt GUI thread.
class FileManagerController final : public QObject {
    Q_OBJECT

public:
    /// @brief Construct a controller bound to an injectable IFileSystem seam.
    /// @param[in] fs Non-owning reference to IFileSystem (LocalFileSystem or MockFileSystem).
    /// @param[in] parent Optional Qt parent object.
    explicit FileManagerController(tfm::file::IFileSystem& fs, QObject* parent = nullptr);

    /// @brief Destructor stopping any queued background tasks cleanly.
    ~FileManagerController() override;

    /// @brief Access FileTableModel for Qt views.
    [[nodiscard]] FileTableModel* fileModel() noexcept { return &fileModel_; }

    /// @brief Access MovieTableModel for Qt views.
    [[nodiscard]] MovieTableModel* movieModel() noexcept { return &movieModel_; }

    /// @brief Access TvShowTableModel for Qt views.
    [[nodiscard]] TvShowTableModel* tvShowModel() noexcept { return &tvShowModel_; }

    /// @brief Access MediaFilesModel for the right-pane entity asset inspector.
    [[nodiscard]] MediaFilesModel* mediaFilesModel() noexcept { return &mediaFilesModel_; }

    /// @brief Access MusicTableModel for Qt views.
    [[nodiscard]] MusicTableModel* musicModel() noexcept { return &musicModel_; }

    /// @brief Access SyncConflictModel for Qt views.
    [[nodiscard]] SyncConflictModel* conflictModel() noexcept { return &conflictModel_; }

    /// @brief Access SyncPlanModel for the Pre-Sync Comparison Grid.
    [[nodiscard]] SyncPlanModel* syncPlanModel() noexcept { return &syncPlanModel_; }

    /// @brief Access DataSourceModel for multi-source configuration views.
    [[nodiscard]] DataSourceModel* dataSourceModel() noexcept { return &dataSourceModel_; }

    /// @brief Access TaskListModel for the clickable bottom progress bar and job popup.
    [[nodiscard]] TaskListModel* taskListModel() noexcept { return &taskListModel_; }

    /// @brief Access DuplicateTreeModel for exact and perceptual duplicate views.
    [[nodiscard]] DuplicateTreeModel* duplicateModel() noexcept { return &duplicateModel_; }

    /// @brief Access SubtitleTableModel for VLsub-style subtitle search results.
    [[nodiscard]] SubtitleTableModel* subtitleModel() noexcept { return &subtitleModel_; }

    /// @brief Access ArtworkChooserModel for browsing artwork candidates.
    [[nodiscard]] ArtworkChooserModel* artworkModel() noexcept { return &artworkModel_; }

    /// @brief Access TrailerTableModel for browsing scraped trailers.
    [[nodiscard]] TrailerTableModel* trailerModel() noexcept { return &trailerModel_; }

    /// @brief Access ScrapeCandidateModel for interactive scrape search results.
    [[nodiscard]] ScrapeCandidateModel* scrapeCandidateModel() noexcept {
        return &scrapeCandidateModel_;
    }

    /// @brief Inject a non-owning ScraperRegistry for interactive search and metadata fetch.
    /// @param[in] registry Registry pointer (nullptr disables network scraping).
    void setScraperRegistry(tfm::scraper::ScraperRegistry* registry) noexcept {
        scraperRegistry_ = registry;
    }

    /// @brief Inject a non-owning IHttpClient for bounded poster thumbnail downloads.
    /// @param[in] http HTTP client pointer (nullptr disables remote poster fetch).
    void setHttpClient(tfm::scraper::IHttpClient* http) noexcept { httpClient_ = http; }

    /// @brief List available scraper slugs for the given media kind (prefixed by "all").
    /// @param[in] kind Target ScraperMediaKind.
    /// @return List of provider slugs.
    [[nodiscard]] QStringList availableScrapers(tfm::scraper::ScraperMediaKind kind) const;

    /// @brief List all registered scraper provider IDs (sorted).
    [[nodiscard]] QStringList allScraperIds() const;

    /// @brief Return declarative configuration schema for a scraper provider.
    [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> scraperConfigSchema(
        const QString& providerId) const;

    /// @brief Return canonical default API base URL for a scraper provider.
    [[nodiscard]] QString defaultBaseUrl(const QString& providerId) const;

    /// @brief Load persisted ScraperConfig for providerId (missing file returns defaults).
    [[nodiscard]] bool loadScraperConfig(const QString& providerId,
                                         tfm::scraper::ScraperConfig& outCfg) const;

    /// @brief Persist ScraperConfig atomically and apply it to the live provider.
    [[nodiscard]] bool saveScraperConfig(const QString& providerId,
                                         const tfm::scraper::ScraperConfig& cfg);

    /// @brief Reset ScraperConfig for providerId to schema defaults and reconfigure provider.
    [[nodiscard]] bool resetScraperConfig(const QString& providerId);

    /// @brief Probe one or all registered scrapers asynchronously via ScraperDoctor.
    /// @param[in] providerId Target slug, or empty to probe every registered provider.
    Q_INVOKABLE void runScraperDoctor(const QString& providerId = QString{});

    /// @brief Return the most recent redacted ScraperDoctor diagnostics snapshot.
    [[nodiscard]] std::vector<tfm::scraper::ProviderDiag> lastScraperDoctorResults() const {
        return lastDoctorResults_;
    }

    /// @brief Pin an external ID for future scrape searches (persisted to match_pins.json).
    [[nodiscard]] bool pinScrapeCandidate(tfm::scraper::ScraperMediaKind kind,
                                          const QString& title,
                                          int year,
                                          const QString& providerId,
                                          const QString& externalId);

    /// @brief Remove a pinned match override for the given media key.
    [[nodiscard]] bool unpinScrapeMatch(tfm::scraper::ScraperMediaKind kind,
                                        const QString& title,
                                        int year);

    /// @brief Reject a candidate so future scrape searches filter it out.
    [[nodiscard]] bool rejectScrapeCandidate(tfm::scraper::ScraperMediaKind kind,
                                             const QString& title,
                                             int year,
                                             const QString& providerId,
                                             const QString& externalId);

    /// @brief Access the loaded MatchPinStore (read-only).
    [[nodiscard]] const tfm::scraper::MatchPinStore& matchPinStore() const noexcept {
        return matchPinStore_;
    }

    /// @brief Return sorted snapshot of all persisted (mapKey, MatchPinEntry) pairs.
    [[nodiscard]] std::vector<std::pair<std::string, tfm::scraper::MatchPinEntry>>
    listPinEntries() const;

    /// @brief Unpin a match addressed by its canonical mapKey string and persist.
    [[nodiscard]] bool unpinByKey(const QString& mapKey);

    /// @brief Clear rejections addressed by canonical mapKey string and persist.
    [[nodiscard]] bool clearRejectionsByKey(const QString& mapKey);

    /// @brief Bind and load match_pins.json from a persistent file path.
    [[nodiscard]] bool loadMatchPins(const QString& filePath);

    /// @brief Refresh only expired, non-manual movie fields using FieldProvenanceMap.
    /// @return Number of fields updated on the target movie row.
    [[nodiscard]] int refreshStaleMovieFields(int movieRow,
                                              const tfm::media::Movie& scraped,
                                              tfm::media::FieldProvenanceMap& provMap,
                                              std::int64_t nowMs,
                                              std::int64_t maxAgeDays,
                                              std::string_view providerId);

    /// @brief Build a read-only Movie diff annotated with FieldProvenanceMap origins.
    [[nodiscard]] std::vector<tfm::scraper::FieldDiffProvRow> diffMovieWithProv(
        int movieRow,
        const tfm::media::Movie& scraped,
        const tfm::media::FieldProvenanceMap& provMap,
        std::string_view nextProvider) const;

    /// @brief Load persisted per-field provenance for movieRow from catalog SQLite DB.
    [[nodiscard]] bool loadMovieProvenance(int movieRow,
                                           tfm::media::FieldProvenanceMap& outProv) const;

    /// @brief Persist per-field provenance for movieRow into catalog SQLite DB.
    [[nodiscard]] bool saveMovieProvenance(int movieRow,
                                           const tfm::media::FieldProvenanceMap& prov);

    /// @brief Bind and load batch_retry.json from filePath.
    [[nodiscard]] bool loadRetryQueue(const QString& filePath);

    /// @brief Enqueue a failed batch scrape item and persist if path is bound.
    [[nodiscard]] bool enqueueRetryItem(std::string_view itemKey,
                                        tfm::scraper::ScraperMediaKind kind,
                                        std::string_view providerId,
                                        tfm::scraper::ScraperError err,
                                        std::int64_t nowMs,
                                        std::int64_t retryAfterMs = 0);

    /// @brief Prune exhausted retry entries and persist if path is bound.
    std::size_t pruneRetryQueue(
        std::uint32_t maxAttempts = tfm::scraper::BatchRetryQueue::kDefaultMaxAttempts);

    /// @brief Number of items currently in the retry queue.
    [[nodiscard]] std::size_t retryQueueSize() const noexcept { return retryQueue_.size(); }

    /// @brief Return all retry queue items sorted by earliest nextRetryAtMs.
    [[nodiscard]] std::vector<tfm::scraper::RetryItem> listRetryItems() const;

    /// @brief Drop a single item from the retry queue and persist if path is bound.
    [[nodiscard]] bool dropRetryItem(const QString& itemKey);

    /// @brief Clear all items from the retry queue and persist if path is bound.
    void clearRetryQueue();

    /// @brief Format and append a redacted HTTP diagnostic event (<= 256 lines).
    void recordHttpLog(const tfm::scraper::HttpLogEvent& ev);

    /// @brief Return recent redacted HTTP log lines (oldest first).
    [[nodiscard]] QStringList httpLogLines() const;

    /// @brief Clear buffered redacted HTTP log lines.
    void clearHttpLog();

    /// @brief Run one cooperative retry tick over due items using BatchRetryRunner.
    [[nodiscard]] tfm::scraper::RetryTickStats runRetryTickOnce(
        std::int64_t nowMs,
        const tfm::scraper::RetryHandlerFn& handler);

    /// @brief Open and attach a SQLite persistent L2 store to the shared ResponseCache.
    [[nodiscard]] bool attachHttpCache(const QString& dbPath);

    /// @brief Prune expired entries from the attached persistent HTTP cache.
    std::size_t pruneHttpCache();

    /// @brief Clear all entries from both L1 and attached persistent HTTP cache.
    void clearHttpCache();

    /// @brief Number of persisted entries in the attached HTTP cache (0 if detached).
    [[nodiscard]] std::size_t httpCacheEntryCount() const;

    /// @brief Total persisted payload bytes in the attached HTTP cache (0 if detached).
    [[nodiscard]] std::size_t httpCacheTotalBytes() const;

    /// @brief Access the shared ResponseCache instance.
    [[nodiscard]] tfm::scraper::ResponseCache* responseCache() noexcept { return &responseCache_; }

    /// @brief Search configured scrapers asynchronously and populate scrapeCandidateModel().
    /// @param[in] providerSlug Specific provider slug, or "all" / empty for fan-out.
    /// @param[in] kind Movie, TvShow, or Song.
    /// @param[in] title Media title query.
    /// @param[in] year Optional release year (0 = unset).
    /// @param[in] language ISO 639-1 2-letter code (default "en").
    Q_INVOKABLE void searchScrapeMatches(const QString& providerSlug,
                                         tfm::scraper::ScraperMediaKind kind,
                                         const QString& title,
                                         int year = 0,
                                         const QString& language = QStringLiteral("en"));

    /// @brief Download and cache a bounded poster thumbnail (<= 4 MiB) for a candidate URL.
    /// @param[in] posterUrl Remote HTTP(S) image URL.
    Q_INVOKABLE void fetchScrapePoster(const QString& posterUrl);

    /// @brief Fetch full Movie details for a selected row in scrapeCandidateModel().
    [[nodiscard]] bool fetchScrapeMovie(int candidateRow,
                                        const QString& language,
                                        tfm::media::Movie& outMovie,
                                        QString& outError) const;

    /// @brief Fetch full TvShow details for a selected row in scrapeCandidateModel().
    [[nodiscard]] bool fetchScrapeShow(int candidateRow,
                                       const QString& language,
                                       tfm::media::TvShow& outShow,
                                       QString& outError) const;

    /// @brief Fetch full Song details for a selected row in scrapeCandidateModel().
    [[nodiscard]] bool fetchScrapeSong(int candidateRow,
                                       const QString& language,
                                       tfm::media::Song& outSong,
                                       QString& outError) const;

    /// @brief Apply selected scraped Movie fields to movieRow in MovieTableModel and workspace.
    /// @return Number of fields updated (0 if row invalid or nothing changed).
    [[nodiscard]] int applyScrapedMovie(int movieRow,
                                        const tfm::media::Movie& scraped,
                                        const tfm::scraper::ScrapeFieldMask& mask,
                                        tfm::scraper::OverwriteMode mode,
                                        bool writeNfo = false);

    /// @brief Apply selected scraped TvShow fields to showRow in TvShowTableModel and workspace.
    /// @return Number of fields updated.
    [[nodiscard]] int applyScrapedShow(int showRow,
                                       const tfm::media::TvShow& scraped,
                                       const tfm::scraper::ScrapeFieldMask& mask,
                                       tfm::scraper::OverwriteMode mode);

    /// @brief Apply selected scraped Song fields to songRow in MusicTableModel and workspace.
    /// @return Number of fields updated.
    [[nodiscard]] int applyScrapedSong(int songRow,
                                       const tfm::media::Song& scraped,
                                       const tfm::scraper::ScrapeFieldMask& mask,
                                       tfm::scraper::OverwriteMode mode);

    /// @brief Replace editable fields of a single Movie (preserving id, sourceId, and files).
    /// @param[in] row Zero-based row in MovieTableModel.
    /// @param[in] updated Edited Movie payload.
    /// @param[in] writeNfo When true, atomically writes the updated NFO sidecar(s).
    /// @return True if updated; false if row is out of range.
    [[nodiscard]] bool updateMovie(int row,
                                   const tfm::media::Movie& updated,
                                   bool writeNfo = false);

    /// @brief Replace editable fields of a single TvShow (preserving id, sourceId, and seasons).
    /// @param[in] row Zero-based row in TvShowTableModel.
    /// @param[in] updated Edited TvShow payload.
    /// @param[in] writeNfo When true, atomically writes tvshow.nfo when source root exists.
    /// @return True if updated; false if row is out of range.
    [[nodiscard]] bool updateTvShow(int row,
                                    const tfm::media::TvShow& updated,
                                    bool writeNfo = false);

    /// @brief Replace editable fields of a single Episode (preserving id, showId, and files).
    /// @param[in] showRow Zero-based row in TvShowTableModel.
    /// @param[in] seasonIdx Zero-based season index.
    /// @param[in] epIdx Zero-based episode index inside the season.
    /// @param[in] updated Edited Episode payload.
    /// @return True if updated; false if any index is out of range.
    [[nodiscard]] bool updateEpisode(int showRow,
                                     int seasonIdx,
                                     int epIdx,
                                     const tfm::media::Episode& updated);

    /// @brief Save a selected trailer URL as a Kodi `.strm` file via ArtworkDownloader.
    /// @param[in] targetDir Destination folder path.
    /// @param[in] stem Media filename stem.
    /// @param[in] trailer Selected trailer candidate.
    /// @param[in] tmpl Configurable naming template (empty = default).
    /// @param[in] overwrite Overwrite existing file if true; otherwise skip.
    /// @return Saved path on success, or empty QString on error.
    [[nodiscard]] QString saveTrailerStrm(const QString& targetDir,
                                          const QString& stem,
                                          const tfm::scraper::TrailerResult& trailer,
                                          const QString& tmpl = QString{},
                                          bool overwrite = false);

    /// @brief Download a selected trailer URL as MP4 via external `yt-dlp`.
    /// @param[in] targetDir Destination folder path.
    /// @param[in] stem Media filename stem.
    /// @param[in] trailer Selected trailer candidate.
    /// @param[in] tmpl Configurable naming template (empty = default).
    /// @param[in] overwrite Overwrite existing file if true; otherwise skip.
    /// @param[in] maxHeight Preferred max video height (default 1080).
    /// @return Saved `.mp4` path on success, or empty QString on error.
    [[nodiscard]] QString downloadTrailerYtDlp(const QString& targetDir,
                                               const QString& stem,
                                               const tfm::scraper::TrailerResult& trailer,
                                               const QString& tmpl = QString{},
                                               bool overwrite = false,
                                               std::uint32_t maxHeight = 1080U);

    /// @brief Check whether OS folder auto-watching is currently active.
    [[nodiscard]] bool autoWatchEnabled() const noexcept { return watchService_.isRunning(); }

    /// @brief Return configured OS folder auto-watch debounce window (ms).
    [[nodiscard]] std::uint32_t autoWatchDebounceMs() const noexcept { return autoWatchDebounceMs_; }

    /// @brief Enable or disable background OS folder watching for configured data sources.
    /// @param[in] enabled True to start watching enabled sources; false to stop cleanly.
    void setAutoWatchEnabled(bool enabled);

    /// @brief Configure the idle debounce window (ms) for OS folder auto-scan.
    /// @param[in] debounceMs Idle window in milliseconds (clamped >= 100 ms).
    void setAutoWatchDebounceMs(std::uint32_t debounceMs);

    /// @brief Apply a token rename plan via RenamerEngine::applyPlanWithOpts() and return applied count.
    [[nodiscard]] Q_INVOKABLE int applyRename(const QString& rootDir,
                                              const QString& tmpl,
                                              const QString& title,
                                              int year,
                                              bool cleanupEmptyDirs = false);

    /// @brief Return built-in plus saved user renamer presets.
    [[nodiscard]] std::vector<tfm::file::RenamerPreset> renamePresets() const;

    /// @brief Save or update a user renamer preset in `<dataDir>/rename_presets.json`.
    [[nodiscard]] bool saveRenamePreset(const tfm::file::RenamerPreset& preset);

    /// @brief Delete a user renamer preset by name (cannot delete built-in presets).
    [[nodiscard]] bool deleteRenamePreset(const QString& name);

    /// @brief Render NFO XML preview for a Movie row in the requested NfoDialect.
    [[nodiscard]] Q_INVOKABLE QString renderNfoPreview(int movieRow,
                                                       tfm::media::NfoDialect dialect) const;

    /// @brief Preview resolved relative NFO output path(s) for movieRow per MoviesConfig policy.
    [[nodiscard]] Q_INVOKABLE QStringList previewNfoPaths(int movieRow) const;

    /// @brief Write NFO XML atomically alongside the selected Movie in the requested NfoDialect.
    [[nodiscard]] Q_INVOKABLE bool writeMovieNfo(int movieRow, tfm::media::NfoDialect dialect);

    /// @brief Probe external CLI tools (`ffmpeg`, `gst-launch-1.0`, `whisper-cli`, `yt-dlp`) and journal status.
    [[nodiscard]] Q_INVOKABLE QStringList checkExternalTools() const;

    /// @brief Return true if an unrecovered rename_journal.json exists in dataDir.
    [[nodiscard]] Q_INVOKABLE bool hasPendingRenameJournal() const;

    /// @brief Return the canonical path to the pending rename_journal.json (empty if none).
    [[nodiscard]] Q_INVOKABLE QString pendingRenameJournalPath() const;

    /// @brief Recover an interrupted rename journal via Rollback or Resume.
    /// @param[in] mode Recovery direction (Rollback or Resume).
    /// @return Human-readable recovery summary.
    [[nodiscard]] Q_INVOKABLE QString recoverRenameJournal(tfm::file::JournalRecoveryMode mode);

    /// @brief Sweep orphaned `.tfm-tmp-*` files in dataDir (and distinct configDir).
    /// @return Number of temp files removed.
    [[nodiscard]] Q_INVOKABLE int cleanOrphanTempFiles();

    /// @brief Access bounded ArtworkCache.
    [[nodiscard]] ArtworkCache& artworkCache() noexcept { return artworkCache_; }

    /// @brief Access active global SyncFilterSet forwarded to sync jobs.
    [[nodiscard]] const tfm::sync::SyncFilterSet& syncFilter() const noexcept { return syncFilter_; }

    /// @brief Update global SyncFilterSet for subsequent sync runs.
    /// @param[in] filter New include/exclude, size, and time-span filter rules.
    void setSyncFilter(tfm::sync::SyncFilterSet filter) { syncFilter_ = std::move(filter); }

    /// @brief Configure sync bandwidth ceiling (bytes/sec, 0 = unlimited) and resume toggle.
    void setSyncTransferOpts(std::uint64_t maxBytesPerSec, bool enableResume) noexcept {
        syncBandwidthBps_ = maxBytesPerSec;
        syncEnableResume_ = enableResume;
    }

    /// @brief Return configured sync bandwidth ceiling in bytes/sec (0 = unlimited).
    [[nodiscard]] std::uint64_t syncBandwidthBps() const noexcept { return syncBandwidthBps_; }

    /// @brief Return whether `.tfm-part` resume is enabled for large sync transfers.
    [[nodiscard]] bool syncEnableResume() const noexcept { return syncEnableResume_; }

    /// @brief Configure `.tfm.lock` directory lockfiles and pre-flight free-space checks.
    void setSyncSafetyOpts(bool enableLockfiles, bool enableFreeSpace) noexcept {
        syncEnableLockfiles_ = enableLockfiles;
        syncEnableFreeSpace_ = enableFreeSpace;
    }

    /// @brief Return whether `.tfm.lock` directory lockfiles are enabled for sync.
    [[nodiscard]] bool syncEnableLockfiles() const noexcept { return syncEnableLockfiles_; }

    /// @brief Return whether pre-flight free-space verification is enabled for sync.
    [[nodiscard]] bool syncEnableFreeSpace() const noexcept { return syncEnableFreeSpace_; }

    /// @brief Access current client-configurable ScanSettings.
    [[nodiscard]] const tfm::file::ScanSettings& scanSettings() const noexcept { return scanSettings_; }

    /// @brief Apply and persist updated ScanSettings.
    /// @param[in] settings New scan concurrency and comparison settings.
    void updateScanSettings(const tfm::file::ScanSettings& settings);

    /// @brief Access current client-configurable MediaScanSettings.
    [[nodiscard]] const tfm::media::MediaScanSettings& mediaScanSettings() const noexcept {
        return mediaScanSettings_;
    }

    /// @brief Apply and persist updated MediaScanSettings.
    /// @param[in] settings New media grouping and sidecar settings.
    void updateMediaScanSettings(const tfm::media::MediaScanSettings& settings);

    /// @brief Access current global application configuration (`config.json`).
    [[nodiscard]] const tfm::media::AppConfig& appConfig() const noexcept {
        return workspace_.moduleConfigs().app;
    }

    /// @brief Access current Files module JSON configuration (`files.json`).
    [[nodiscard]] const tfm::media::FilesConfig& filesConfig() const noexcept {
        return workspace_.moduleConfigs().files;
    }

    /// @brief Access current Movies module JSON configuration (`movies.json`).
    [[nodiscard]] const tfm::media::MoviesConfig& moviesConfig() const noexcept {
        return workspace_.moduleConfigs().movies;
    }

    /// @brief Access current TV Shows module JSON configuration (`tvShows.json`).
    [[nodiscard]] const tfm::media::TvShowsConfig& tvShowsConfig() const noexcept {
        return workspace_.moduleConfigs().tvShows;
    }

    /// @brief Access current Music module JSON configuration (`music.json`).
    [[nodiscard]] const tfm::media::MusicConfig& musicConfig() const noexcept {
        return workspace_.moduleConfigs().music;
    }

    /// @brief Update and persist `files.json`.
    void updateFilesConfig(const tfm::media::FilesConfig& cfg);

    /// @brief Update and persist `movies.json`.
    void updateMoviesConfig(const tfm::media::MoviesConfig& cfg);

    /// @brief Update and persist `tvShows.json`.
    void updateTvShowsConfig(const tfm::media::TvShowsConfig& cfg);

    /// @brief Update and persist `music.json`.
    void updateMusicConfig(const tfm::media::MusicConfig& cfg);

    /// @brief Convert module ScrapeSettings into a MetaPolicy for MetaScraper.
    [[nodiscard]] static tfm::scraper::MetaPolicy buildMetaPolicy(
        const tfm::media::ScrapeSettings& settings);

    /// @brief Convert module ScrapeSettings into runtime ScrapeOptions.
    [[nodiscard]] static tfm::scraper::ScrapeOptions buildScrapeOpts(
        const tfm::media::ScrapeSettings& settings);

    /// @brief Populate MediaFilesModel and Details text for the selected Movie row.
    /// @param[in] row Zero-based row in MovieTableModel.
    Q_INVOKABLE void selectMovie(int row);

    /// @brief Populate MediaFilesModel and Details text for the selected TvShow row.
    /// @param[in] row Zero-based row in TvShowTableModel.
    Q_INVOKABLE void selectTvShow(int row);

    /// @brief Populate MediaFilesModel and Details text for the selected Song row.
    /// @param[in] row Zero-based row in MusicTableModel.
    Q_INVOKABLE void selectSong(int row);

    /// @brief Return formatted metadata and media probe details for the current selection.
    [[nodiscard]] QString selectedDetails() const { return selectedDetails_; }

    /// @brief Return structured visual inspector snapshot for the current selection.
    [[nodiscard]] const tfm::media::InspectorViewData& selectedInspector() const noexcept
    {
        return selectedInspector_;
    }

    /// @brief Re-probe technical media info asynchronously for selected Movie rows.
    /// @param[in] rows Zero-based source row indices in MovieTableModel.
    Q_INVOKABLE void reprobeMovies(const QList<int>& rows);

    /// @brief Re-probe technical media info asynchronously for selected Song rows.
    /// @param[in] rows Zero-based source row indices in MusicTableModel.
    Q_INVOKABLE void reprobeSongs(const QList<int>& rows);

    /// @brief Run visual aspect-ratio detection asynchronously for selected Movie rows.
    /// @param[in] rows Zero-based source row indices in MovieTableModel.
    Q_INVOKABLE void detectMovieAspect(const QList<int>& rows);

    /// @brief Extract still/thumb image(s) asynchronously for selected Movie rows.
    /// @param[in] rows Zero-based source row indices in MovieTableModel.
    /// @param[in] count Number of stills per movie (1 = thumb, >1 = fanart1..N).
    /// @param[in] format Output image format (Jpeg or Png).
    Q_INVOKABLE void grabMovieStill(const QList<int>& rows,
                                    std::size_t count = 1U,
                                    tfm::media::StillImageFormat format = tfm::media::StillImageFormat::Jpeg);

    /// @brief Configure the persistence file path for ScanSettings and load if present.
    /// @param[in] path Config file path.
    void setSettingsPath(const QString& path);

    /// @brief Override the catalog persistence directory (sources.db + scans/*.tfmsnap) and reload.
    /// @param[in] dirPath Directory path.
    void setDataDir(const QString& dirPath);

    /// @brief Return the active catalog persistence directory path.
    [[nodiscard]] QString dataDir() const;

    /// @brief Return the active JSON configuration file path (`config.json`).
    [[nodiscard]] QString configPath() const;

    /// @brief Return the active SQLite3 catalog database path (`catalog.sqlite`).
    [[nodiscard]] QString catalogDbPath() const;

    /// @brief Access current in-memory UI layout and filter preset preferences.
    [[nodiscard]] const tfm::media::UiViewPrefs& uiPrefs() const noexcept { return uiPrefs_; }

    /// @brief Return the active UI preferences JSON path (`ui_prefs.json`).
    [[nodiscard]] QString uiPrefsPath() const;

    /// @brief Retrieve a saved TableColumnLayout by canonical key, or nullopt if unset.
    [[nodiscard]] std::optional<tfm::media::TableColumnLayout> tableLayout(const QString& key) const;

    /// @brief Persist a TableColumnLayout into `ui_prefs.json` and notify listeners.
    void saveTableLayout(const tfm::media::TableColumnLayout& layout);

    /// @brief Remove a saved TableColumnLayout so the table reverts to defaults.
    [[nodiscard]] bool resetTableLayout(const QString& key);

    /// @brief Return persisted window geometry, splitter widths, and inspector toggles.
    [[nodiscard]] const tfm::media::WindowLayout& windowLayout() const noexcept {
        return uiPrefs_.window;
    }

    /// @brief Normalize and persist window layout into `ui_prefs.json`.
    void saveWindowLayout(tfm::media::WindowLayout layout);

    /// @brief Return all saved filter preset names in stored order.
    [[nodiscard]] QStringList filterPresetNames() const;

    /// @brief Save or update a named MediaFilterCriteria preset and persist `ui_prefs.json`.
    [[nodiscard]] bool saveFilterPreset(const QString& name,
                                        const tfm::media::MediaFilterCriteria& criteria);

    /// @brief Load a named filter preset into outCriteria via MediaFilter::parseQueryExpr().
    [[nodiscard]] bool loadFilterPreset(const QString& name,
                                        tfm::media::MediaFilterCriteria& outCriteria) const;

    /// @brief Delete a named filter preset and persist `ui_prefs.json`.
    [[nodiscard]] bool deleteFilterPreset(const QString& name);

    /// @brief Collect sorted distinct facet options (genre/tag/cert/studio/set) for Movies.
    [[nodiscard]] tfm::media::MediaFacetOptions movieFacetOptions() const;

    /// @brief Collect sorted distinct facet options (genre/tag/cert/studio) for TV Shows.
    [[nodiscard]] tfm::media::MediaFacetOptions showFacetOptions() const;

    /// @brief Return `(sourceId, label)` pairs for all configured workspace DataSources.
    [[nodiscard]] QVector<QPair<std::uint64_t, QString>> dataSourceChoices() const;

    /// @brief Check whether a Trakt.tv OAuth access token is currently stored.
    [[nodiscard]] bool isTraktAuthorized() const noexcept { return traktTokens_.isValid(); }

    /// @brief Return the active Trakt auth file path (`trakt_auth.json`).
    [[nodiscard]] QString traktAuthPath() const;

    /// @brief Request a Trakt.tv OAuth 2.0 device code via the injected IHttpClient.
    [[nodiscard]] tfm::scraper::TraktAuthStatus requestTraktDeviceCode(
        const QString& clientId,
        const QString& clientSecret,
        tfm::scraper::TraktDeviceCode& outCode,
        QString& outError);

    /// @brief Poll Trakt.tv for device code approval and persist tokens on Ok.
    [[nodiscard]] tfm::scraper::TraktAuthStatus pollTraktDeviceToken(
        const QString& deviceCode,
        QString& outError);

    /// @brief Revoke (if HTTP client present) and clear stored Trakt.tv tokens.
    void disconnectTrakt();

    /// @brief Execute Trakt.tv bi-directional sync against current movies and shows.
    [[nodiscard]] bool runTraktSync(const tfm::scraper::TraktSyncOptions& opts,
                                    tfm::scraper::TraktSyncReport& outReport);

    /// @brief Download and cache `.actors/` headshots for a Movie row.
    /// @return Number of headshots downloaded (0 if none or no HTTP client).
    [[nodiscard]] Q_INVOKABLE int cacheMovieActors(int movieRow, bool overwrite = false);

    /// @brief Download and cache `.actors/` headshots for a TvShow row.
    /// @return Number of headshots downloaded.
    [[nodiscard]] Q_INVOKABLE int cacheShowActors(int showRow, bool overwrite = false);

    /// @brief Inject an optional non-owning IProcessRunner for offline post-process tests.
    void setProcessRunner(tfm::media::IProcessRunner* runner) noexcept { processRunner_ = runner; }

    /// @brief Access saved custom post-processing actions (`post_process.json`).
    [[nodiscard]] const std::vector<tfm::media::PostProcessAction>& postProcessActions() const noexcept {
        return postProcessStore_.actions;
    }

    /// @brief Insert or update a custom post-processing action and persist `post_process.json`.
    [[nodiscard]] bool savePostProcess(const tfm::media::PostProcessAction& action);

    /// @brief Remove a named post-processing action and persist `post_process.json`.
    [[nodiscard]] bool removePostProcess(const QString& name);

    /// @brief Run (or dry-run) a named post-processing action against a catalog row.
    [[nodiscard]] bool runPostProcess(const QString& name,
                                      tfm::media::PostProcessScope scope,
                                      int row,
                                      bool dryRun,
                                      tfm::media::PostProcessResult& outResult);

    /// @brief Configure Kodi JSON-RPC 2.0 connection settings.
    void setKodiConfig(const tfm::scraper::KodiRpcConfig& cfg) { kodiConfig_ = cfg; }

    /// @brief Access current Kodi JSON-RPC 2.0 connection settings.
    [[nodiscard]] const tfm::scraper::KodiRpcConfig& kodiConfig() const noexcept {
        return kodiConfig_;
    }

    /// @brief Ping the configured Kodi JSON-RPC server.
    [[nodiscard]] tfm::scraper::KodiRpcResult kodiPing();

    /// @brief Trigger VideoLibrary.Scan on the configured Kodi server.
    [[nodiscard]] tfm::scraper::KodiRpcResult kodiScanVideo(const QString& directory = {});

    /// @brief Trigger AudioLibrary.Scan on the configured Kodi server.
    [[nodiscard]] tfm::scraper::KodiRpcResult kodiScanAudio(const QString& directory = {});

    /// @brief Trigger VideoLibrary.Clean on the configured Kodi server.
    [[nodiscard]] tfm::scraper::KodiRpcResult kodiCleanVideo();

    /// @brief Trigger AudioLibrary.Clean on the configured Kodi server.
    [[nodiscard]] tfm::scraper::KodiRpcResult kodiCleanAudio();

    /// @brief Configure Jellyfin / Emby / Plex server refresh settings.
    void setServerConfig(const tfm::scraper::MediaServerConfig& cfg) { serverConfig_ = cfg; }

    /// @brief Access current Jellyfin / Emby / Plex server refresh settings.
    [[nodiscard]] const tfm::scraper::MediaServerConfig& serverConfig() const noexcept {
        return serverConfig_;
    }

    /// @brief Trigger a library refresh on the configured Jellyfin, Emby, or Plex server.
    [[nodiscard]] tfm::scraper::ServerRefreshResult refreshMediaServer();

    /// @brief Detect missing episodes for a TV show row using MissingEpisodeDetector.
    [[nodiscard]] tfm::media::MissingEpisodeReport detectMissingEpisodes(
        int showRow,
        const tfm::media::MissingEpisodeOptions& opts = {}) const;

    /// @brief Compare a TV show's current episode ordering against an EpisodeGroup.
    [[nodiscard]] std::vector<tfm::media::EpisodeOrderDiff> compareEpisodeOrder(
        int showRow,
        const tfm::media::EpisodeGroup& group) const;

    /// @brief Remap a TV show's episodes to an EpisodeGroup order (rejects collisions).
    [[nodiscard]] bool applyEpisodeOrder(int showRow,
                                         const tfm::media::EpisodeGroup& group,
                                         bool writeNfo = false);

    /// @brief Fetch remote alternate episode orderings (TMDb/TVDb) via scraperRegistry_.
    [[nodiscard]] bool fetchEpisodeGroups(int showRow,
                                          std::vector<tfm::media::EpisodeGroup>& outGroups,
                                          QString& outError) const;

    /// @brief Rename a movie set across all member movies (case-insensitive match).
    /// @return Number of member movies updated.
    [[nodiscard]] int renameMovieSet(const QString& oldName, const QString& newName);

    /// @brief Remove a movie set by clearing setName on all member movies (never deletes movies).
    /// @return Number of member movies updated.
    [[nodiscard]] int deleteMovieSet(const QString& setName);

    /// @brief Fetch TMDb collection metadata, artwork, and member movies by collection ID.
    /// @param[in] tmdbCollectionId Numeric TMDb collection ID string (e.g. "2344").
    /// @param[out] outResult Populated MovieSetResult on success.
    /// @param[out] outError Human-readable diagnostic when returning false.
    /// @return True on ScraperError::Ok; false otherwise.
    [[nodiscard]] bool fetchMovieSet(const QString& tmdbCollectionId,
                                     tfm::scraper::MovieSetResult& outResult,
                                     QString& outError) const;

    /// @brief Diff current catalog movies against a scraped collection's member list.
    [[nodiscard]] std::vector<tfm::media::Movie> detectMissingSetMovies(
        const std::vector<tfm::media::Movie>& collectionMovies,
        const tfm::media::MissingSetMovieOpts& opts = {}) const;

    /// @brief Toggle Movie::lockData on movieRow without modifying other fields.
    [[nodiscard]] bool setMovieLocked(int movieRow, bool locked);

    /// @brief Start the embedded HTTP REST API server on cfg.host:cfg.port.
    /// @return True if running; false if apiKey is empty or bind fails.
    [[nodiscard]] bool startApiServer(const tfm::media::HttpServerConfig& cfg,
                                      const QString& apiKey);

    /// @brief Stop the embedded HTTP REST API server and join its accept thread.
    void stopApiServer() noexcept;

    /// @brief Check whether the embedded HTTP REST API server is currently running.
    [[nodiscard]] bool isApiServerRunning() const noexcept;

    /// @brief Return the actual bound port (0 when stopped).
    [[nodiscard]] std::uint16_t apiServerPort() const noexcept;

    /// @brief Resolve unique physical device roots across all configured data sources.
    /// @return Deduplicated list of DeviceRootInfo records.
    [[nodiscard]] std::vector<tfm::file::DeviceRootInfo> detectedDevices() const;

    /// @brief Add a new scan root directory to the multi-source registry.
    /// @param[in] rootDir Directory path.
    /// @param[in] kind Library type.
    /// @return True if added (false if empty or duplicate).
    [[nodiscard]] Q_INVOKABLE bool addDataSource(const QString& rootDir,
                                                 tfm::media::DataSourceKind kind);

    /// @brief Remove a configured scan root by table row.
    /// @param[in] row Zero-based row in DataSourceModel.
    /// @return True if removed.
    [[nodiscard]] Q_INVOKABLE bool removeDataSource(int row);

    /// @brief Scan all enabled multi-source directories concurrently with tracked jobs.
    Q_INVOKABLE void scanAllSources();

    /// @brief Cancel a single tracked background job by ID.
    /// @param[in] taskId Monotonic TaskTracker ID.
    [[nodiscard]] Q_INVOKABLE bool cancelTask(std::uint64_t taskId);

    /// @brief Cancel all active and queued background jobs.
    Q_INVOKABLE void cancelAllTasks();

    /// @brief Clear finished jobs from the task popup list.
    Q_INVOKABLE void pruneFinishedTasks();

    /// @brief Scan a directory synchronously or on the background TaskScheduler.
    /// @param[in] rootDir Directory path to scan.
    Q_INVOKABLE void scanDirectory(const QString& rootDir);

    /// @brief Build a dry-run rename preview list for display in RenamePreviewDialog.
    /// @param[in] rootDir Library root directory.
    /// @param[in] tmpl Template string (e.g. "${title} (${year})").
    /// @param[in] title Title token.
    /// @param[in] year Year token.
    /// @return Formatted "old -> new" lines.
    [[nodiscard]] Q_INVOKABLE QStringList previewRename(const QString& rootDir,
                                                        const QString& tmpl,
                                                        const QString& title,
                                                        int year) const;

    /// @brief Execute a folder-to-folder 3-way sync and populate SyncConflictModel.
    /// @param[in] localDir Local library root.
    /// @param[in] remoteDir Remote folder / USB / SMB mount root.
    /// @param[in] variant Sync direction policy.
    /// @param[in] conflictPolicy Conflict resolution policy.
    Q_INVOKABLE void runFolderSync(const QString& localDir,
                                   const QString& remoteDir,
                                   tfm::sync::SyncVariant variant,
                                   tfm::sync::ConflictPolicy conflictPolicy);

    /// @brief Resolve and dismiss a conflict row in SyncConflictModel.
    /// @param[in] row Zero-based conflict row index.
    /// @return True if removed.
    [[nodiscard]] Q_INVOKABLE bool resolveConflict(int row);

    /// @brief Compute a read-only SyncPlan and populate SyncPlanModel for user preview.
    /// @param[in] localDir Local library root.
    /// @param[in] remoteDir Remote folder / USB / SMB mount root.
    /// @param[in] variant Sync direction policy.
    /// @param[in] conflictPolicy Conflict resolution policy.
    /// @return True if comparison succeeded.
    [[nodiscard]] Q_INVOKABLE bool compareFolders(const QString& localDir,
                                                  const QString& remoteDir,
                                                  tfm::sync::SyncVariant variant,
                                                  tfm::sync::ConflictPolicy conflictPolicy);

    /// @brief Execute the overridden effective SyncPlan from SyncPlanModel.
    /// @return True if execution completed without fatal errors.
    [[nodiscard]] Q_INVOKABLE bool applySyncPlan();

    /// @brief Apply a BulkEditPatch to selected MovieTableModel rows.
    /// @param[in] rows Zero-based source row indices in MovieTableModel.
    /// @param[in] patch Bulk metadata patch to apply.
    /// @return Number of movies modified.
    [[nodiscard]] int applyBulkMovieEdit(const QList<int>& rows,
                                         const tfm::media::BulkEditPatch& patch);

    /// @brief Apply a BulkEditPatch to selected TvShowTableModel rows.
    /// @param[in] rows Zero-based source row indices in TvShowTableModel.
    /// @param[in] patch Bulk metadata patch to apply.
    /// @return Number of TV shows modified.
    [[nodiscard]] int applyBulkShowEdit(const QList<int>& rows,
                                        const tfm::media::BulkEditPatch& patch);

    /// @brief Apply a BulkEditPatch to selected MusicTableModel rows.
    /// @param[in] rows Zero-based source row indices in MusicTableModel.
    /// @param[in] patch Bulk metadata patch to apply.
    /// @return Number of songs modified.
    [[nodiscard]] int applyBulkMusicEdit(const QList<int>& rows,
                                         const tfm::media::BulkEditPatch& patch);

    /// @brief Enqueue a tracked background batch NFO rewrite job for selected movies.
    /// @param[in] rootDir Library root directory containing the movies.
    /// @param[in] movieRows Zero-based source row indices in MovieTableModel.
    void enqueueBatchNfoWrite(const QString& rootDir, const QList<int>& movieRows);

    /// @brief Enqueue a tracked background batch rename job for selected movies.
    /// @param[in] rootDir Library root directory containing the movies.
    /// @param[in] movieRows Zero-based source row indices in MovieTableModel.
    /// @param[in] tmpl Renamer template string.
    /// @param[in] applyChanges True to execute renames; false for dry-run validation.
    void enqueueBatchRename(const QString& rootDir,
                            const QList<int>& movieRows,
                            const QString& tmpl,
                            bool applyChanges);

    /// @brief Enqueue a tracked background batch NFO rewrite job for selected TV shows.
    /// @param[in] rootDir Library root directory containing the shows.
    /// @param[in] showRows Zero-based source row indices in TvShowTableModel.
    void enqueueBatchShowNfoWrite(const QString& rootDir, const QList<int>& showRows);

    /// @brief Enqueue a tracked background batch rename job for episodes of selected TV shows.
    /// @param[in] rootDir Library root directory containing the shows.
    /// @param[in] showRows Zero-based source row indices in TvShowTableModel.
    /// @param[in] tmpl Renamer template string (empty uses BatchMediaRunner default).
    /// @param[in] applyChanges True to execute renames; false for dry-run validation.
    void enqueueBatchShowRename(const QString& rootDir,
                                const QList<int>& showRows,
                                const QString& tmpl,
                                bool applyChanges);

    /// @brief Render a bounded preview string of the selected catalog export.
    /// @param[in] kind Catalog kind (Movies, TvShows, Music, Files).
    /// @param[in] format Output format (Csv, Html, Markdown, Json, CustomTemplate).
    /// @param[in] customRowTpl Optional custom `${token}` row template.
    /// @param[in] maxRows Maximum rows included in the preview.
    /// @return Rendered UTF-8 preview text.
    [[nodiscard]] QString previewExport(tfm::media::ExportCatalogKind kind,
                                        tfm::media::ExportFormat format,
                                        const QString& customRowTpl = QString{},
                                        int maxRows = 10) const;

    /// @brief Export the selected catalog atomically to outPath.
    /// @param[in] kind Catalog kind (Movies, TvShows, Music, Files).
    /// @param[in] format Output format.
    /// @param[in] outPath Destination file path.
    /// @param[in] customRowTpl Optional custom `${token}` row template.
    /// @return True on success.
    [[nodiscard]] bool exportCatalog(tfm::media::ExportCatalogKind kind,
                                     tfm::media::ExportFormat format,
                                     const QString& outPath,
                                     const QString& customRowTpl = QString{});

    /// @brief Run an exact byte-by-byte duplicate scan across all configured data sources.
    /// @param[in] strategy Byte-by-byte or hash-accelerated comparison strategy.
    Q_INVOKABLE void startExactDupScan(
        tfm::file::ExactCompareStrategy strategy = tfm::file::ExactCompareStrategy::DirectByteByByte);

    /// @brief Run a perceptual + metadata media duplicate scan across all configured data sources.
    /// @param[in] filter Video/Audio kind filter.
    /// @param[in] backend Preferred media decoder backend (Auto, FFmpeg, GStreamer, BuiltinOnly).
    /// @param[in] minConfidence Minimum match confidence threshold in [0.10, 1.0].
    Q_INVOKABLE void startMediaDupScan(
        tfm::media::MediaDupFilter filter = tfm::media::MediaDupFilter::All,
        tfm::media::MediaDecoderBackend backend = tfm::media::MediaDecoderBackend::Auto,
        float minConfidence = 0.75F);

    /// @brief Delete or move to OS Trash only the user-checked duplicate copies.
    /// @param[in] mode MoveToTrash (default) or Permanent unlink.
    /// @return Number of files successfully removed.
    [[nodiscard]] Q_INVOKABLE int removeSelectedDuplicates(
        tfm::file::DeleteMode mode = tfm::file::DeleteMode::MoveToTrash);

    /// @brief Access the current hierarchical DiskUsageTree built from scanned files.
    [[nodiscard]] const tfm::file::DiskUsageTree& diskUsageTree() const noexcept {
        return diskUsageTree_;
    }

    /// @brief Return the active drill-down root node index in diskUsageTree().
    [[nodiscard]] std::uint32_t diskUsageRoot() const noexcept { return diskUsageRoot_; }

    /// @brief Drill down into a directory node inside diskUsageTree().
    /// @param[in] nodeIdx Target directory node index.
    Q_INVOKABLE void zoomDiskUsage(std::uint32_t nodeIdx);

    /// @brief Ascend one level to the parent directory in diskUsageTree().
    Q_INVOKABLE void zoomDiskUsageUp();

    /// @brief Reset disk-usage drill-down back to root node 0.
    Q_INVOKABLE void resetDiskUsageZoom();

    /// @brief Compute the 16-char OpenSubtitles/VLsub hash for a video file.
    /// @param[in] videoPath Video file path.
    /// @return 16-char lowercase hex hash, or empty QString if file < 64 KiB or unreadable.
    [[nodiscard]] Q_INVOKABLE QString computeSubHash(const QString& videoPath) const;

    /// @brief Save a subtitle payload atomically alongside videoPath (`<stem>.<lang>.srt`).
    /// @param[in] videoPath Target video path.
    /// @param[in] row Selected row index in subtitleModel().
    /// @param[in] payload UTF-8 subtitle payload text.
    /// @param[in] collision Collision handling policy.
    /// @param[in] hiPolicy Optional `.hi` suffix policy.
    /// @return Saved sidecar path on success, or empty QString on failure.
    [[nodiscard]] Q_INVOKABLE QString saveSubSidecar(
        const QString& videoPath,
        int row,
        const QString& payload,
        tfm::scraper::SubtitleCollisionPolicy collision =
            tfm::scraper::SubtitleCollisionPolicy::SkipExisting,
        tfm::scraper::HiSuffixPolicy hiPolicy = tfm::scraper::HiSuffixPolicy::OmitHi);

    /// @brief Run local Whisper ASR on TaskScheduler, streaming live cues and saving .srt.
    /// @param[in] videoPath Target video file path.
    /// @param[in] modelPath Path to GGML Whisper model (.bin).
    /// @param[in] language ISO 639-1 code or "auto".
    /// @param[in] taskMode Transcribe or TranslateToEnglish.
    /// @param[in] backend Preferred ASR backend.
    Q_INVOKABLE void startLiveSubGen(
        const QString& videoPath,
        const QString& modelPath,
        const QString& language = QStringLiteral("auto"),
        tfm::media::AsrTaskMode taskMode = tfm::media::AsrTaskMode::Transcribe,
        tfm::media::AsrBackend backend = tfm::media::AsrBackend::Auto);

signals:
    /// @brief Emitted on the GUI thread when a directory scan finishes.
    void scanCompleted(int itemCount);

    /// @brief Emitted on the GUI thread when a background still-frame grab finishes.
    void stillGrabCompleted(int grabbedCount);

    /// @brief Emitted on the GUI thread when a sync cycle completes.
    void syncCompleted(int pushed, int pulled, int conflicts);

    /// @brief Emitted when SyncPlanModel is populated by compareFolders().
    void syncPlanUpdated(int rowCount, qint64 localBytes, qint64 remoteBytes);

    /// @brief Emitted after a bulk metadata edit completes.
    void bulkEditCompleted(int modifiedCount);

    /// @brief Emitted on status updates for the status bar.
    void statusChanged(const QString& message);

    /// @brief Emitted on the GUI thread whenever tracked background jobs change.
    void tasksChanged(int remainingCount, int aggregatePercent, const QString& headline);

    /// @brief Emitted on the GUI thread whenever ScanSettings are updated.
    void scanSettingsChanged();

    /// @brief Emitted on the GUI thread when duplicate results are refreshed or pruned.
    void duplicatesUpdated(int groupCount, qint64 reclaimableBytes);

    /// @brief Emitted on the GUI thread when diskUsageTree() or its zoom root changes.
    void diskUsageUpdated();

    /// @brief Emitted on the GUI thread as each live ASR SubtitleCue is recognized.
    void liveCueReady(qint64 startMs, qint64 endMs, const QString& text);

    /// @brief Emitted when formatted Inspector details change for the selected Movie/Show/Song.
    void selectedDetailsChanged(const QString& details);

    /// @brief Emitted when structured visual Inspector data changes for the selection.
    void selectedInspectorChanged();

    /// @brief Emitted on the GUI thread when the OS folder watcher triggers an auto-scan batch.
    void autoScanTriggered(const QString& rootPath, int changedCount);

    /// @brief Emitted on the GUI thread when an interactive scrape search finishes.
    void scrapeSearchCompleted(int candidateCount, const QString& errorMessage);

    /// @brief Emitted on the GUI thread when a ScraperDoctor health check finishes.
    void scraperDoctorCompleted(int count, int unhealthyCount);

    /// @brief Emitted on the GUI thread when a candidate poster thumbnail is cached.
    void scrapePosterReady(const QString& posterUrl);

    /// @brief Emitted after scraped fields are merged into a Movie, TvShow, or Song.
    void scrapeApplied(int fieldsUpdated);

    /// @brief Emitted when table column layouts or saved filter presets change.
    void uiPrefsChanged();

    /// @brief Emitted when Trakt.tv authorization state changes.
    void traktAuthChanged(bool authorized);

    /// @brief Emitted after a Trakt.tv sync finishes.
    void traktSyncCompleted(const QString& summary);

    /// @brief Emitted when startup catalog load detects an unrecovered rename_journal.json.
    void pendingJournalDetected(const QString& journalPath);

    /// @brief Emitted whenever pending rename journal presence changes.
    void pendingJournalChanged(bool pending);

    /// @brief Emitted after a single Movie, TvShow, or Episode is edited and saved.
    void entityUpdated();

    /// @brief Emitted when a redacted HTTP diagnostic line is recorded.
    void httpLogRecorded(const QString& line);

private:
    void refreshTaskModel();
    void onWorkspaceEvents();
    void applyDrainResult(const tfm::media::WorkspaceDrainResult& res, bool emitScan);
    void syncModelsFromWorkspace();
    void loadUiPrefs();
    void persistUiPrefs();
    void loadTraktAuth();
    void persistTraktAuth();
    void loadPostProcess();
    void persistPostProcess();
    void runPostProcessHooks(tfm::media::PostProcessTrigger trigger,
                             tfm::media::PostProcessScope scope,
                             int row);

    tfm::file::IFileSystem& fs_;
    tfm::file::ScanSettings scanSettings_{};
    tfm::media::MediaScanSettings mediaScanSettings_{};
    tfm::sync::SyncFilterSet syncFilter_{};
    std::string settingsPath_{};
    std::string mediaSettingsPath_{};
    tfm::file::TaskScheduler scheduler_{2U, 32U};
    tfm::file::TaskTracker taskTracker_{};
    tfm::media::LibraryWorkspace workspace_;
    QString selectedDetails_{};
    tfm::media::InspectorViewData selectedInspector_{};
    int selectedKind_{0};
    int selectedRow_{-1};
    FileTableModel fileModel_{this};
    MovieTableModel movieModel_{this};
    TvShowTableModel tvShowModel_{this};
    MediaFilesModel mediaFilesModel_{this};
    MusicTableModel musicModel_{this};
    SyncConflictModel conflictModel_{this};
    DataSourceModel dataSourceModel_{this};
    TaskListModel taskListModel_{this};
    DuplicateTreeModel duplicateModel_{this};
    std::unique_ptr<tfm::media::IApiJobSink> apiSink_{};
    std::unique_ptr<tfm::media::HttpApiRouter> apiRouter_{};
    std::unique_ptr<tfm::media::HttpApiServer> apiServer_{};
    SubtitleTableModel subtitleModel_{this};
    tfm::file::DiskUsageTree diskUsageTree_{};
    std::uint32_t diskUsageRoot_{0U};
    ArtworkCache artworkCache_{128U};
    ArtworkChooserModel artworkModel_{&artworkCache_, this};
    ScrapeCandidateModel scrapeCandidateModel_{&artworkCache_, this};
    TrailerTableModel trailerModel_{this};
    tfm::scraper::ScraperRegistry* scraperRegistry_{nullptr};
    tfm::scraper::IHttpClient* httpClient_{nullptr};
    std::vector<tfm::scraper::ProviderDiag> lastDoctorResults_{};
    tfm::scraper::MatchPinStore matchPinStore_{};
    std::string matchPinsPath_{};
    tfm::scraper::BatchRetryQueue retryQueue_{};
    std::string retryQueuePath_{};
    tfm::scraper::ResponseCache responseCache_{};
    std::shared_ptr<tfm::scraper::SqliteResponseCacheStore> httpCacheStore_{};
    QStringList httpLogLines_{};
    std::uint64_t syncBandwidthBps_{0U};
    bool syncEnableResume_{true};
    bool syncEnableLockfiles_{true};
    bool syncEnableFreeSpace_{true};
    SyncPlanModel syncPlanModel_{this};
    std::string pendingSyncLocal_{};
    std::string pendingSyncRemote_{};
    tfm::sync::SyncVariant pendingSyncVariant_{tfm::sync::SyncVariant::TwoWay};
    tfm::sync::ConflictPolicy pendingSyncConflict_{tfm::sync::ConflictPolicy::ManualQueue};
    bool hasPendingSyncPlan_{false};
    std::uint32_t autoWatchDebounceMs_{3000U};
    tfm::file::OsFileWatcher osWatcher_{};
    tfm::file::FolderWatchService watchService_{osWatcher_};
    tfm::media::UiViewPrefs uiPrefs_{};
    tfm::scraper::TraktCredentials traktCreds_{};
    tfm::scraper::TraktTokenSet traktTokens_{};
    tfm::media::PostProcessStore postProcessStore_{};
    tfm::scraper::KodiRpcConfig kodiConfig_{};
    tfm::scraper::MediaServerConfig serverConfig_{};
    tfm::media::SystemProcessRunner defaultProcessRunner_{};
    tfm::media::IProcessRunner* processRunner_{nullptr};
};

} // namespace tfm::qt
