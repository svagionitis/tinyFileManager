/// @file MainWindowDialogs.cpp
/// @brief Modal dialog launchers and media-action slots for MainWindow.
#include "MainWindow.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <QDialog>
#include <QItemSelectionModel>
#include <QStatusBar>

#include "ArtworkChooserDialog.h"
#include "BulkEditDialog.h"
#include "CatalogExportDialog.h"
#include "DiagnosticsDialog.h"
#include "EntityEditDialog.h"
#include "EpisodeOrderDialog.h"
#include "KodiRpcDialog.h"
#include "MediaServerDialog.h"
#include "MissingEpisodesDialog.h"
#include "NfoToolsDialog.h"
#include "PostProcessDialog.h"
#include "RenamePreviewDialog.h"
#include "ScrapeMatchDialog.h"
#include "SubtitleSearchDialog.h"
#include "SyncFilterDialog.h"
#include "TraktSyncDialog.h"

namespace tfm::gui {

void MainWindow::openDataSourcesDialog() {
    DataSourcesDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openScanSettingsDialog() {
    ScanSettingsDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openScraperSettingsDialog() {
    tfm::qt::ScraperSettingsDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openArtworkDialog() {
    ArtworkChooserDialog dlg{controller_, QStringLiteral("."), QStringLiteral("media"), this};
    dlg.exec();
}

void MainWindow::openScrapeMatchDialog() {
    const int page{currentPage()};
    tfm::scraper::ScraperMediaKind kind{tfm::scraper::ScraperMediaKind::Movie};
    int sourceRow{-1};
    if (page == 1 && movieView_ != nullptr) {
        const QModelIndex idx{movieView_->currentIndex()};
        if (idx.isValid()) {
            sourceRow = movieProxy_.mapToSource(idx).row();
        }
        kind = tfm::scraper::ScraperMediaKind::Movie;
    } else if (page == 2 && tvShowView_ != nullptr) {
        const QModelIndex idx{tvShowView_->currentIndex()};
        if (idx.isValid()) {
            sourceRow = tvShowProxy_.mapToSource(idx).row();
        }
        kind = tfm::scraper::ScraperMediaKind::TvShow;
    } else if (page == 3 && musicView_ != nullptr) {
        const QModelIndex idx{musicView_->currentIndex()};
        if (idx.isValid()) {
            sourceRow = musicProxy_.mapToSource(idx).row();
        }
        kind = tfm::scraper::ScraperMediaKind::Song;
    } else {
        statusBar()->showMessage(QStringLiteral("Select a Movie, TV Show, or Song to scrape."));
        return;
    }

    if (sourceRow < 0) {
        statusBar()->showMessage(QStringLiteral("Select an item row first to scrape and match."));
        return;
    }
    ScrapeMatchDialog dlg{controller_, kind, sourceRow, this};
    dlg.exec();
}

void MainWindow::openEntityEditDialog() {
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->currentIndex().isValid()) {
        const int srcRow{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(srcRow)};
        if (m == nullptr) {
            return;
        }
        EntityEditDialog dlg{*m, this};
        if (dlg.exec() == QDialog::Accepted) {
            static_cast<void>(controller_.updateMovie(srcRow, dlg.buildMovie(), dlg.writeNfoRequested()));
        }
        return;
    }
    if (page == 2 && tvShowView_ != nullptr && tvShowView_->currentIndex().isValid()) {
        const int srcRow{tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row()};
        const tfm::media::TvShow* s{controller_.tvShowModel()->showAt(srcRow)};
        if (s == nullptr) {
            return;
        }
        EntityEditDialog dlg{*s, this};
        if (dlg.exec() == QDialog::Accepted) {
            static_cast<void>(controller_.updateTvShow(srcRow, dlg.buildTvShow(), dlg.writeNfoRequested()));
        }
        return;
    }
    statusBar()->showMessage(QStringLiteral("Select a Movie or TV Show to edit"));
}

void MainWindow::openSubtitleDialog() {
    QString videoPath{};
    if ((currentPage() == 1) && (movieView_ != nullptr) && movieView_->currentIndex().isValid()) {
        const int row{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(row)};
        if (m != nullptr && !m->files.empty()) {
            videoPath = QString::fromUtf8(m->files[0U].relativePath.c_str());
        }
    }
    SubtitleSearchDialog dlg{controller_, videoPath, this};
    dlg.exec();
}

void MainWindow::openRenameDialog() {
    QString title{QStringLiteral("Movie")};
    int year{0};
    if ((currentPage() == 1) && (movieView_ != nullptr) && movieView_->currentIndex().isValid()) {
        const int row{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(row)};
        if (m != nullptr) {
            title = QString::fromUtf8(m->title.c_str());
            year = m->year.has_value() ? static_cast<int>(m->year->value()) : 0;
        }
    }
    RenamePreviewDialog dlg{controller_, QStringLiteral("."), title, year, this};
    dlg.exec();
}

void MainWindow::openNfoToolsDialog() {
    int sourceRow{0};
    if ((currentPage() == 1) && (movieView_ != nullptr) && movieView_->currentIndex().isValid()) {
        sourceRow = movieProxy_.mapToSource(movieView_->currentIndex()).row();
    }
    NfoToolsDialog dlg{controller_, sourceRow, this};
    dlg.exec();
}

void MainWindow::openDiagnosticsDialog() {
    DiagnosticsDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openTraktSyncDialog() {
    TraktSyncDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openPostProcessDialog() {
    tfm::media::PostProcessScope scope{tfm::media::PostProcessScope::Movies};
    int sourceRow{0};
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->currentIndex().isValid()) {
        scope = tfm::media::PostProcessScope::Movies;
        sourceRow = movieProxy_.mapToSource(movieView_->currentIndex()).row();
    } else if (page == 2 && tvShowView_ != nullptr && tvShowView_->currentIndex().isValid()) {
        scope = tfm::media::PostProcessScope::TvShows;
        sourceRow = tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row();
    } else if (page == 3 && musicView_ != nullptr && musicView_->currentIndex().isValid()) {
        scope = tfm::media::PostProcessScope::Music;
        sourceRow = musicProxy_.mapToSource(musicView_->currentIndex()).row();
    }
    PostProcessDialog dlg{controller_, scope, sourceRow, this};
    dlg.exec();
}

void MainWindow::openSyncFilterDialog() {
    SyncFilterDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openBulkEditDialog() {
    const int page{currentPage()};
    QList<int> sourceRows{};
    QString label{};
    bool allowBatch{false};

    if (page == 1 && movieView_ != nullptr && movieView_->selectionModel() != nullptr) {
        label = QStringLiteral("Movie(s)");
        allowBatch = true;
        for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
            const QModelIndex src{movieProxy_.mapToSource(idx)};
            if (src.isValid()) {
                sourceRows.push_back(src.row());
            }
        }
    } else if (page == 2) {
        label = QStringLiteral("TV Show(s)");
        allowBatch = true;
        if (tvShowTreeView_ != nullptr && tvShowTreeView_->isVisible() &&
            tvShowTreeView_->selectionModel() != nullptr) {
            for (const QModelIndex& idx : tvShowTreeView_->selectionModel()->selectedRows()) {
                const tfm::qt::TvNodeRef ref{tvShowTreeModel_.nodeRefAt(idx)};
                if (ref.showIdx >= 0 && !sourceRows.contains(ref.showIdx)) {
                    sourceRows.push_back(ref.showIdx);
                }
            }
        } else if (tvShowView_ != nullptr && tvShowView_->selectionModel() != nullptr) {
            for (const QModelIndex& idx : tvShowView_->selectionModel()->selectedRows()) {
                const QModelIndex src{tvShowProxy_.mapToSource(idx)};
                if (src.isValid()) {
                    sourceRows.push_back(src.row());
                }
            }
        }
    } else if (page == 3 && musicView_ != nullptr && musicView_->selectionModel() != nullptr) {
        label = QStringLiteral("Song(s)");
        for (const QModelIndex& idx : musicView_->selectionModel()->selectedRows()) {
            const QModelIndex src{musicProxy_.mapToSource(idx)};
            if (src.isValid()) {
                sourceRows.push_back(src.row());
            }
        }
    }

    if (sourceRows.isEmpty()) {
        statusBar()->showMessage(QStringLiteral("Select one or more Movies, TV Shows, or Songs first"));
        return;
    }

    BulkEditDialog dlg{label, static_cast<int>(sourceRows.size()), allowBatch, this};
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    const tfm::media::BulkEditPatch patch{dlg.buildPatch()};
    if (page == 1) {
        static_cast<void>(controller_.applyBulkMovieEdit(sourceRows, patch));
        if (dlg.writeNfoRequested()) {
            controller_.enqueueBatchNfoWrite(QStringLiteral("."), sourceRows);
        }
        if (dlg.renameRequested()) {
            controller_.enqueueBatchRename(QStringLiteral("."), sourceRows, dlg.renameTemplate(), true);
        }
    } else if (page == 2) {
        static_cast<void>(controller_.applyBulkShowEdit(sourceRows, patch));
        if (dlg.writeNfoRequested()) {
            controller_.enqueueBatchShowNfoWrite(QStringLiteral("."), sourceRows);
        }
        if (dlg.renameRequested()) {
            controller_.enqueueBatchShowRename(QStringLiteral("."), sourceRows, dlg.renameTemplate(), true);
        }
    } else if (page == 3) {
        static_cast<void>(controller_.applyBulkMusicEdit(sourceRows, patch));
    }
}

void MainWindow::openExportDialog() {
    tfm::media::ExportCatalogKind kind{tfm::media::ExportCatalogKind::Movies};
    const int page{currentPage()};
    if (page == 0) {
        kind = tfm::media::ExportCatalogKind::Files;
    } else if (page == 2) {
        kind = tfm::media::ExportCatalogKind::TvShows;
    } else if (page == 3) {
        kind = tfm::media::ExportCatalogKind::Music;
    }
    CatalogExportDialog dlg{controller_, kind, this};
    dlg.exec();
}

void MainWindow::reprobeSelected() {
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->selectionModel() != nullptr) {
        QList<int> rows{};
        for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
            rows.append(movieProxy_.mapToSource(idx).row());
        }
        controller_.reprobeMovies(rows);
    } else if (page == 3 && musicView_ != nullptr && musicView_->selectionModel() != nullptr) {
        QList<int> rows{};
        for (const QModelIndex& idx : musicView_->selectionModel()->selectedRows()) {
            rows.append(musicProxy_.mapToSource(idx).row());
        }
        controller_.reprobeSongs(rows);
    }
}

void MainWindow::detectSelectedAspect() {
    if (currentPage() != 1 || movieView_ == nullptr || movieView_->selectionModel() == nullptr) {
        return;
    }
    QList<int> rows{};
    for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
        rows.append(movieProxy_.mapToSource(idx).row());
    }
    controller_.detectMovieAspect(rows);
}

void MainWindow::grabSelectedStill() {
    if (currentPage() != 1 || movieView_ == nullptr || movieView_->selectionModel() == nullptr) {
        return;
    }
    QList<int> rows{};
    for (const QModelIndex& idx : movieView_->selectionModel()->selectedRows()) {
        rows.append(movieProxy_.mapToSource(idx).row());
    }
    controller_.grabMovieStill(rows, 1U, tfm::media::StillImageFormat::Jpeg);
}

void MainWindow::cacheSelectedActors() {
    const int page{currentPage()};
    if (page == 1 && movieView_ != nullptr && movieView_->currentIndex().isValid()) {
        const int row{movieProxy_.mapToSource(movieView_->currentIndex()).row()};
        (void)controller_.cacheMovieActors(row, false);
    } else if (page == 2 && tvShowView_ != nullptr && tvShowView_->currentIndex().isValid()) {
        const int row{tvShowProxy_.mapToSource(tvShowView_->currentIndex()).row()};
        (void)controller_.cacheShowActors(row, false);
    }
}


void MainWindow::openKodiDialog() {
    KodiRpcDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openServerDialog() {
    MediaServerDialog dlg{controller_, this};
    dlg.exec();
}

void MainWindow::openMissingEpisodesDialog() {
    const int showRow{currentShowRow()};
    if (controller_.tvShowModel()->showAt(showRow) == nullptr) {
        statusBar()->showMessage(tr("Select a TV show first"));
        return;
    }
    MissingEpisodesDialog dlg{controller_, showRow, this};
    dlg.exec();
}

void MainWindow::openEpisodeOrderDialog() {
    const int showRow{currentShowRow()};
    if (controller_.tvShowModel()->showAt(showRow) == nullptr) {
        statusBar()->showMessage(tr("Select a TV show first"));
        return;
    }
    EpisodeOrderDialog dlg{controller_, showRow, this};
    dlg.exec();
}


} // namespace tfm::gui
