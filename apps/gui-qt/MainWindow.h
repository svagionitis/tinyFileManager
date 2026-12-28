/// @file MainWindow.h
/// @brief Tier 3 Qt6 MainWindow communicating strictly through FileManagerController.
#pragma once

#include <cstdint>

#include <memory>

#include <QComboBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableView>
#include <QTreeView>
#include <QWidget>

class QAbstractItemModel;
class QCloseEvent;
class QTimer;
class QToolBar;
class QToolButton;

#include "DataSourcesDialog.h"
#include "FacetFilterBar.h"
#include "FileManagerController.h"
#include "MediaFilterProxyModel.h"
#include "ScanSettingsDialog.h"
#include "ScraperSettingsDialog.h"
#include "StorageMapWidget.h"
#include "SyncComparisonWidget.h"
#include "TaskPopupDialog.h"
#include "TaskProgressBarWidget.h"
#include "TrafficInspectorWidget.h"
#include "MovieSetTreeModel.h"
#include "TvShowTreeModel.h"
#include "VisualInspectorWidget.h"

namespace tfm::gui {

/// @enum WorkspacePage
/// @brief Canonical indices for MainWindow::navRail_ and centerStack_.
enum class WorkspacePage : int {
    Files = 0,
    Movies = 1,
    TvShows = 2,
    Music = 3,
    Sync = 4,
    Duplicates = 5,
    StorageMap = 6
};

/// @brief Convert a WorkspacePage enum value to its integer stack index.
[[nodiscard]] constexpr int pageIndex(WorkspacePage page) noexcept {
    return static_cast<int>(page);
}

/// @class MainWindow
/// @brief tinyMediaManager-inspired 3-pane desktop workspace (Rail, Table, Inspector).
class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    /// @brief Construct MainWindow bound to a Tier 2 FileManagerController.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] parent Optional parent widget.
    explicit MainWindow(tfm::qt::FileManagerController& controller, QWidget* parent = nullptr);

    /// @brief Switch the active workspace page by index (0=Files, 1=Movies, 2=Music, 3=Sync).
    /// @param[in] index Navigation rail row index.
    void selectPage(int index);

    /// @brief Return currently active workspace page index.
    /// @return Active QStackedWidget index.
    [[nodiscard]] int currentPage() const noexcept;

    /// @brief Apply a live filter string to the center table proxy models (cancels pending debounce).
    /// @param[in] text Substring filter.
    void setFilterText(const QString& text);

    /// @brief Check whether a debounced filter text update is currently pending.
    [[nodiscard]] bool hasPendingFilter() const noexcept;

    /// @brief Load and apply the embedded ThemeDark.qss stylesheet.
    /// @return True if resource loaded and applied.
    [[nodiscard]] bool applyDarkTheme();

    /// @brief Re-apply translated UI strings on live QEvent::LanguageChange events.
    void retranslateUi();

    /// @brief Access the embedded TrafficInspectorWidget.
    [[nodiscard]] TrafficInspectorWidget* trafficInspector() noexcept { return trafficInspector_; }

    /// @brief Access the embedded VisualInspectorWidget.
    [[nodiscard]] VisualInspectorWidget* visualInspector() noexcept { return visualInspector_; }

    /// @brief Access the clickable bottom TaskProgressBarWidget.
    [[nodiscard]] TaskProgressBarWidget* taskProgressBar() noexcept { return taskBar_; }

    /// @brief Toggle the anchored TaskPopupDialog above the bottom progress bar.
    void toggleTaskPopup();

    /// @brief Access the StorageMapWidget (Treemap / Sunburst / Icicle visualizer).
    [[nodiscard]] StorageMapWidget* storageMap() noexcept { return storageMap_; }

    /// @brief Open the multi-source DataSourcesDialog.
    void openDataSourcesDialog();

    /// @brief Open the client-side ScanSettingsDialog.
    void openScanSettingsDialog();

    /// @brief Open the dynamic per-provider ScraperSettingsDialog.
    void openScraperSettingsDialog();

    /// @brief Open the modal ArtworkChooserDialog for previewing & saving artwork/trailers.
    void openArtworkDialog();

    /// @brief Open the modal ScrapeMatchDialog for the currently selected Movie, TV Show, or Song.
    void openScrapeMatchDialog();

    /// @brief Open the modal SubtitleSearchDialog for the currently selected Movie.
    void openSubtitleDialog();

    /// @brief Open the modal RenamePreviewDialog for the currently selected Movie.
    void openRenameDialog();

    /// @brief Open the modal NfoToolsDialog for the currently selected Movie.
    void openNfoToolsDialog();

    /// @brief Open the modal DiagnosticsDialog (`doctor`) checking external tools.
    void openDiagnosticsDialog();

    /// @brief Open the modal TraktSyncDialog for Trakt.tv OAuth and bi-directional sync.
    void openTraktSyncDialog();

    /// @brief Open the modal PostProcessDialog for managing and running post-processing scripts.
    void openPostProcessDialog();

    /// @brief Open a compact dialog for Kodi JSON-RPC ping, scan, and clean actions.
    void openKodiDialog();

    /// @brief Open a compact dialog to trigger Jellyfin, Emby, or Plex library refreshes.
    void openServerDialog();

    /// @brief Open a compact dialog displaying missing episodes with Specials/Unaired toggles.
    void openMissingEpisodesDialog();

    /// @brief Open a side-by-side Episode Order Compare dialog (Aired/DVD/Absolute/Streaming/Digital).
    void openEpisodeOrderDialog();

    /// @brief Open the modal SyncFilterDialog for configuring sync include/exclude/size/age rules.
    void openSyncFilterDialog();

    /// @brief Open the modal BulkEditDialog for the currently selected Movies, TV Shows, or Songs.
    void openBulkEditDialog();

    /// @brief Open the 7-tab Single-Entity Metadata Editor for the selected Movie or TV Show.
    void openEntityEditDialog();

    /// @brief Open the modal CatalogExportDialog pre-selected to the active catalog page.
    void openExportDialog();

    /// @brief Re-probe technical media info for currently selected Movies or Songs.
    void reprobeSelected();

    /// @brief Run visual aspect-ratio detection for currently selected Movies.
    void detectSelectedAspect();

    /// @brief Grab thumbnail still(s) for currently selected Movies.
    void grabSelectedStill();

    /// @brief Download and cache local `.actors/` headshots for selected Movie or TV Show.
    void cacheSelectedActors();

    /// @brief Access the FacetFilterBar widget for Movies/TV Shows faceted filtering.
    [[nodiscard]] FacetFilterBar* facetFilterBar() noexcept { return facetBar_; }

    /// @brief Access the inline pending-rename recovery banner widget.
    [[nodiscard]] QFrame* recoveryBanner() noexcept { return recoveryBanner_; }

    /// @brief Access the Pre-Sync Comparison Grid widget on the Sync page.
    [[nodiscard]] SyncComparisonWidget* syncComparison() noexcept { return syncComparison_; }

    /// @brief Lookup a catalog QTableView by canonical key ("files", "movies", "tvshows", "music").
    [[nodiscard]] QTableView* tableViewForKey(const QString& key) const noexcept;

    /// @brief Build the context-aware row QMenu for the given catalog page (0..3).
    [[nodiscard]] std::unique_ptr<QMenu> buildRowContextMenu(int page);

    /// @brief Build the header column show/hide/reset QMenu for a catalog table.
    [[nodiscard]] std::unique_ptr<QMenu> buildHeaderMenu(QTableView* view, const QString& tableKey);

    /// @brief Apply persisted TableColumnLayout from FileManagerController onto view.
    void applyTableLayout(QTableView* view, const QString& tableKey);

    /// @brief Capture view's current column order, visibility, widths, and sort into controller.
    void captureTableLayout(QTableView* view, const QString& tableKey);

    /// @brief Restore default column visibility and order for view and clear saved layout.
    void resetTableColumns(QTableView* view, const QString& tableKey);

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void setupUi();
    void buildMoviesPage();
    void buildTvShowsPage();
    void buildDuplicatesPage();
    void buildInspectorPane();
    void setupToolbar();
    void setupShortcuts();
    void restoreWindowLayout();
    void captureWindowLayout();
    void setInspectorVisible(bool visible);
    struct EmptyStateSlot final {
        QStackedWidget* stack{nullptr};
        QLabel* label{nullptr};
        QPushButton* button{nullptr};
        QAbstractItemModel* source{nullptr};
        QAbstractItemModel* proxy{nullptr};
        bool hasFacets{false};
    };
    void setupEmptyState(EmptyStateSlot& slot,
                         QTableView* view,
                         QAbstractItemModel* source,
                         QAbstractItemModel* proxy,
                         const QString& prefix,
                         bool hasFacets,
                         QWidget* parent);
    void updateEmptyState(EmptyStateSlot& slot);
    void updateFilterChrome(int page);
    void applyFacetFilter();
    void setupTableMenus(QTableView* view, const QString& tableKey, int page);
    void applyAllTableLayouts();
    void syncFilterPresets();
    void syncFacetOptions();
    void updateRecoveryBanner(bool pending);
    [[nodiscard]] int currentShowRow() const noexcept;

    bool applyingLayout_{false};
    std::uint16_t lastInspectorWidth_{tfm::media::WindowLayout::kDefaultInspectorWidth};
    tfm::qt::FileManagerController& controller_;
    QSortFilterProxyModel fileProxy_{this};
    tfm::qt::MediaFilterProxyModel movieProxy_{this};
    tfm::qt::MediaFilterProxyModel tvShowProxy_{this};
    QSortFilterProxyModel musicProxy_{this};

    QFrame* recoveryBanner_{nullptr};
    QLabel* recoveryLabel_{nullptr};
    QSplitter* mainSplitter_{nullptr};
    QListWidget* navRail_{nullptr};
    QLineEdit* filterEdit_{nullptr};
    QTimer* filterDebounceTimer_{nullptr};
    FacetFilterBar* facetBar_{nullptr};
    QStackedWidget* centerStack_{nullptr};
    EmptyStateSlot fileSlot_{};
    EmptyStateSlot movieSlot_{};
    EmptyStateSlot tvSlot_{};
    EmptyStateSlot musicSlot_{};
    QTableView* fileView_{nullptr};
    QTableView* movieView_{nullptr};
    QTreeView* movieSetTreeView_{nullptr};
    tfm::qt::MovieSetTreeModel movieSetTreeModel_{this};
    QTableView* tvShowView_{nullptr};
    QTreeView* tvShowTreeView_{nullptr};
    tfm::qt::TvShowTreeModel tvShowTreeModel_{this};
    QTableView* musicView_{nullptr};
    SyncComparisonWidget* syncComparison_{nullptr};
    QTableView* conflictView_{nullptr};
    QComboBox* dupModeCombo_{nullptr};
    QComboBox* dupDecoderCombo_{nullptr};
    QTreeView* duplicateView_{nullptr};
    StorageMapWidget* storageMap_{nullptr};
    QTabWidget* inspectorTabs_{nullptr};
    QTableView* mediaFilesView_{nullptr};
    QPlainTextEdit* detailsText_{nullptr};
    VisualInspectorWidget* visualInspector_{nullptr};
    QPlainTextEdit* nfoPreview_{nullptr};
    TrafficInspectorWidget* trafficInspector_{nullptr};
    QToolBar* mainToolBar_{nullptr};
    QMenu* mediaMenu_{nullptr};
    QMenu* toolsMenu_{nullptr};
    QMenu* syncMenu_{nullptr};
    QToolButton* mediaMenuBtn_{nullptr};
    QToolButton* toolsMenuBtn_{nullptr};
    QToolButton* syncMenuBtn_{nullptr};
    QAction* scanAllAct_{nullptr};
    QAction* inspectorToggleAct_{nullptr};
    QAction* trafficToggleAct_{nullptr};
    TaskProgressBarWidget* taskBar_{nullptr};
    TaskPopupDialog* taskPopup_{nullptr};
};

} // namespace tfm::gui
