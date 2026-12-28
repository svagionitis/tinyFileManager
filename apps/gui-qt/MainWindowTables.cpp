/// @file MainWindowTables.cpp
/// @brief Column layout persistence and context menus for MainWindow tables.
#include "MainWindow.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QAbstractItemModel>
#include <QAction>
#include <QHeaderView>
#include <QMenu>
#include <QPoint>
#include <QTableView>

#include "ThemePalette.h"

namespace tfm::gui {

QTableView* MainWindow::tableViewForKey(const QString& key) const noexcept {
    if (key.compare(QStringLiteral("files"), Qt::CaseInsensitive) == 0) {
        return fileView_;
    }
    if (key.compare(QStringLiteral("movies"), Qt::CaseInsensitive) == 0) {
        return movieView_;
    }
    if (key.compare(QStringLiteral("tvshows"), Qt::CaseInsensitive) == 0) {
        return tvShowView_;
    }
    if (key.compare(QStringLiteral("music"), Qt::CaseInsensitive) == 0) {
        return musicView_;
    }
    return nullptr;
}

std::unique_ptr<QMenu> MainWindow::buildRowContextMenu(int page) {
    auto menu{std::make_unique<QMenu>(this)};
    if (page == 0) {
        QAction* scanAct{menu->addAction(QStringLiteral("Scan All Sources"))};
        QAction* renAct{menu->addAction(QStringLiteral("Rename Preview..."))};
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(scanAct, &QAction::triggered, &controller_,
                &tfm::qt::FileManagerController::scanAllSources);
        connect(renAct, &QAction::triggered, this, &MainWindow::openRenameDialog);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    } else if (page == 1) {
        QAction* editAct{menu->addAction(QStringLiteral("Edit Metadata..."))};
        QAction* scrapeAct{menu->addAction(QStringLiteral("Scrape && Match..."))};
        QAction* bulkAct{menu->addAction(QStringLiteral("Bulk Edit..."))};
        QAction* artAct{menu->addAction(QStringLiteral("Artwork && Trailers..."))};
        QAction* subAct{menu->addAction(QStringLiteral("Subtitles..."))};
        QAction* nfoAct{menu->addAction(QStringLiteral("NFO Tools..."))};
        QAction* renAct{menu->addAction(QStringLiteral("Rename Preview..."))};
        menu->addSeparator();
        QAction* probeAct{menu->addAction(QStringLiteral("Re-probe Media"))};
        QAction* aspectAct{menu->addAction(QStringLiteral("Detect Aspect"))};
        QAction* stillAct{menu->addAction(QStringLiteral("Grab Still"))};
        QAction* actorsAct{menu->addAction(QStringLiteral("Cache Actor Headshots"))};
        QAction* postAct{menu->addAction(QStringLiteral("Post-Process..."))};
        menu->addSeparator();
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(editAct, &QAction::triggered, this, &MainWindow::openEntityEditDialog);
        connect(scrapeAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
        connect(bulkAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
        connect(artAct, &QAction::triggered, this, &MainWindow::openArtworkDialog);
        connect(subAct, &QAction::triggered, this, &MainWindow::openSubtitleDialog);
        connect(nfoAct, &QAction::triggered, this, &MainWindow::openNfoToolsDialog);
        connect(renAct, &QAction::triggered, this, &MainWindow::openRenameDialog);
        connect(probeAct, &QAction::triggered, this, &MainWindow::reprobeSelected);
        connect(aspectAct, &QAction::triggered, this, &MainWindow::detectSelectedAspect);
        connect(stillAct, &QAction::triggered, this, &MainWindow::grabSelectedStill);
        connect(actorsAct, &QAction::triggered, this, &MainWindow::cacheSelectedActors);
        connect(postAct, &QAction::triggered, this, &MainWindow::openPostProcessDialog);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    } else if (page == 2) {
        QAction* editAct{menu->addAction(QStringLiteral("Edit Metadata..."))};
        QAction* scrapeAct{menu->addAction(QStringLiteral("Scrape && Match..."))};
        QAction* bulkAct{menu->addAction(QStringLiteral("Bulk Edit..."))};
        QAction* artAct{menu->addAction(QStringLiteral("Artwork && Trailers..."))};
        QAction* actorsAct{menu->addAction(QStringLiteral("Cache Actor Headshots"))};
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(editAct, &QAction::triggered, this, &MainWindow::openEntityEditDialog);
        connect(scrapeAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
        connect(bulkAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
        connect(artAct, &QAction::triggered, this, &MainWindow::openArtworkDialog);
        connect(actorsAct, &QAction::triggered, this, &MainWindow::cacheSelectedActors);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    } else if (page == 3) {
        QAction* scrapeAct{menu->addAction(QStringLiteral("Scrape && Match..."))};
        QAction* bulkAct{menu->addAction(QStringLiteral("Bulk Edit..."))};
        QAction* probeAct{menu->addAction(QStringLiteral("Re-probe Media"))};
        QAction* expAct{menu->addAction(QStringLiteral("Export Catalog..."))};
        connect(scrapeAct, &QAction::triggered, this, &MainWindow::openScrapeMatchDialog);
        connect(bulkAct, &QAction::triggered, this, &MainWindow::openBulkEditDialog);
        connect(probeAct, &QAction::triggered, this, &MainWindow::reprobeSelected);
        connect(expAct, &QAction::triggered, this, &MainWindow::openExportDialog);
    }
    return menu;
}

std::unique_ptr<QMenu> MainWindow::buildHeaderMenu(QTableView* view, const QString& tableKey) {
    auto menu{std::make_unique<QMenu>(this)};
    if (view == nullptr || view->model() == nullptr) {
        return menu;
    }
    const QAbstractItemModel* model{view->model()};
    const int colCount{model->columnCount()};
    int visibleCount{0};
    for (int col{0}; col < colCount; ++col) {
        if (!view->isColumnHidden(col)) {
            ++visibleCount;
        }
    }

    for (int col{0}; col < colCount; ++col) {
        QString label{model->headerData(col, Qt::Horizontal).toString()};
        if (label.isEmpty()) {
            label = QStringLiteral("Column %1").arg(col);
        }
        QAction* act{menu->addAction(label)};
        act->setCheckable(true);
        const bool isVis{!view->isColumnHidden(col)};
        act->setChecked(isVis);
        // Never allow hiding the final remaining visible column.
        if (isVis && visibleCount <= 1) {
            act->setEnabled(false);
        }
        connect(act, &QAction::toggled, this, [this, view, tableKey, col, act](bool checked) {
            if (!checked) {
                int visNow{0};
                const int n{view->model() != nullptr ? view->model()->columnCount() : 0};
                for (int c{0}; c < n; ++c) {
                    if (!view->isColumnHidden(c)) {
                        ++visNow;
                    }
                }
                if (visNow <= 1) {
                    act->setChecked(true);
                    return;
                }
            }
            view->setColumnHidden(col, !checked);
            captureTableLayout(view, tableKey);
        });
    }

    menu->addSeparator();
    QAction* resetAct{menu->addAction(QStringLiteral("Reset Columns to Default"))};
    connect(resetAct, &QAction::triggered, this, [this, view, tableKey]() {
        resetTableColumns(view, tableKey);
    });
    return menu;
}

void MainWindow::applyTableLayout(QTableView* view, const QString& tableKey) {
    if (view == nullptr || view->model() == nullptr || view->horizontalHeader() == nullptr) {
        return;
    }
    std::optional<tfm::media::TableColumnLayout> opt{controller_.tableLayout(tableKey)};
    if (!opt.has_value()) {
        auto applyWidths = [view](const std::vector<int>& widths) {
            QHeaderView* header{view->horizontalHeader()};
            header->setStretchLastSection(false);
            for (std::size_t col{0U}; col < widths.size(); ++col) {
                const int c{static_cast<int>(col)};
                // Keep all columns Interactive so users can resize freely without ResizeToContents.
                header->setSectionResizeMode(c, QHeaderView::Interactive);
                view->setColumnWidth(c, widths[col]);
            }
        };
        if (tableKey == QStringLiteral("files")) {
            applyWidths({480, 72, 88, 140});
        } else if (tableKey == QStringLiteral("movies")) {
            applyWidths({280, 64, 80, 76, 180});
        } else if (tableKey == QStringLiteral("tvshows")) {
            applyWidths({280, 64, 76, 80, 120});
        } else if (tableKey == QStringLiteral("music")) {
            applyWidths({160, 160, 56, 240, 80, 160});
        } else {
            sampleResizeColumns(view);
        }
        return;
    }
    const int colCount{view->model()->columnCount()};
    if (colCount <= 0) {
        return;
    }

    tfm::media::TableColumnLayout layout{std::move(*opt)};
    layout.normalize(static_cast<std::uint16_t>(colCount));

    applyingLayout_ = true;
    QHeaderView* header{view->horizontalHeader()};
    for (std::size_t visIdx{0U}; visIdx < layout.visualOrder.size(); ++visIdx) {
        const int logicalCol{static_cast<int>(layout.visualOrder[visIdx])};
        const int curVis{header->visualIndex(logicalCol)};
        if (curVis >= 0 && curVis != static_cast<int>(visIdx)) {
            header->moveSection(curVis, static_cast<int>(visIdx));
        }
    }
    for (int col{0}; col < colCount; ++col) {
        view->setColumnHidden(col, layout.isHidden(static_cast<std::uint16_t>(col)));
    }
    for (int col{0}; col < colCount; ++col) {
        if (static_cast<std::size_t>(col) < layout.columnWidths.size()) {
            const std::uint16_t w{layout.columnWidths[static_cast<std::size_t>(col)]};
            if (w > 0U) {
                view->setColumnWidth(col, static_cast<int>(w));
            }
        }
    }
    view->sortByColumn(static_cast<int>(layout.sortColumn),
                       layout.sortDescending ? Qt::DescendingOrder : Qt::AscendingOrder);
    applyingLayout_ = false;
}

void MainWindow::captureTableLayout(QTableView* view, const QString& tableKey) {
    if (applyingLayout_ || view == nullptr || view->model() == nullptr ||
        view->horizontalHeader() == nullptr) {
        return;
    }
    const int colCount{view->model()->columnCount()};
    if (colCount <= 0) {
        return;
    }
    QHeaderView* header{view->horizontalHeader()};
    tfm::media::TableColumnLayout layout{};
    layout.tableKey = tableKey.toUtf8().toStdString();
    layout.visualOrder.reserve(static_cast<std::size_t>(colCount));
    layout.columnWidths.reserve(static_cast<std::size_t>(colCount));

    for (int vis{0}; vis < colCount; ++vis) {
        const int logical{header->logicalIndex(vis)};
        if (logical >= 0) {
            layout.visualOrder.push_back(static_cast<std::uint16_t>(logical));
        }
    }
    for (int col{0}; col < colCount; ++col) {
        if (view->isColumnHidden(col)) {
            layout.hiddenColumns.push_back(static_cast<std::uint16_t>(col));
        }
        const int w{view->columnWidth(col)};
        layout.columnWidths.push_back(
            (w > 0 && w <= 65535) ? static_cast<std::uint16_t>(w) : 0U);
    }
    const int sortCol{header->sortIndicatorSection()};
    layout.sortColumn = (sortCol >= 0 && sortCol < colCount)
                            ? static_cast<std::uint16_t>(sortCol)
                            : 0U;
    layout.sortDescending = (header->sortIndicatorOrder() == Qt::DescendingOrder);
    layout.normalize(static_cast<std::uint16_t>(colCount));
    controller_.saveTableLayout(layout);
}

void MainWindow::resetTableColumns(QTableView* view, const QString& tableKey) {
    if (view == nullptr || view->model() == nullptr || view->horizontalHeader() == nullptr) {
        return;
    }
    const int colCount{view->model()->columnCount()};
    applyingLayout_ = true;
    QHeaderView* header{view->horizontalHeader()};
    for (int col{0}; col < colCount; ++col) {
        view->setColumnHidden(col, false);
        const int curVis{header->visualIndex(col)};
        if (curVis >= 0 && curVis != col) {
            header->moveSection(curVis, col);
        }
    }
    applyingLayout_ = false;
    (void)controller_.resetTableLayout(tableKey);
}

void MainWindow::setupTableMenus(QTableView* view, const QString& tableKey, int page) {
    if (view == nullptr || view->horizontalHeader() == nullptr) {
        return;
    }
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view, &QTableView::customContextMenuRequested, this,
            [this, view, page](const QPoint& pos) {
                std::unique_ptr<QMenu> menu{buildRowContextMenu(page)};
                if (menu != nullptr && !menu->isEmpty()) {
                    menu->exec(view->viewport()->mapToGlobal(pos));
                }
            });

    QHeaderView* header{view->horizontalHeader()};
    header->setSectionsMovable(true);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QHeaderView::customContextMenuRequested, this,
            [this, view, header, tableKey](const QPoint& pos) {
                std::unique_ptr<QMenu> menu{buildHeaderMenu(view, tableKey)};
                if (menu != nullptr && !menu->isEmpty()) {
                    menu->exec(header->mapToGlobal(pos));
                }
            });
    connect(header, &QHeaderView::sectionMoved, this,
            [this, view, tableKey](int, int, int) { captureTableLayout(view, tableKey); });
    connect(header, &QHeaderView::sectionResized, this,
            [this, view, tableKey](int, int, int) { captureTableLayout(view, tableKey); });
    connect(header, &QHeaderView::sortIndicatorChanged, this,
            [this, view, tableKey](int, Qt::SortOrder) { captureTableLayout(view, tableKey); });
}

void MainWindow::applyAllTableLayouts() {
    applyTableLayout(fileView_, QStringLiteral("files"));
    applyTableLayout(movieView_, QStringLiteral("movies"));
    applyTableLayout(tvShowView_, QStringLiteral("tvshows"));
    applyTableLayout(musicView_, QStringLiteral("music"));
}


} // namespace tfm::gui
