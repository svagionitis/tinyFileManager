/// @file TestModels.cpp
/// @brief Qt model, widget, icon, i18n, and preset tests.
#include "TestQtHelpers.h"

#include <cstdint>

#include <string_view>
#include <vector>

namespace {

using tfm::qt_test::ArtworkCache;
using tfm::qt_test::ConflictPolicy;
using tfm::qt_test::FileManagerController;
using tfm::qt_test::MainWindow;
using tfm::qt_test::MockFileSystem;
using tfm::qt_test::QtMockMetaScraper;
using tfm::qt_test::SyncVariant;
using tfm::qt_test::toBytes;

TEST(TestFileManagerQt, ModelsAndArtworkCacheEnforceContractsAndLruEviction) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    tfm::media::Movie m{};
    m.title = "The Matrix";
    m.year = tfm::media::ReleaseYear::create(1999U);
    m.runtime = tfm::media::RuntimeSeconds::fromMinutes(136U);
    m.watched = true;
    tfm::media::MediaFile mf{};
    mf.kind = tfm::file::MediaFileKind::Video;
    mf.relativePath = "matrix.mkv";
    mf.tech.width = 3840U;
    mf.tech.height = 2160U;
    mf.tech.videoCodec = "V_MPEGH/ISO/HEVC";
    mf.tech.hdrFormat = tfm::media::HdrFormat::Hdr10;
    mf.tech.audioStreams.push_back({"A_TRUEHD", "eng", "", 48000U, 0U, 8U, true, false, false});
    m.files.push_back(mf);
    ctrl.movieModel()->setMovies({m});

    ASSERT_EQ(ctrl.movieModel()->rowCount(), 1);
    EXPECT_EQ(ctrl.movieModel()->data(ctrl.movieModel()->index(0, 0)).toString(),
              QStringLiteral("The Matrix"));
    EXPECT_EQ(ctrl.movieModel()->data(ctrl.movieModel()->index(0, 1)).toInt(), 1999);
    EXPECT_EQ(ctrl.movieModel()->data(ctrl.movieModel()->index(0, tfm::qt::MovieTableModel::kColBadges)).toString(),
              QStringLiteral("4K | HDR10 | HEVC | TrueHD | 7.1 | EN"));
    EXPECT_EQ(ctrl.movieModel()->data(
                  ctrl.movieModel()->index(0, tfm::qt::MovieTableModel::kColBadges),
                  tfm::qt::MovieTableModel::kBadgesRole).toStringList().size(),
              6);
    EXPECT_FALSE(ctrl.movieModel()->data(ctrl.movieModel()->index(99, 0)).isValid());

    tfm::media::Song song{};
    song.artistName = "Queen";
    song.albumTitle = "A Night at the Opera";
    song.title = "Bohemian Rhapsody";
    song.trackNumber = tfm::media::TrackNumber::create(11U);
    song.durationSec = 354U;
    song.file.relativePath = "Queen/Bohemian Rhapsody.flac";
    song.file.kind = tfm::file::MediaFileKind::Audio;
    song.file.tech.container = "flac";
    song.file.tech.audioCodec = "flac";
    song.file.tech.audioChannels = 2U;
    song.file.tech.sampleRateHz = 96000U;
    song.file.tech.bitrateKbps = 2400U;
    ctrl.musicModel()->setSongs({song});
    ASSERT_EQ(ctrl.musicModel()->rowCount(), 1);
    EXPECT_EQ(ctrl.musicModel()->data(ctrl.musicModel()->index(0, 3)).toString(),
              QStringLiteral("Bohemian Rhapsody"));
    EXPECT_EQ(ctrl.musicModel()->data(ctrl.musicModel()->index(0, tfm::qt::MusicTableModel::kColBadges)).toString(),
              QStringLiteral("FLAC | 2.0 | 96 kHz | 2400 kbps"));
    EXPECT_EQ(ctrl.musicModel()->data(
                  ctrl.musicModel()->index(0, tfm::qt::MusicTableModel::kColBadges),
                  tfm::qt::MusicTableModel::kBadgesRole).toStringList().size(),
              4);
    EXPECT_EQ(ctrl.musicModel()->songAt(-1), nullptr);
    EXPECT_EQ(ctrl.musicModel()->songAt(99), nullptr);

    // Selecting a movie or song populates MediaFilesModel and formatted Inspector Details.
    ctrl.selectMovie(0);
    EXPECT_EQ(ctrl.mediaFilesModel()->rowCount(), 1);
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("The Matrix")));
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("3840x2160")));

    ctrl.selectSong(0);
    EXPECT_EQ(ctrl.mediaFilesModel()->rowCount(), 1);
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("Bohemian Rhapsody")));
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("96 kHz")));
    EXPECT_TRUE(ctrl.selectedDetails().contains(QStringLiteral("2400 kbps")));

    // Out-of-range selection clears MediaFilesModel and Details cleanly.
    ctrl.selectSong(-1);
    EXPECT_EQ(ctrl.mediaFilesModel()->rowCount(), 0);
    EXPECT_TRUE(ctrl.selectedDetails().isEmpty());
    ctrl.reprobeMovies({});
    ctrl.reprobeSongs({-1, 99});
    ctrl.detectMovieAspect({});

    ArtworkCache cache{2U};
    QPixmap p1{4, 4};
    QPixmap p2{4, 4};
    QPixmap p3{4, 4};
    cache.put("a.jpg", p1);
    cache.put("b.jpg", p2);
    QPixmap hit{};
    EXPECT_TRUE(cache.get("a.jpg", hit)); // promotes a.jpg; b.jpg is LRU
    cache.put("c.jpg", p3);               // evicts b.jpg
    EXPECT_EQ(cache.size(), 2U);
    EXPECT_TRUE(cache.get("a.jpg", hit));
    EXPECT_FALSE(cache.get("b.jpg", hit));
    EXPECT_TRUE(cache.get("c.jpg", hit));
}


TEST(TestFileManagerQt, FileTableModelFormatsSizeAndModifiedWithNumericSort) {
    tfm::qt::FileTableModel fmtModel{};
    EXPECT_EQ(fmtModel.headerData(tfm::qt::FileTableModel::kColSize, Qt::Horizontal).toString(),
              QStringLiteral("Size"));
    EXPECT_EQ(fmtModel.headerData(tfm::qt::FileTableModel::kColModified, Qt::Horizontal).toString(),
              QStringLiteral("Modified"));

    tfm::file::ScannedEntry smallEntry{*tfm::file::RelativePath::create("small.mkv"),
                                       tfm::file::FileStat{2048U, 1700000000000, false},
                                       tfm::file::MediaFileKind::Video};
    tfm::file::ScannedEntry bigEntry{*tfm::file::RelativePath::create("big.mkv"),
                                     tfm::file::FileStat{10240U, 1700005000000, false},
                                     tfm::file::MediaFileKind::Video};
    fmtModel.setEntries({bigEntry, smallEntry});

    EXPECT_EQ(fmtModel.data(fmtModel.index(0, tfm::qt::FileTableModel::kColSize)).toString(),
              QStringLiteral("10.00 KB"));
    EXPECT_EQ(fmtModel.data(fmtModel.index(0, tfm::qt::FileTableModel::kColSize), Qt::UserRole)
                  .toULongLong(),
              10240ULL);
    EXPECT_EQ(fmtModel.data(fmtModel.index(0, tfm::qt::FileTableModel::kColModified))
                  .toString()
                  .size(),
              19);

    QSortFilterProxyModel sortProxy{};
    sortProxy.setSourceModel(&fmtModel);
    sortProxy.setSortRole(Qt::UserRole);
    sortProxy.sort(tfm::qt::FileTableModel::kColSize, Qt::AscendingOrder);
    EXPECT_EQ(sortProxy.data(sortProxy.index(0, tfm::qt::FileTableModel::kColSize)).toString(),
              QStringLiteral("2.00 KB"));
    EXPECT_EQ(sortProxy.data(sortProxy.index(1, tfm::qt::FileTableModel::kColSize)).toString(),
              QStringLiteral("10.00 KB"));
}


TEST(TestFileManagerQt, DuplicateTreeModelAndControllerScanSelectAndSafeDelete) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/dup"), tfm::file::FileError::Ok);
    const std::vector<std::uint8_t> sameData(2048U, 0x42U);
    ASSERT_EQ(fs.writeAtomic("/dup/a_keep.bin", sameData), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/dup/b_copy.bin", sameData), tfm::file::FileError::Ok);

    tfm::qt::FileManagerController ctrl{fs};
    ASSERT_TRUE(ctrl.addDataSource(QStringLiteral("/dup"), tfm::media::DataSourceKind::GenericFiles));

    tfm::gui::MainWindow win{ctrl};
    win.selectPage(5);
    EXPECT_EQ(win.currentPage(), 5);

    QSignalSpy dupSpy{&ctrl, &tfm::qt::FileManagerController::duplicatesUpdated};
    ctrl.startExactDupScan();
    ASSERT_TRUE(dupSpy.wait(3000));

    tfm::qt::DuplicateTreeModel* model{ctrl.duplicateModel()};
    ASSERT_EQ(model->groupCount(), 1U);
    EXPECT_EQ(model->totalReclaimableBytes(), 2048U);
    const QModelIndex grpIdx{model->index(0, 0)};
    ASSERT_EQ(model->rowCount(grpIdx), 2);
    EXPECT_EQ(model->data(model->index(0, tfm::qt::DuplicateTreeModel::kColKeep, grpIdx)).toString(),
              QStringLiteral("KEEP"));

    model->selectNonKeep();
    const auto checked{model->checkedPaths()};
    ASSERT_EQ(checked.size(), 1U);
    EXPECT_EQ(checked[0U], "/dup/b_copy.bin");
    EXPECT_EQ(model->checkedBytes(), 2048U);

    EXPECT_EQ(ctrl.removeSelectedDuplicates(), 1);
    EXPECT_TRUE(fs.exists("/dup/a_keep.bin"));
    EXPECT_FALSE(fs.exists("/dup/b_copy.bin"));
    EXPECT_EQ(model->groupCount(), 0U);
}


TEST(TestFileManagerQt, StorageMapWidgetRendersAllLayoutsAndZooms) {
    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/map/Movies"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/map/Music"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/map/Movies/Dune.mkv", std::vector<std::uint8_t>(4096U, 1U)),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/map/Music/Track.flac", std::vector<std::uint8_t>(1024U, 2U)),
              tfm::file::FileError::Ok);

    tfm::qt::FileManagerController ctrl{fs};
    tfm::gui::MainWindow win{ctrl};
    win.selectPage(6);
    EXPECT_EQ(win.currentPage(), 6);
    ASSERT_NE(win.storageMap(), nullptr);

    QSignalSpy scanSpy{&ctrl, &tfm::qt::FileManagerController::scanCompleted};
    ctrl.scanDirectory(QStringLiteral("/map"));
    ASSERT_TRUE(scanSpy.wait(3000));

    ASSERT_FALSE(ctrl.diskUsageTree().empty());
    EXPECT_EQ(ctrl.diskUsageTree().nodeAt(0U)->totalBytes, 5120U);

    // Render all 6 layout algorithms offscreen without error.
    win.storageMap()->resize(400, 300);
    for (const tfm::file::LayoutAlgorithm algo : {tfm::file::LayoutAlgorithm::Squarified,
                                                  tfm::file::LayoutAlgorithm::Strip,
                                                  tfm::file::LayoutAlgorithm::PivotBySplitSize,
                                                  tfm::file::LayoutAlgorithm::SliceAndDice,
                                                  tfm::file::LayoutAlgorithm::Sunburst,
                                                  tfm::file::LayoutAlgorithm::Icicle}) {
        win.storageMap()->setAlgorithm(algo);
        const QPixmap px{win.storageMap()->grab()};
        EXPECT_FALSE(px.isNull());
    }

    // Drill down into Movies and zoom back up.
    const auto kids{ctrl.diskUsageTree().childrenOf(0U)};
    ASSERT_GE(kids.size(), 2U);
    ctrl.zoomDiskUsage(kids[0U]);
    EXPECT_EQ(ctrl.diskUsageRoot(), kids[0U]);
    ctrl.zoomDiskUsageUp();
    EXPECT_EQ(ctrl.diskUsageRoot(), 0U);
}


TEST(FileManagerQtTest, IconFactoryLoadsAllEmbeddedSvgsAndWindowIcon) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    tfm::gui::MainWindow win{ctrl};
    EXPECT_FALSE(win.windowIcon().isNull());

    const tfm::gui::IconId kAllIds[]{
        tfm::gui::IconId::AppGui,
        tfm::gui::IconId::Folder,
        tfm::gui::IconId::Film,
        tfm::gui::IconId::Tv,
        tfm::gui::IconId::Music,
        tfm::gui::IconId::Sync,
        tfm::gui::IconId::Duplicates,
        tfm::gui::IconId::Storage,
        tfm::gui::IconId::Search,
        tfm::gui::IconId::Image,
        tfm::gui::IconId::Subtitles,
        tfm::gui::IconId::Rename,
        tfm::gui::IconId::Code,
        tfm::gui::IconId::Sliders,
        tfm::gui::IconId::Export,
        tfm::gui::IconId::Wrench,
        tfm::gui::IconId::Eye,
        tfm::gui::IconId::Lock,
        tfm::gui::IconId::Alert,
        tfm::gui::IconId::PlaceholderPoster,
        tfm::gui::IconId::PlaceholderFanart,
        tfm::gui::IconId::PlaceholderActor,
        tfm::gui::IconId::Database,
        tfm::gui::IconId::ScanRefresh,
        tfm::gui::IconId::CloudSync,
        tfm::gui::IconId::Terminal,
        tfm::gui::IconId::Cast,
        tfm::gui::IconId::Server,
        tfm::gui::IconId::Filter,
        tfm::gui::IconId::Edit,
        tfm::gui::IconId::BulkEdit,
        tfm::gui::IconId::Probe,
        tfm::gui::IconId::AspectRatio,
        tfm::gui::IconId::Camera
    };
    for (const tfm::gui::IconId id : kAllIds) {
        EXPECT_FALSE(tfm::gui::iconResourcePath(id).isEmpty());
        EXPECT_FALSE(tfm::gui::loadIcon(id, true, tfm::gui::IconTone::Normal).isNull());
        EXPECT_FALSE(tfm::gui::loadIcon(id, false, tfm::gui::IconTone::Active).isNull());
    }
}


TEST(FileManagerQtTest, VisualInspectorWidgetDisplaysArtworkLinksCastAndLaunchers) {
    QTemporaryDir tempDir{};
    ASSERT_TRUE(tempDir.isValid());
    const QString mediaPath{tempDir.filePath(QStringLiteral("movie.mkv"))};
    {
        QFile mediaFile{mediaPath};
        ASSERT_TRUE(mediaFile.open(QIODevice::WriteOnly));
        ASSERT_GT(mediaFile.write("dummy"), 0);
    }
    const QString posterPath{tempDir.filePath(QStringLiteral("poster.png"))};
    {
        QImage img{80, 120, QImage::Format_RGB32};
        img.fill(Qt::darkBlue);
        ASSERT_TRUE(img.save(posterPath, "PNG"));
    }

    tfm::gui::VisualInspectorWidget widget{};
    EXPECT_EQ(widget.posterLabel()->text(), QStringLiteral("No Poster"));
    EXPECT_FALSE(widget.playButton()->isEnabled());
    EXPECT_FALSE(widget.openFolderButton()->isEnabled());
    EXPECT_EQ(widget.castCardCount(), 0);

    tfm::media::InspectorViewData data{};
    data.heading = "Inception";
    data.subheading = "2010 | PG-13 | 148 min";
    data.detailsText = "Container: mkv";
    data.posterPath = posterPath.toStdString();
    data.primaryMediaPath = mediaPath.toStdString();
    data.mediaFolderPath = tempDir.path().toStdString();
    data.externalLinks.push_back({"IMDb", "https://www.imdb.com/title/tt1375666/"});
    data.externalLinks.push_back({"TMDb", "https://www.themoviedb.org/movie/27205"});
    data.castCards.push_back({"Leonardo DiCaprio", "Cobb", ""});
    data.castCards.push_back({"Tom Hardy", "Eames", ""});

    widget.setInspectorData(data);
    EXPECT_FALSE(widget.posterLabel()->pixmap().isNull());
    EXPECT_TRUE(widget.playButton()->isEnabled());
    EXPECT_TRUE(widget.openFolderButton()->isEnabled());
    EXPECT_EQ(widget.castCardCount(), 2);
    EXPECT_TRUE(widget.linksLabel()->text().contains(QStringLiteral("https://www.imdb.com/title/tt1375666/")));
    EXPECT_TRUE(widget.linksLabel()->text().contains(QStringLiteral("https://www.themoviedb.org/movie/27205")));
    EXPECT_EQ(widget.detailsEdit()->toPlainText(), QStringLiteral("Container: mkv"));

    // Corrupt/missing poster falls back to placeholder and missing media disables Play.
    data.posterPath = tempDir.filePath(QStringLiteral("missing.png")).toStdString();
    data.primaryMediaPath = tempDir.filePath(QStringLiteral("missing.mkv")).toStdString();
    data.mediaFolderPath = tempDir.filePath(QStringLiteral("missing_dir")).toStdString();
    widget.setInspectorData(data);
    EXPECT_TRUE(widget.posterLabel()->pixmap().isNull());
    EXPECT_EQ(widget.posterLabel()->text(), QStringLiteral("No Poster"));
    EXPECT_FALSE(widget.playButton()->isEnabled());
    EXPECT_FALSE(widget.openFolderButton()->isEnabled());
}

TEST(FileManagerQtTest, VisualInspectorWidgetHandlesPixelSizedAppFontWithoutWarning) {
    struct FontGuard {
        QFont original{QApplication::font()};
        ~FontGuard() { QApplication::setFont(original); }
    } fontGuard{};

    static int sPointSizeWarnings{0};
    sPointSizeWarnings = 0;
    const QtMessageHandler prevHandler{qInstallMessageHandler(
        [](QtMsgType, const QMessageLogContext&, const QString& msg) {
            if (msg.contains(QStringLiteral("QFont::setPointSize"))) {
                ++sPointSizeWarnings;
            }
        })};
    struct HandlerGuard {
        QtMessageHandler prev{nullptr};
        ~HandlerGuard() { qInstallMessageHandler(prev); }
    } handlerGuard{prevHandler};

    QFont pixelFont{QApplication::font()};
    pixelFont.setPixelSize(12);
    QApplication::setFont(pixelFont);

    tfm::gui::VisualInspectorWidget widget{};
    tfm::media::InspectorViewData data{};
    data.heading = "Inception";
    data.castCards.push_back({"Leonardo DiCaprio", "Cobb", ""});
    widget.setInspectorData(data);

    EXPECT_EQ(sPointSizeWarnings, 0);
    const QList<QLabel*> labels{widget.findChildren<QLabel*>()};
    bool foundCastLabel{false};
    for (const QLabel* label : labels) {
        ASSERT_NE(label, nullptr);
        if (label->text() == QStringLiteral("Leonardo DiCaprio")) {
            foundCastLabel = true;
            EXPECT_EQ(label->font().pixelSize(), 11);
            EXPECT_EQ(label->font().pointSize(), -1);
        }
    }
    EXPECT_TRUE(foundCastLabel);
}


TEST(FileManagerQtTest, I18nManagerValidatesLocaleTagsFallsBackAndRetranslates) {
    // Valid locale tags.
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("en"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("el"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("de_DE"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("pt-BR"));
    EXPECT_TRUE(tfm::gui::I18nManager::isValidLocaleTag("system"));

    // Invalid / traversal / NUL / oversized tags rejected.
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag(""));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("../etc/passwd"));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("en/../../x"));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("en\\foo"));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag(std::string_view{"en\0x", 4U}));
    EXPECT_FALSE(tfm::gui::I18nManager::isValidLocaleTag("abcdefghijklmnopq"));

    ASSERT_GE(tfm::gui::I18nManager::availableLanguages().size(), 6);

    tfm::gui::I18nManager i18n{};
    QCoreApplication* app{QCoreApplication::instance()};
    ASSERT_NE(app, nullptr);

    // English uses source strings with no installed QTranslator.
    EXPECT_TRUE(i18n.applyLanguage(*app, "en"));
    EXPECT_FALSE(i18n.hasTranslator());
    EXPECT_EQ(i18n.activeLanguage(), "en");

    // Missing catalog ("zz") falls back cleanly to English.
    EXPECT_FALSE(i18n.applyLanguage(*app, "zz"));
    EXPECT_FALSE(i18n.hasTranslator());
    EXPECT_EQ(i18n.activeLanguage(), "en");

    // Invalid tag rejected cleanly without throwing or leaking state.
    EXPECT_FALSE(i18n.applyLanguage(*app, "../evil"));
    EXPECT_FALSE(i18n.hasTranslator());

    // Live QEvent::LanguageChange smoke check on MainWindow in offscreen mode.
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    MainWindow win{ctrl};
    QEvent langEv{QEvent::LanguageChange};
    QCoreApplication::sendEvent(&win, &langEv);
}


TEST(FileManagerQtTest, TvShowTreeModelExpandsHierarchyAndValidatesIndices) {
    tfm::qt::TvShowTreeModel model{};
    EXPECT_EQ(model.rowCount(), 0);
    EXPECT_FALSE(model.index(0, 0).isValid());
    EXPECT_EQ(model.nodeRefAt(QModelIndex{}).kind, tfm::qt::TvNodeKind::Invalid);

    tfm::media::TvShow show{};
    show.title = "Andor";
    show.year = tfm::media::ReleaseYear::create(2022U);
    show.status = "Continuing";

    tfm::media::Season s0{};
    s0.seasonNumber = 0U;
    tfm::media::Episode sp{};
    sp.seasonNumber = 0U;
    sp.episodeNumber = 1U;
    sp.title = "Bonus";
    s0.episodes.push_back(sp);

    tfm::media::Season s1{};
    s1.seasonNumber = 1U;
    tfm::media::Episode e1{};
    e1.seasonNumber = 1U;
    e1.episodeNumber = 1U;
    e1.title = "Kassa";
    e1.aired = "2022-09-21";
    e1.watched = true;
    tfm::media::MediaFile vf{};
    vf.relativePath = "ep1.mkv";
    vf.kind = tfm::file::MediaFileKind::Video;
    e1.files.push_back(vf);
    s1.episodes.push_back(e1);

    show.seasons = {s0, s1};
    model.setShows({show});

    ASSERT_EQ(model.rowCount(), 1);
    const QModelIndex showIdx{model.index(0, 0)};
    ASSERT_TRUE(showIdx.isValid());
    EXPECT_FALSE(model.parent(showIdx).isValid());
    EXPECT_EQ(model.nodeRefAt(showIdx).kind, tfm::qt::TvNodeKind::Show);
    EXPECT_EQ(model.data(model.index(0, tfm::qt::TvShowTreeModel::kColEpisodes)).toInt(), 2);

    ASSERT_EQ(model.rowCount(showIdx), 2);
    const QModelIndex s0Idx{model.index(0, 0, showIdx)};
    const QModelIndex s1Idx{model.index(1, 0, showIdx)};
    EXPECT_EQ(model.parent(s0Idx), showIdx);
    EXPECT_EQ(model.data(s0Idx).toString(), QStringLiteral("Specials"));
    EXPECT_EQ(model.data(s1Idx).toString(), QStringLiteral("Season 01"));

    const QModelIndex spIdx{model.index(0, 0, s0Idx)};
    EXPECT_EQ(model.parent(spIdx), s0Idx);
    EXPECT_EQ(model.data(model.index(0, tfm::qt::TvShowTreeModel::kColStatus, s0Idx)).toString(),
              QStringLiteral("Missing"));

    const QModelIndex e1Idx{model.index(0, 0, s1Idx)};
    const tfm::qt::TvNodeRef eRef{model.nodeRefAt(e1Idx)};
    EXPECT_EQ(eRef.kind, tfm::qt::TvNodeKind::Episode);
    EXPECT_EQ(eRef.showIdx, 0);
    EXPECT_EQ(eRef.seasonIdx, 1);
    EXPECT_EQ(eRef.epIdx, 0);
    EXPECT_EQ(model.data(e1Idx).toString(), QStringLiteral("S01E01 - Kassa"));
    EXPECT_EQ(model.data(model.index(0, tfm::qt::TvShowTreeModel::kColStatus, s1Idx)).toString(),
              QStringLiteral("Watched"));
}


TEST(FileManagerQtTest, MovieSetTreeModelAndControllerRenameDelete) {
    tfm::media::Movie m1{};
    m1.title = "The Matrix Reloaded";
    m1.year = tfm::media::ReleaseYear::create(2003U);
    m1.setName = "The Matrix Collection";
    m1.watched = false;

    tfm::media::Movie m2{};
    m2.title = "The Matrix";
    m2.year = tfm::media::ReleaseYear::create(1999U);
    m2.setName = "the matrix collection";
    m2.watched = true;

    tfm::media::Movie solo{};
    solo.title = "Blade Runner";

    tfm::qt::MovieSetTreeModel model{};
    EXPECT_EQ(model.rowCount(), 0);
    EXPECT_EQ(model.nodeRefAt(QModelIndex{}).kind, tfm::qt::SetNodeKind::Invalid);

    model.setMovies({m1, m2, solo});
    ASSERT_EQ(model.rowCount(), 1);

    const QModelIndex setIdx{model.index(0, 0)};
    EXPECT_EQ(model.nodeRefAt(setIdx).kind, tfm::qt::SetNodeKind::Set);
    EXPECT_EQ(model.data(model.index(0, tfm::qt::MovieSetTreeModel::kColTitle)).toString(),
              QStringLiteral("The Matrix Collection"));
    EXPECT_EQ(model.data(model.index(0, tfm::qt::MovieSetTreeModel::kColCount)).toInt(), 2);
    ASSERT_EQ(model.rowCount(setIdx), 2);

    const QModelIndex firstMovie{model.index(0, 0, setIdx)};
    EXPECT_EQ(model.parent(firstMovie), setIdx);
    EXPECT_EQ(model.data(firstMovie).toString(), QStringLiteral("The Matrix"));
    EXPECT_EQ(model.data(model.index(0, tfm::qt::MovieSetTreeModel::kColStatus, setIdx)).toString(),
              QStringLiteral("Watched"));

    // Invalid out-of-range index returns Invalid safely.
    EXPECT_FALSE(model.index(99, 0).isValid());
    EXPECT_FALSE(model.index(0, 99, setIdx).isValid());

    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.movieModel()->setMovies({m1, m2, solo});
    EXPECT_EQ(ctrl.renameMovieSet(QStringLiteral("the matrix collection"),
                                  QStringLiteral("Matrix Saga")), 2);
    EXPECT_EQ(ctrl.movieModel()->movies()[0].setName, "Matrix Saga");
    EXPECT_EQ(ctrl.movieModel()->movies()[1].setName, "Matrix Saga");
    EXPECT_EQ(ctrl.renameMovieSet(QString{}, QStringLiteral("X")), 0);

    // Deleting a set clears setName without removing any movie rows.
    EXPECT_EQ(ctrl.deleteMovieSet(QStringLiteral("matrix saga")), 2);
    ASSERT_EQ(ctrl.movieModel()->movies().size(), 3U);
    EXPECT_TRUE(ctrl.movieModel()->movies()[0].setName.empty());
    EXPECT_TRUE(ctrl.movieModel()->movies()[1].setName.empty());
}


TEST(FileManagerQtTest, MovieSetLockToggleAndMissingDetection) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};

    tfm::media::Movie m1{};
    m1.title = "The Matrix";
    m1.year = tfm::media::ReleaseYear::create(1999U);
    m1.setName = "The Matrix Collection";
    m1.externalIds.push_back({"603", tfm::media::ExternalProvider::Tmdb, true});
    ctrl.movieModel()->setMovies({m1});

    EXPECT_FALSE(ctrl.setMovieLocked(-1, true));
    EXPECT_FALSE(ctrl.setMovieLocked(5, true));
    EXPECT_TRUE(ctrl.setMovieLocked(0, true));
    EXPECT_TRUE(ctrl.movieModel()->movies()[0].lockData);

    tfm::qt::MovieSetTreeModel tree{};
    tree.setMovies(ctrl.movieModel()->movies());
    const QModelIndex setIdx{tree.index(0, 0)};
    EXPECT_EQ(tree.data(tree.index(0, tfm::qt::MovieSetTreeModel::kColStatus, setIdx)).toString(),
              QStringLiteral("Unwatched [Locked]"));

    EXPECT_TRUE(ctrl.setMovieLocked(0, false));
    EXPECT_FALSE(ctrl.movieModel()->movies()[0].lockData);

    tfm::media::Movie m2{};
    m2.title = "The Matrix Reloaded";
    m2.year = tfm::media::ReleaseYear::create(2003U);
    m2.externalIds.push_back({"604", tfm::media::ExternalProvider::Tmdb, true});
    const auto missing{ctrl.detectMissingSetMovies({m1, m2})};
    ASSERT_EQ(missing.size(), 1U);
    EXPECT_EQ(missing[0].title, "The Matrix Reloaded");
}


TEST(FileManagerQtTest, RenamePresetsRoundTripAndBuiltInProtection) {
    MockFileSystem fs{};
    FileManagerController ctrl{fs};
    ctrl.setDataDir(QStringLiteral("/qt_rp_cfg"));

    const auto initial{ctrl.renamePresets()};
    ASSERT_GE(initial.size(), 4U);
    EXPECT_FALSE(ctrl.deleteRenamePreset(QStringLiteral("Kodi Movie")));

    tfm::file::RenamerPreset custom{};
    custom.name = "My Plex Preset";
    custom.fileTemplate = "${title} (${year}) [${resolution}]";
    custom.cleanupEmptyDirs = true;
    ASSERT_TRUE(ctrl.saveRenamePreset(custom));

    const auto afterSave{ctrl.renamePresets()};
    EXPECT_EQ(afterSave.size(), initial.size() + 1U);
    ASSERT_TRUE(ctrl.deleteRenamePreset(QStringLiteral("my plex preset")));
    EXPECT_EQ(ctrl.renamePresets().size(), initial.size());
}

} // namespace
