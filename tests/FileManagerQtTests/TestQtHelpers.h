/// @file TestQtHelpers.h
/// @brief Shared includes, helpers, and mock scraper for TestFileManagerQt TUs.
#pragma once

#include <cstdint>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <QAction>
#include <QApplication>
#include <QEventLoop>
#include <QHeaderView>
#include <QMenu>
#include <QPixmap>
#include <QSignalSpy>
#include <QTimer>

#include "ArtworkCache.h"
#include "ArtworkChooserDialog.h"
#include "BulkEditDialog.h"
#include "CatalogExportDialog.h"
#include "FacetFilterBar.h"
#include "FileManagerController.h"
#include "IconFactory.h"
#include "LocalFileSystem.h"
#include "MediaFilterProxyModel.h"
#include "SyncFilterDialog.h"
#include "DiagnosticsDialog.h"
#include "EntityEditDialog.h"
#include "EpisodeOrderDialog.h"
#include "IScraper.h"
#include "I18nManager.h"
#include "KodiRpcDialog.h"
#include "MainWindow.h"
#include "MediaServerDialog.h"
#include "MissingEpisodesDialog.h"
#include "MovieSetTreeModel.h"
#include "NfoToolsDialog.h"
#include "PostProcessDialog.h"
#include "RenameJournal.h"
#include "RenamePreviewDialog.h"
#include "ScrapeMatchDialog.h"
#include "ScraperRegistry.h"
#include "SubtitleSearchDialog.h"
#include "TrafficInspectorWidget.h"
#include "TraktSyncDialog.h"
#include "TvShowTreeModel.h"
#include "VisualInspectorWidget.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "MusicTableModel.h"
#include "SqliteCatalogStore.h"
#include "SyncTypes.h"


namespace tfm::qt_test {

using tfm::gui::MainWindow;
using tfm::qt::ArtworkCache;
using tfm::qt::FileManagerController;
using tfm::sync::ConflictPolicy;
using tfm::sync::SyncVariant;
using tfm::test::MockFileSystem;

[[nodiscard]] inline std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

class QtMockMetaScraper final : public tfm::scraper::IMetadataScraper {
public:
    QtMockMetaScraper() : id_{*tfm::scraper::ScraperId::create("tmdb")} {}

    [[nodiscard]] const tfm::scraper::ScraperId& id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view displayName() const noexcept override { return "TMDb Mock"; }
    [[nodiscard]] tfm::scraper::ScraperCaps capabilities() const noexcept override {
        tfm::scraper::ScraperCaps c{};
        c.metadata = true;
        return c;
    }
    [[nodiscard]] std::vector<tfm::scraper::ScraperOptionDef> configSchema() const override { return {}; }
    void configure(const tfm::scraper::ScraperConfig&) override {}

    [[nodiscard]] tfm::scraper::ScraperError search(
        const tfm::scraper::ScraperQuery&,
        std::vector<tfm::scraper::SearchResult>& outResults) override {
        tfm::scraper::SearchResult r{};
        r.title = "Inception";
        r.originalTitle = "Inception";
        r.overview = "A thief enters dreams to plant an idea.";
        r.posterUrl = "https://img.example/inception.jpg";
        r.year = tfm::media::ReleaseYear::create(2010U);
        r.externalId = tfm::media::ExternalId{"27205", tfm::media::ExternalProvider::Tmdb, true};
        r.score = tfm::scraper::MatchScore::create(0.96F);
        outResults.push_back(std::move(r));
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchMovie(
        const tfm::media::ExternalId&,
        const tfm::scraper::ScrapeOptions&,
        tfm::media::Movie& outMovie) override {
        outMovie.title = "Inception";
        outMovie.plot = "A thief steals corporate secrets through dream-sharing.";
        outMovie.tagline = "Your mind is the scene of the crime.";
        outMovie.year = tfm::media::ReleaseYear::create(2010U);
        outMovie.genres = {"Action", "Sci-Fi"};
        outMovie.externalIds = {
            tfm::media::ExternalId{"27205", tfm::media::ExternalProvider::Tmdb, true}};
        return tfm::scraper::ScraperError::Ok;
    }

    [[nodiscard]] tfm::scraper::ScraperError fetchTvShow(
        const tfm::media::ExternalId&,
        const tfm::scraper::ScrapeOptions&,
        tfm::media::TvShow&) override {
        return tfm::scraper::ScraperError::NotFound;
    }

private:
    tfm::scraper::ScraperId id_;
};

} // namespace tfm::qt_test
