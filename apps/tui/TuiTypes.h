/// @file TuiTypes.h
/// @brief View tabs, modal kinds, and display item models for tfm-tui.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include "MediaEntities.h"
#include "MetadataMerge.h"
#include "ScanSettings.h"
#include "UtfSymbols.h"

namespace tfm::tui {

/// @enum TuiTab
/// @brief Top-level navigation tabs in tfm-tui.
enum class TuiTab : std::uint8_t { Files = 0U, Movies, TvShows, Music, Sync, Tasks, Duplicates, Storage };

/// @enum TuiModalKind
/// @brief Active interactive modal overlay in tfm-tui.
enum class TuiModalKind : std::uint8_t {
    None = 0U,
    FilterInput,
    RenamePreview,
    ScrapePicker,
    ConflictResolver,
    ScanSettings,
    SubtitlePicker,
    ArtworkPicker,
    DataSources,
    AddSource
};

/// @enum TuiPendingAction
/// @brief Side-effecting action requested by TuiController for TuiApp to run.
enum class TuiPendingAction : std::uint8_t {
    None = 0U,
    DetectAspect,
    GrabStill,
    AddSource,
    RemoveSource,
    ToggleSource,
    ScanAllSources,
    ScanExactDups,
    DrillDownStorage,
    DrillUpStorage,
    CancelTasks,
    ScrapeSearch,
    ScrapeFetch,
    ScrapeApply
};

/// @enum TuiScrapeStage
/// @brief Active step within the 3-stage interactive ScrapePicker modal.
enum class TuiScrapeStage : std::uint8_t {
    Search = 0U,
    Candidates,
    Fields
};

/// @struct TuiItem
/// @brief Display row for the left list pane and right inspector pane.
struct TuiItem final {
    std::string label { };
    std::string detail { };
    TuiTab tab { TuiTab::Files };
    std::string badges { };
    std::vector<std::string> techLines { };
    std::string filePath { };
    std::uint64_t durationMs { 0U };
};

/// @struct TuiState
/// @brief Complete mutable UI state for the split-pane TUI state machine.
struct TuiState final {
    TuiTab activeTab { TuiTab::Files };
    TuiModalKind modal { TuiModalKind::None };
    std::vector<TuiItem> items { };
    std::vector<std::string> modalLines { };
    std::vector<std::string> sourceLines { };
    std::string filterText { };
    std::string inputPath { };
    tfm::media::DataSourceKind inputKind { tfm::media::DataSourceKind::GenericFiles };
    std::string statusText { "Ready" };
    std::string syncStatus { "Idle" };
    std::string dupSummary { };
    std::string storageSummary { };
    std::size_t selectedIdx { 0U };
    std::size_t modalIdx { 0U };
    std::size_t actionIndex { 0U };
    std::size_t activeTaskCount { 0U };
    int activeTaskPercent { -1 };
    std::string activeTaskLabel { };
    std::size_t spinnerTick { 0U };
    TuiGlyphMode glyphMode { TuiGlyphMode::Ascii };
    tfm::file::ScanSettings scanSettings { };
    TuiScrapeStage scrapeStage { TuiScrapeStage::Search };
    std::string scrapeQuery { };
    std::string scrapeProvider { "all" };
    std::vector<std::string> scrapeProviders { "all" };
    std::size_t scrapeProviderIdx { 0U };
    tfm::scraper::OverwriteMode scrapeOverwriteMode { tfm::scraper::OverwriteMode::OverwriteAll };
    std::vector<std::string> scrapeFieldKeys { };
    std::vector<std::uint8_t> scrapeFieldChecked { };
    std::size_t scrapeTargetRow { 0U };
    TuiPendingAction pendingAction { TuiPendingAction::None };
    bool quitRequested { false };
};

} // namespace tfm::tui
