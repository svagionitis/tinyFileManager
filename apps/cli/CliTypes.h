/// @file CliTypes.h
/// @brief Exit codes, command enums, and parsed request structs for tfm-cli.
#pragma once

#include <cstdint>

#include <string>
#include <vector>

#include "AspectRatioDetector.h"
#include "BulkMetadataEditor.h"
#include "CatalogExporter.h"
#include "ExactDuplicateFinder.h"
#include "IMediaDecoder.h"
#include "ISubtitleGenerator.h"
#include "MediaServerRefresh.h"
#include "MediaDuplicateFinder.h"
#include "MediaFilter.h"
#include "MediaValueObjects.h"
#include "MetadataMerge.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"
#include "PostProcessRunner.h"
#include "RenameJournal.h"
#include "ScanSettings.h"
#include "ScraperTypes.h"
#include "StillFrameGrabber.h"
#include "SyncFilter.h"
#include "SyncTypes.h"
#include "TraktAuth.h"
#include "TraktSyncClient.h"
#include "TreemapLayout.h"

namespace tfm::cli {

/// @enum CliExitCode
/// @brief Deterministic process exit codes for tfm-cli automation.
enum class CliExitCode : std::uint8_t {
    Ok = 0U, ///< Command succeeded.
    RuntimeError = 1U, ///< Filesystem, parse, network, or sync I/O failure.
    UsageError = 2U, ///< Invalid arguments, unknown flags, or missing values.
    SyncConflict = 3U ///< Sync completed with unresolved manual conflicts.
};

/// @enum CliCommandKind
/// @brief Top-level subcommand selected on the command line.
enum class CliCommandKind : std::uint8_t {
    Help = 0U,
    Version,
    Init,
    Scan,
    Nfo,
    Rename,
    Scrape,
    Sync,
    Dup,
    Usage,
    Subs,
    Doctor,
    Probe,
    Artwork,
    Trailer,
    Filter,
    Batch,
    Export,
    Aspect,
    Still,
    Sources,
    Watch,
    Trakt,
    PostProcess,
    Kodi,
    Server,
    Sets,
    Serve,
    Scraper
};

/// @enum KodiCliAction
/// @brief Sub-action for `tfm-cli kodi`.
enum class KodiCliAction : std::uint8_t {
    Ping = 0U,
    ScanVideo,
    ScanAudio,
    CleanVideo,
    CleanAudio
};

/// @enum PostProcessCliAction
/// @brief Sub-action for `tfm-cli postprocess`.
enum class PostProcessCliAction : std::uint8_t { List = 0U, Run };

/// @enum TraktAction
/// @brief Sub-action for `tfm-cli trakt`.
enum class TraktAction : std::uint8_t { Status = 0U, Auth, Logout, Sync };

/// @enum SourcesAction
/// @brief Sub-action for `tfm-cli sources`.
enum class SourcesAction : std::uint8_t { List = 0U, Add, Remove, Toggle, Scan };

/// @enum ArtworkAction
/// @brief Sub-action for `tfm-cli artwork` and `tfm-cli trailer`.
enum class ArtworkAction : std::uint8_t { Search = 0U, Save, Actors };

/// @enum SubsAction
/// @brief Sub-action for `tfm-cli subs`.
enum class SubsAction : std::uint8_t { Hash = 0U, Search, Download, Generate };

/// @enum DupMode
/// @brief Sub-mode for `tfm-cli dup`.
enum class DupMode : std::uint8_t { ExactFiles = 0U, PerceptualMedia };

/// @enum LibraryKind
/// @brief Library type stored in .tfm/config.json.
enum class LibraryKind : std::uint8_t { Files = 0U, Movies, TvShows, Music };

/// @enum NfoAction
/// @brief Sub-action for `tfm-cli nfo`.
enum class NfoAction : std::uint8_t { Validate = 0U, Read, Convert };

/// @enum NfoTargetKind
/// @brief Media entity type for `tfm-cli nfo`.
enum class NfoTargetKind : std::uint8_t { Movie = 0U, TvShow, Episode, Artist, Album };

/// @struct CliRequest
/// @brief Validated command-line arguments produced by CliParser.
struct CliRequest final {
    CliCommandKind command { CliCommandKind::Help };
    LibraryKind libraryKind { LibraryKind::Files };
    NfoAction nfoAction { NfoAction::Validate };
    NfoTargetKind nfoKind { NfoTargetKind::Movie };
    tfm::sync::SyncChannelKind transport { tfm::sync::SyncChannelKind::LocalFolder };
    tfm::sync::SyncVariant syncVariant { tfm::sync::SyncVariant::TwoWay };
    tfm::sync::ConflictPolicy conflictPolicy { tfm::sync::ConflictPolicy::ManualQueue };
    tfm::sync::DeletionPolicy deletionPolicy { tfm::sync::DeletionPolicy::Versioning };

    std::string targetDir { };
    std::vector<std::string> scanDirs { };
    tfm::file::ScanSettings scanSettings { };
    std::string filePath { };
    std::string remoteTarget { };
    std::string templateStr { };
    std::string title { };
    std::string provider { "meta" };
    std::string nodeId { "tfm-cli" };
    std::string libraryId { "default" };
    std::uint16_t year { 0U };
    bool jsonOutput { false };
    bool computeHash { false };
    bool probeMedia { false };
    bool groupMedia { false };
    bool applyChanges { false };

    // Deduplication options (`tfm-cli dup files|media`).
    DupMode dupMode { DupMode::ExactFiles };
    tfm::file::ExactCompareStrategy dupVerify { tfm::file::ExactCompareStrategy::DirectByteByByte };
    tfm::file::EmptyFilePolicy dupEmptyPolicy { tfm::file::EmptyFilePolicy::SkipEmpty };
    tfm::file::HardlinkPolicy dupHardlinkPolicy { tfm::file::HardlinkPolicy::SkipSameInode };
    std::uint64_t dupMinBytes { 1U };
    tfm::media::MediaDupFilter dupMediaFilter { tfm::media::MediaDupFilter::All };
    tfm::media::MediaDecoderBackend dupDecoder { tfm::media::MediaDecoderBackend::Auto };
    float dupThreshold { 0.75F };
    std::string ffmpegPath { };
    std::string gstLaunchPath { };

    // Disk-usage treemap options (`tfm-cli usage`).
    tfm::file::LayoutAlgorithm usageAlgo { tfm::file::LayoutAlgorithm::Squarified };
    std::uint16_t usageDepth { 4U };
    std::uint32_t usageTop { 20U };

    // Subtitle downloader options (`tfm-cli subs hash|search|download`).
    SubsAction subsAction { SubsAction::Hash };
    tfm::scraper::SubtitleSearchMode subsMode { tfm::scraper::SubtitleSearchMode::HashThenName };
    tfm::scraper::HearingImpairedPolicy subsHiPolicy { tfm::scraper::HearingImpairedPolicy::Include };
    std::string subsLang { "en" };
    std::string subsEncoding { "auto" };
    std::uint16_t subsSeason { 0U };
    std::uint16_t subsEpisode { 0U };
    std::string subsApiKey { };
    bool subsOverwrite { false };
    bool subsHiSuffix { false };

    // Local Whisper ASR options (`tfm-cli subs generate`).
    std::string asrModelPath { };
    std::string asrWhisperBin { };
    tfm::media::AsrBackend asrBackend { tfm::media::AsrBackend::Auto };
    tfm::media::AsrTaskMode asrTaskMode { tfm::media::AsrTaskMode::Transcribe };
    std::uint32_t asrChunkSec { 0U };

    // Artwork & Trailer Chooser options (`tfm-cli artwork|trailer`).
    ArtworkAction artworkAction { ArtworkAction::Search };
    tfm::media::ArtworkKind artworkKind { tfm::media::ArtworkKind::Poster };
    std::string artworkUrl { };
    std::string artworkStem { };
    tfm::scraper::TrailerSaveMode trailerMode { tfm::scraper::TrailerSaveMode::StrmLink };
    std::string ytDlpPath { };

    // Faceted filtering options (`tfm-cli filter`).
    tfm::media::MediaFilterCriteria filterCriteria { };

    // Sync filter & streaming options (`tfm-cli sync once`).
    tfm::sync::SyncFilterSet syncFilter { };
    std::uint64_t syncBandwidthBps { 0U };
    std::size_t syncChunkBytes { 256U * 1024U };
    bool syncEnableResume { true };
    bool syncEnableLockfiles { true };
    std::int64_t syncLockStaleMs { 1800000 };
    bool syncEnableFreeSpace { true };
    std::uint64_t syncSpaceMarginBytes { 0U };

    // Bulk metadata editor & batch actions (`tfm-cli batch`).
    tfm::media::BulkEditPatch batchPatch { };
    bool batchWriteNfo { false };
    tfm::media::NfoDialect nfoDialect { tfm::media::NfoDialect::Kodi };
    tfm::media::NfoNamingPolicy nfoNamingPolicy { };
    bool nfoLockData { false };

    // Catalog export options (`tfm-cli export`).
    tfm::media::ExportFormat exportFormat { tfm::media::ExportFormat::Csv };
    std::string exportOutPath { };

    // Visual aspect-ratio detection options (`tfm-cli aspect`).
    tfm::media::AspectDetectBackend aspectBackend { tfm::media::AspectDetectBackend::Auto };
    tfm::media::AspectDetectMode aspectMode { tfm::media::AspectDetectMode::Balanced };
    std::uint8_t aspectLumaLimit { 24U };

    // Still / thumb frame-grabber options (`tfm-cli still`).
    tfm::media::StillGrabBackend stillBackend { tfm::media::StillGrabBackend::Auto };
    tfm::media::StillImageFormat stillFormat { tfm::media::StillImageFormat::Jpeg };
    std::uint64_t stillAtMs { 0U };
    bool stillHasAtMs { false };
    std::size_t stillCount { 1U };
    std::uint32_t stillMaxWidth { 1280U };
    std::uint32_t stillMaxHeight { 720U };
    std::uint8_t stillQuality { 90U };

    // Multi-source workspace options (`tfm-cli sources`).
    SourcesAction sourcesAction { SourcesAction::List };

    // Power-cut recovery options (`tfm-cli doctor`).
    bool doctorRecover { false };
    tfm::file::JournalRecoveryMode doctorRecoverMode { tfm::file::JournalRecoveryMode::Rollback };
    bool doctorCleanTemp { false };
    std::string dataDir { };
    std::size_t sourceIndex { 0U };

    // OS folder watcher options (`tfm-cli watch`).
    std::uint32_t watchDebounceMs { 3000U };
    std::uint32_t watchMaxEvents { 0U };
    std::uint32_t watchTimeoutMs { 0U };

    // Selective scrape merge options (`tfm-cli scrape --fields --fill-empty`).
    tfm::scraper::ScrapeFieldMask scrapeMask { tfm::scraper::ScrapeFieldMask::all() };
    tfm::scraper::OverwriteMode scrapeOverwriteMode { tfm::scraper::OverwriteMode::OverwriteAll };

    // Trakt.tv bi-directional sync options (`tfm-cli trakt`).
    TraktAction traktAction { TraktAction::Status };
    std::string traktClientId { };
    std::string traktClientSecret { };
    std::string traktDeviceCode { };
    tfm::scraper::TraktSyncOptions traktOpts { };

    // Custom post-processing options (`tfm-cli postprocess`).
    PostProcessCliAction postProcessAction { PostProcessCliAction::List };
    std::string postProcessName { };

    // Renamer presets & empty-dir cleanup (`tfm-cli rename`).
    std::string renamePresetName { };
    bool cleanEmptyDirs { false };

    // Kodi JSON-RPC options (`tfm-cli kodi`).
    KodiCliAction kodiAction { KodiCliAction::Ping };
    std::string kodiUrl { };
    std::string kodiUser { };
    std::string kodiPass { };
    std::string kodiDir { };

    // Media server refresh options (`tfm-cli server`).
    tfm::scraper::MediaServerKind serverKind { tfm::scraper::MediaServerKind::Jellyfin };
    std::string serverUrl { };
    std::string serverApiKey { };
    std::string serverSectionId { };

    // Movie sets options (`tfm-cli sets`).
    std::string setAction { };
    std::string setName { };

    // Built-in HTTP REST API options (`tfm-cli serve`).
    std::string apiHost { "127.0.0.1" };
    std::uint16_t apiPort { 7878U };
    std::string apiKey { };

    // Scraper configuration & pin options (`tfm-cli scraper list|show|set|reset|doctor|pin|unpin|reject|pins`).
    std::string scraperAction { };
    std::string scraperProviderId { };
    std::string scraperKey { };
    std::string scraperValue { };
    std::string scraperMediaKind { };
    std::string scraperTitle { };
    std::string scraperExternalId { };
    std::uint16_t scraperYear { 0U };
    std::uint32_t artworkMinWidth { 0U };
    std::uint32_t artworkMinHeight { 0U };
    bool artworkPreferTextless { true };
};

/// @struct CliParseResult
/// @brief Output of CliParser::parse().
struct CliParseResult final {
    CliExitCode code { CliExitCode::Ok };
    CliRequest request { };
    std::string errorMessage { };
};

} // namespace tfm::cli
