/// @file ScanSettingsDialog.cpp
/// @brief Implementation of ScanSettingsDialog for client-side scan and media-grouping tuning.
#include "ScanSettingsDialog.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>

#include "EditorDelegates.h"
#include "FileTypes.h"

namespace tfm::gui {

namespace {

QSpinBox* makeOpsSpin(QWidget* parent) {
    auto owner{std::make_unique<QSpinBox>(parent)};
    QSpinBox* spin{owner.release()};
    spin->setRange(static_cast<int>(tfm::file::ScanSettings::kMinParallelOps),
                   static_cast<int>(tfm::file::ScanSettings::kMaxParallelOps));
    return spin;
}

QString joinCsv(const std::vector<std::string>& items) {
    QStringList list{};
    for (const std::string& s : items) {
        list.append(QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size())));
    }
    return list.join(QStringLiteral(", "));
}

std::vector<std::string> splitCsv(const QString& text) {
    std::vector<std::string> out{};
    const QStringList parts{text.split(',', Qt::SkipEmptyParts)};
    for (const QString& p : parts) {
        const QString trimmed{p.trimmed()};
        if (!trimmed.isEmpty()) {
            out.emplace_back(trimmed.toUtf8().constData());
        }
    }
    return out;
}

} // namespace

ScanSettingsDialog::ScanSettingsDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Scan & Media Grouping Settings"));
    resize(620, 600);
    setupUi();
    loadFromSettings(controller_.scanSettings());
    loadMediaSettings(controller_.mediaScanSettings());
    tfm::media::NfoDialect d{tfm::media::NfoDialect::Kodi};
    (void)tfm::media::NfoCodec::parseDialect(controller_.moviesConfig().nfoFormat, d);
    loadNfoDialect(d);
    loadNfoNamingPolicy(controller_.moviesConfig().toNfoNamingPolicy());
    setCacheActorThumbs(controller_.moviesConfig().cacheActorThumbs);
}

void ScanSettingsDialog::setupUi() {
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto tabsOwner{std::make_unique<QTabWidget>(this)};
    QTabWidget* tabs{tabsOwner.release()};
    root->addWidget(tabs, 1);

    // Tab 1: Performance & Comparison.
    auto tab1Owner{std::make_unique<QWidget>(tabs)};
    QWidget* tab1{tab1Owner.release()};
    auto tab1LayoutOwner{std::make_unique<QVBoxLayout>(tab1)};
    QVBoxLayout* tab1Layout{tab1LayoutOwner.release()};

    auto perfGroupOwner{std::make_unique<QGroupBox>(QStringLiteral("Parallel Traversal"), tab1)};
    QGroupBox* perfGroup{perfGroupOwner.release()};
    auto perfFormOwner{std::make_unique<QFormLayout>(perfGroup)};
    QFormLayout* perfForm{perfFormOwner.release()};

    auto modeOwner{std::make_unique<QComboBox>(perfGroup)};
    modeCombo_ = modeOwner.release();
    modeCombo_->addItem(QStringLiteral("Auto by Storage Type"));
    modeCombo_->addItem(QStringLiteral("Fixed Thread Count"));
    perfForm->addRow(QStringLiteral("Concurrency Mode:"), modeCombo_);

    fixedOpsSpin_ = makeOpsSpin(perfGroup);
    ssdOpsSpin_ = makeOpsSpin(perfGroup);
    hddOpsSpin_ = makeOpsSpin(perfGroup);
    netOpsSpin_ = makeOpsSpin(perfGroup);
    unkOpsSpin_ = makeOpsSpin(perfGroup);

    perfForm->addRow(QStringLiteral("Fixed Threads:"), fixedOpsSpin_);
    perfForm->addRow(QStringLiteral("Local SSD Default:"), ssdOpsSpin_);
    perfForm->addRow(QStringLiteral("Local HDD Default:"), hddOpsSpin_);
    perfForm->addRow(QStringLiteral("Network / SMB Default:"), netOpsSpin_);
    perfForm->addRow(QStringLiteral("Unknown Storage Default:"), unkOpsSpin_);

    auto tblOwner{std::make_unique<QTableWidget>(0, 3, perfGroup)};
    deviceTable_ = tblOwner.release();
    deviceTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Device Root"), QStringLiteral("Detected Type"), QStringLiteral("Parallel Ops")});
    deviceTable_->horizontalHeader()->setStretchLastSection(true);
    deviceTable_->setMaximumHeight(110);
    auto opsDelegate{std::make_unique<SpinBoxDelegate>(
        static_cast<int>(tfm::file::ScanSettings::kMinParallelOps),
        static_cast<int>(tfm::file::ScanSettings::kMaxParallelOps),
        deviceTable_)};
    deviceTable_->setItemDelegateForColumn(2, opsDelegate.release());
    perfForm->addRow(QStringLiteral("Per-Device Overrides:"), deviceTable_);
    tab1Layout->addWidget(perfGroup);

    auto cmpGroupOwner{std::make_unique<QGroupBox>(QStringLiteral("Comparison & Filters"), tab1)};
    QGroupBox* cmpGroup{cmpGroupOwner.release()};
    auto cmpFormOwner{std::make_unique<QFormLayout>(cmpGroup)};
    QFormLayout* cmpForm{cmpFormOwner.release()};

    auto cmpOwner{std::make_unique<QComboBox>(cmpGroup)};
    compareCombo_ = cmpOwner.release();
    compareCombo_->addItem(QStringLiteral("File Time and Size"));
    compareCombo_->addItem(QStringLiteral("File Size Only"));
    compareCombo_->addItem(QStringLiteral("File Content (SHA-256)"));
    cmpForm->addRow(QStringLiteral("Compare Variant:"), compareCombo_);

    auto tolOwner{std::make_unique<QSpinBox>(cmpGroup)};
    toleranceSpin_ = tolOwner.release();
    toleranceSpin_->setRange(0, static_cast<int>(tfm::file::ScanSettings::kMaxMtimeToleranceMs));
    toleranceSpin_->setSingleStep(500);
    toleranceSpin_->setSuffix(QStringLiteral(" ms"));
    cmpForm->addRow(QStringLiteral("Timestamp Tolerance:"), toleranceSpin_);

    auto symOwner{std::make_unique<QComboBox>(cmpGroup)};
    symlinkCombo_ = symOwner.release();
    symlinkCombo_->addItem(QStringLiteral("Skip Symlinks"));
    symlinkCombo_->addItem(QStringLiteral("Follow Direct"));
    cmpForm->addRow(QStringLiteral("Symlink Policy:"), symlinkCombo_);

    auto depthOwner{std::make_unique<QSpinBox>(cmpGroup)};
    maxDepthSpin_ = depthOwner.release();
    maxDepthSpin_->setRange(0, static_cast<int>(tfm::file::ScanSettings::kMaxDepthLimit));
    cmpForm->addRow(QStringLiteral("Max Depth:"), maxDepthSpin_);

    auto hiddenOwner{std::make_unique<QCheckBox>(QStringLiteral("Include hidden dot-files"), cmpGroup)};
    hiddenCheck_ = hiddenOwner.release();
    cmpForm->addRow(QStringLiteral("Hidden Files:"), hiddenCheck_);

    auto ignOwner{std::make_unique<QPlainTextEdit>(cmpGroup)};
    ignoreEdit_ = ignOwner.release();
    ignoreEdit_->setPlaceholderText(QStringLiteral("One glob per line (e.g. *.tmp)"));
    ignoreEdit_->setMaximumHeight(56);
    cmpForm->addRow(QStringLiteral("Ignore Globs:"), ignoreEdit_);
    tab1Layout->addWidget(cmpGroup);
    tabs->addTab(tab1, QStringLiteral("Parallel & Comparison"));

    // Tab 2: tinyMediaManager-style Media Grouping & Ignore Rules.
    auto tab2Owner{std::make_unique<QWidget>(tabs)};
    QWidget* tab2{tab2Owner.release()};
    auto tab2FormOwner{std::make_unique<QFormLayout>(tab2)};
    QFormLayout* tab2Form{tab2FormOwner.release()};

    auto makeCheck = [&](const QString& label) -> QCheckBox* {
        auto o{std::make_unique<QCheckBox>(label, tab2)};
        return o.release();
    };
    stackingCheck_ = makeCheck(QStringLiteral("Stack multi-part files (CD1/CD2, Part1/Part2)"));
    discFoldersCheck_ = makeCheck(QStringLiteral("Collapse BDMV / VIDEO_TS disc folders"));
    ignoreSamplesCheck_ = makeCheck(QStringLiteral("Ignore sample clips and sample/ folders"));
    parseNfoCheck_ = makeCheck(QStringLiteral("Auto-read NFO metadata during scan"));
    musicSidecarsCheck_ = makeCheck(QStringLiteral("Attach album cover, .lrc lyrics, .cue/.log"));
    probeOnScanCheck_ = makeCheck(QStringLiteral("Probe media info automatically during scan"));

    tab2Form->addRow(QStringLiteral("Stacking:"), stackingCheck_);
    tab2Form->addRow(QStringLiteral("Disc Folders:"), discFoldersCheck_);
    tab2Form->addRow(QStringLiteral("Samples:"), ignoreSamplesCheck_);
    tab2Form->addRow(QStringLiteral("NFO Hydration:"), parseNfoCheck_);
    tab2Form->addRow(QStringLiteral("Music Sidecars:"), musicSidecarsCheck_);
    tab2Form->addRow(QStringLiteral("Media Probing:"), probeOnScanCheck_);

    auto awOwner{std::make_unique<QCheckBox>(QStringLiteral("Enable OS Folder Auto-Watch"), tab2)};
    autoWatchCheck_ = awOwner.release();
    autoWatchCheck_->setChecked(controller_.autoWatchEnabled());
    tab2Form->addRow(QStringLiteral("Auto-Watch:"), autoWatchCheck_);

    auto awDebOwner{std::make_unique<QSpinBox>(tab2)};
    autoWatchDebounceSpin_ = awDebOwner.release();
    autoWatchDebounceSpin_->setRange(100, 60000);
    autoWatchDebounceSpin_->setSuffix(QStringLiteral(" ms"));
    autoWatchDebounceSpin_->setValue(static_cast<int>(controller_.autoWatchDebounceMs()));
    tab2Form->addRow(QStringLiteral("Auto-Watch Debounce:"), autoWatchDebounceSpin_);

    auto nfoOwner{std::make_unique<QComboBox>(tab2)};
    nfoDialectCombo_ = nfoOwner.release();
    nfoDialectCombo_->addItem(QStringLiteral("Kodi v17+ (kodi)"));
    nfoDialectCombo_->addItem(QStringLiteral("Kodi v16 Legacy (kodi-legacy)"));
    nfoDialectCombo_->addItem(QStringLiteral("Jellyfin / Emby (jellyfin)"));
    nfoDialectCombo_->addItem(QStringLiteral("Plex (plex)"));
    nfoDialectCombo_->addItem(QStringLiteral("MediaPortal (mediaportal)"));
    tab2Form->addRow(QStringLiteral("NFO Dialect:"), nfoDialectCombo_);

    nfoStemCheck_ = makeCheck(QStringLiteral("<stem>.nfo (movie filename)"));
    nfoMovieCheck_ = makeCheck(QStringLiteral("movie.nfo (generic root)"));
    nfoDiscCheck_ = makeCheck(QStringLiteral("Disc NFO (VIDEO_TS.nfo / index.nfo)"));
    nfoFolderCheck_ = makeCheck(QStringLiteral("<folder>.nfo (movie directory name)"));
    tab2Form->addRow(QStringLiteral("NFO Filenames:"), nfoStemCheck_);
    tab2Form->addRow(QString{}, nfoMovieCheck_);
    tab2Form->addRow(QString{}, nfoDiscCheck_);
    tab2Form->addRow(QString{}, nfoFolderCheck_);

    auto discPlaceOwner{std::make_unique<QComboBox>(tab2)};
    discPlacementCombo_ = discPlaceOwner.release();
    discPlacementCombo_->addItem(QStringLiteral("Inside VIDEO_TS / BDMV (Kodi)"));
    discPlacementCombo_->addItem(QStringLiteral("Movie Root Folder (Jellyfin/Plex)"));
    tab2Form->addRow(QStringLiteral("Disc NFO Placement:"), discPlacementCombo_);

    skipMultiMovieCheck_ = makeCheck(QStringLiteral("Skip movie.nfo in multi-movie folders"));
    tab2Form->addRow(QStringLiteral("Multi-Movie Guard:"), skipMultiMovieCheck_);

    cacheActorsCheck_ = makeCheck(QStringLiteral("Cache actor headshots locally (.actors/)"));
    tab2Form->addRow(QStringLiteral("Actor Headshots:"), cacheActorsCheck_);

    auto layoutOwner{std::make_unique<QComboBox>(tab2)};
    musicLayoutCombo_ = layoutOwner.release();
    musicLayoutCombo_->addItem(QStringLiteral("Auto"));
    musicLayoutCombo_->addItem(QStringLiteral("Artist / Album / Track"));
    musicLayoutCombo_->addItem(QStringLiteral("Album / Track"));
    musicLayoutCombo_->addItem(QStringLiteral("Flat Tracks"));
    tab2Form->addRow(QStringLiteral("Music Layout:"), musicLayoutCombo_);

    auto minVidOwner{std::make_unique<QSpinBox>(tab2)};
    minVideoMbSpin_ = minVidOwner.release();
    minVideoMbSpin_->setRange(0, 10240);
    minVideoMbSpin_->setSuffix(QStringLiteral(" MB"));
    tab2Form->addRow(QStringLiteral("Min Video Size:"), minVideoMbSpin_);

    auto minAudOwner{std::make_unique<QSpinBox>(tab2)};
    minAudioKbSpin_ = minAudOwner.release();
    minAudioKbSpin_->setRange(0, 102400);
    minAudioKbSpin_->setSuffix(QStringLiteral(" KB"));
    tab2Form->addRow(QStringLiteral("Min Audio Size:"), minAudioKbSpin_);

    auto makeLine = [&]() -> QLineEdit* {
        auto o{std::make_unique<QLineEdit>(tab2)};
        return o.release();
    };
    markerFilesEdit_ = makeLine();
    excludeFoldersEdit_ = makeLine();
    extrasFoldersEdit_ = makeLine();
    subsFoldersEdit_ = makeLine();
    trailersFoldersEdit_ = makeLine();
    artworkFoldersEdit_ = makeLine();
    cleanTokensEdit_ = makeLine();

    tab2Form->addRow(QStringLiteral("Ignore Marker Files:"), markerFilesEdit_);
    tab2Form->addRow(QStringLiteral("Exclude Folders:"), excludeFoldersEdit_);
    tab2Form->addRow(QStringLiteral("Extras Subfolders:"), extrasFoldersEdit_);
    tab2Form->addRow(QStringLiteral("Subtitle Subfolders:"), subsFoldersEdit_);
    tab2Form->addRow(QStringLiteral("Trailer Subfolders:"), trailersFoldersEdit_);
    tab2Form->addRow(QStringLiteral("Artwork Subfolders:"), artworkFoldersEdit_);
    tab2Form->addRow(QStringLiteral("Clean Title Tokens:"), cleanTokensEdit_);
    tabs->addTab(tab2, QStringLiteral("Media Grouping"));

    // Tab 3: Embedded HTTP REST API Server.
    auto tab3Owner{std::make_unique<QWidget>(tabs)};
    QWidget* tab3{tab3Owner.release()};
    auto tab3LayoutOwner{std::make_unique<QVBoxLayout>(tab3)};
    QVBoxLayout* tab3Layout{tab3LayoutOwner.release()};

    auto apiGroupOwner{std::make_unique<QGroupBox>(QStringLiteral("HTTP REST API Server"), tab3)};
    QGroupBox* apiGroup{apiGroupOwner.release()};
    auto apiFormOwner{std::make_unique<QFormLayout>(apiGroup)};
    QFormLayout* apiForm{apiFormOwner.release()};

    auto apiCheckOwner{std::make_unique<QCheckBox>(QStringLiteral("Enable HTTP REST API Server"), apiGroup)};
    apiEnabledCheck_ = apiCheckOwner.release();
    apiEnabledCheck_->setChecked(controller_.isApiServerRunning());
    apiForm->addRow(QStringLiteral("Server:"), apiEnabledCheck_);

    auto apiHostOwner{std::make_unique<QLineEdit>(QStringLiteral("127.0.0.1"), apiGroup)};
    apiHostEdit_ = apiHostOwner.release();
    apiHostEdit_->setPlaceholderText(QStringLiteral("127.0.0.1 or ::1"));
    apiForm->addRow(QStringLiteral("Bind Host:"), apiHostEdit_);

    auto apiPortOwner{std::make_unique<QSpinBox>(apiGroup)};
    apiPortSpin_ = apiPortOwner.release();
    apiPortSpin_->setRange(0, 65535);
    apiPortSpin_->setValue(controller_.isApiServerRunning()
                               ? static_cast<int>(controller_.apiServerPort())
                               : 7878);
    apiForm->addRow(QStringLiteral("Port:"), apiPortSpin_);

    auto apiKeyOwner{std::make_unique<QLineEdit>(apiGroup)};
    apiKeyEdit_ = apiKeyOwner.release();
    apiKeyEdit_->setEchoMode(QLineEdit::Password);
    apiKeyEdit_->setPlaceholderText(QStringLiteral("Required (fails closed when empty)"));
    apiForm->addRow(QStringLiteral("API Key:"), apiKeyEdit_);

    auto apiStatusOwner{std::make_unique<QLabel>(
        controller_.isApiServerRunning()
            ? QStringLiteral("Running on port %1").arg(controller_.apiServerPort())
            : QStringLiteral("Stopped"),
        apiGroup)};
    apiStatusLabel_ = apiStatusOwner.release();
    apiForm->addRow(QStringLiteral("Status:"), apiStatusLabel_);

    tab3Layout->addWidget(apiGroup);
    tab3Layout->addStretch(1);
    tabs->addTab(tab3, QStringLiteral("REST API"));

    // Action buttons.
    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    auto resetOwner{std::make_unique<QPushButton>(QStringLiteral("Reset Defaults"), this)};
    QPushButton* resetBtn{resetOwner.release()};
    auto cancelOwner{std::make_unique<QPushButton>(QStringLiteral("Cancel"), this)};
    QPushButton* cancelBtn{cancelOwner.release()};
    auto okOwner{std::make_unique<QPushButton>(QStringLiteral("Apply"), this)};
    QPushButton* okBtn{okOwner.release()};
    okBtn->setDefault(true);

    btnRow->addWidget(resetBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(resetBtn, &QPushButton::clicked, this, &ScanSettingsDialog::resetDefaults);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &ScanSettingsDialog::applyAndAccept);
}

void ScanSettingsDialog::populateDeviceTable(const tfm::file::ScanSettings& settings) {
    deviceTable_->setRowCount(0);
    const std::vector<tfm::file::DeviceRootInfo> devices{controller_.detectedDevices()};
    for (const tfm::file::DeviceRootInfo& dev : devices) {
        const int row{deviceTable_->rowCount()};
        deviceTable_->insertRow(row);

        auto idItemOwner{std::make_unique<QTableWidgetItem>(QString::fromUtf8(dev.deviceId.c_str()))};
        QTableWidgetItem* idItem{idItemOwner.release()};
        idItem->setFlags(idItem->flags() & ~Qt::ItemIsEditable);
        deviceTable_->setItem(row, 0, idItem);

        const std::string_view kindSv{tfm::file::storageKindName(dev.storageKind)};
        auto kindItemOwner{std::make_unique<QTableWidgetItem>(
            QString::fromUtf8(kindSv.data(), static_cast<int>(kindSv.size())))};
        QTableWidgetItem* kindItem{kindItemOwner.release()};
        kindItem->setFlags(kindItem->flags() & ~Qt::ItemIsEditable);
        deviceTable_->setItem(row, 1, kindItem);

        const int opsVal{static_cast<int>(settings.resolveOpsForDevice(dev))};
        auto opsItemOwner{std::make_unique<QTableWidgetItem>()};
        QTableWidgetItem* opsItem{opsItemOwner.release()};
        opsItem->setData(Qt::EditRole, opsVal);
        opsItem->setData(Qt::DisplayRole, QString::number(opsVal));
        deviceTable_->setItem(row, 2, opsItem);
    }
}

void ScanSettingsDialog::loadFromSettings(const tfm::file::ScanSettings& settings) {
    modeCombo_->setCurrentIndex(
        (settings.concurrencyMode == tfm::file::ConcurrencyMode::Fixed) ? 1 : 0);
    fixedOpsSpin_->setValue(static_cast<int>(settings.fixedParallelOps));
    ssdOpsSpin_->setValue(static_cast<int>(settings.ssdParallelOps));
    hddOpsSpin_->setValue(static_cast<int>(settings.hddParallelOps));
    netOpsSpin_->setValue(static_cast<int>(settings.networkParallelOps));
    unkOpsSpin_->setValue(static_cast<int>(settings.unknownParallelOps));

    int cmpIdx{0};
    if (settings.compareVariant == tfm::file::CompareVariant::FileSize) {
        cmpIdx = 1;
    } else if (settings.compareVariant == tfm::file::CompareVariant::FileContent) {
        cmpIdx = 2;
    }
    compareCombo_->setCurrentIndex(cmpIdx);
    toleranceSpin_->setValue(static_cast<int>(settings.mtimeToleranceMs));
    symlinkCombo_->setCurrentIndex(
        (settings.symlinkPolicy == tfm::file::SymlinkPolicy::FollowDirect) ? 1 : 0);
    maxDepthSpin_->setValue(static_cast<int>(settings.maxDepth));
    hiddenCheck_->setChecked(settings.includeHidden);

    QStringList lines{};
    for (const std::string& g : settings.ignoreGlobs) {
        lines.append(QString::fromUtf8(g.c_str()));
    }
    ignoreEdit_->setPlainText(lines.join(QStringLiteral("\n")));
    markerFilesEdit_->setText(joinCsv(settings.ignoreMarkerFiles));
    excludeFoldersEdit_->setText(joinCsv(settings.excludeFolderNames));

    populateDeviceTable(settings);
}

void ScanSettingsDialog::loadMediaSettings(const tfm::media::MediaScanSettings& settings) {
    stackingCheck_->setChecked(settings.enableStacking);
    discFoldersCheck_->setChecked(settings.detectDiscFolders);
    ignoreSamplesCheck_->setChecked(settings.ignoreSamples);
    parseNfoCheck_->setChecked(settings.parseNfoOnScan);
    musicSidecarsCheck_->setChecked(settings.attachMusicSidecars);
    probeOnScanCheck_->setChecked(settings.probeMediaOnScan);

    int layoutIdx{0};
    if (settings.musicLayout == tfm::media::MusicLayoutMode::ArtistAlbumTrack) {
        layoutIdx = 1;
    } else if (settings.musicLayout == tfm::media::MusicLayoutMode::AlbumTrack) {
        layoutIdx = 2;
    } else if (settings.musicLayout == tfm::media::MusicLayoutMode::FlatTracks) {
        layoutIdx = 3;
    }
    musicLayoutCombo_->setCurrentIndex(layoutIdx);
    minVideoMbSpin_->setValue(static_cast<int>(settings.minVideoSizeBytes / (1024ULL * 1024ULL)));
    minAudioKbSpin_->setValue(static_cast<int>(settings.minAudioSizeBytes / 1024ULL));

    extrasFoldersEdit_->setText(joinCsv(settings.extrasFolderNames));
    subsFoldersEdit_->setText(joinCsv(settings.subtitleFolderNames));
    trailersFoldersEdit_->setText(joinCsv(settings.trailerFolderNames));
    artworkFoldersEdit_->setText(joinCsv(settings.artworkFolderNames));
    cleanTokensEdit_->setText(joinCsv(settings.cleanTitleTokens));
}

tfm::file::ScanSettings ScanSettingsDialog::currentSettings() const {
    tfm::file::ScanSettings out{};
    out.concurrencyMode = (modeCombo_->currentIndex() == 1)
        ? tfm::file::ConcurrencyMode::Fixed
        : tfm::file::ConcurrencyMode::AutoByDevice;
    out.fixedParallelOps = static_cast<std::uint32_t>(fixedOpsSpin_->value());
    out.ssdParallelOps = static_cast<std::uint32_t>(ssdOpsSpin_->value());
    out.hddParallelOps = static_cast<std::uint32_t>(hddOpsSpin_->value());
    out.networkParallelOps = static_cast<std::uint32_t>(netOpsSpin_->value());
    out.unknownParallelOps = static_cast<std::uint32_t>(unkOpsSpin_->value());

    if (compareCombo_->currentIndex() == 1) {
        out.compareVariant = tfm::file::CompareVariant::FileSize;
    } else if (compareCombo_->currentIndex() == 2) {
        out.compareVariant = tfm::file::CompareVariant::FileContent;
    } else {
        out.compareVariant = tfm::file::CompareVariant::FileTimeAndSize;
    }

    out.mtimeToleranceMs = static_cast<std::int64_t>(toleranceSpin_->value());
    out.symlinkPolicy = (symlinkCombo_->currentIndex() == 1)
        ? tfm::file::SymlinkPolicy::FollowDirect
        : tfm::file::SymlinkPolicy::Skip;
    out.maxDepth = static_cast<std::size_t>(maxDepthSpin_->value());
    out.includeHidden = hiddenCheck_->isChecked();

    const QStringList lines{ignoreEdit_->toPlainText().split('\n', Qt::SkipEmptyParts)};
    for (const QString& line : lines) {
        const QString trimmed{line.trimmed()};
        if (!trimmed.isEmpty()) {
            out.ignoreGlobs.emplace_back(trimmed.toUtf8().constData());
        }
    }
    out.ignoreMarkerFiles = splitCsv(markerFilesEdit_->text());
    out.excludeFolderNames = splitCsv(excludeFoldersEdit_->text());

    for (int row{0}; row < deviceTable_->rowCount(); ++row) {
        const QTableWidgetItem* idItem{deviceTable_->item(row, 0)};
        const QTableWidgetItem* opsItem{deviceTable_->item(row, 2)};
        if (idItem != nullptr && opsItem != nullptr) {
            const std::string devId{idItem->text().toUtf8().constData()};
            bool ok{false};
            const int opsVal{opsItem->data(Qt::EditRole).toInt(&ok)};
            if (ok && (opsVal >= static_cast<int>(tfm::file::ScanSettings::kMinParallelOps))) {
                (void)out.setDeviceOverride(devId, static_cast<std::uint32_t>(opsVal));
            }
        }
    }
    return out;
}

tfm::media::MediaScanSettings ScanSettingsDialog::currentMediaSettings() const {
    tfm::media::MediaScanSettings out{};
    out.enableStacking = stackingCheck_->isChecked();
    out.detectDiscFolders = discFoldersCheck_->isChecked();
    out.ignoreSamples = ignoreSamplesCheck_->isChecked();
    out.parseNfoOnScan = parseNfoCheck_->isChecked();
    out.attachMusicSidecars = musicSidecarsCheck_->isChecked();
    out.probeMediaOnScan = probeOnScanCheck_->isChecked();

    if (musicLayoutCombo_->currentIndex() == 1) {
        out.musicLayout = tfm::media::MusicLayoutMode::ArtistAlbumTrack;
    } else if (musicLayoutCombo_->currentIndex() == 2) {
        out.musicLayout = tfm::media::MusicLayoutMode::AlbumTrack;
    } else if (musicLayoutCombo_->currentIndex() == 3) {
        out.musicLayout = tfm::media::MusicLayoutMode::FlatTracks;
    } else {
        out.musicLayout = tfm::media::MusicLayoutMode::Auto;
    }

    constexpr std::uint64_t kBytesPerKib{1024U};
    out.minVideoSizeBytes = static_cast<std::uint64_t>(minVideoMbSpin_->value()) * kBytesPerKib * kBytesPerKib;
    out.minAudioSizeBytes = static_cast<std::uint64_t>(minAudioKbSpin_->value()) * kBytesPerKib;
    out.extrasFolderNames = splitCsv(extrasFoldersEdit_->text());
    out.subtitleFolderNames = splitCsv(subsFoldersEdit_->text());
    out.trailerFolderNames = splitCsv(trailersFoldersEdit_->text());
    out.artworkFolderNames = splitCsv(artworkFoldersEdit_->text());
    out.cleanTitleTokens = splitCsv(cleanTokensEdit_->text());
    return out;
}

tfm::media::NfoDialect ScanSettingsDialog::currentNfoDialect() const {
    const int idx{(nfoDialectCombo_ != nullptr) ? nfoDialectCombo_->currentIndex() : 0};
    if (idx == 1) {
        return tfm::media::NfoDialect::KodiLegacy;
    }
    if (idx == 2) {
        return tfm::media::NfoDialect::Jellyfin;
    }
    if (idx == 3) {
        return tfm::media::NfoDialect::Plex;
    }
    if (idx == 4) {
        return tfm::media::NfoDialect::MediaPortal;
    }
    return tfm::media::NfoDialect::Kodi;
}

void ScanSettingsDialog::loadNfoDialect(tfm::media::NfoDialect dialect) {
    if (nfoDialectCombo_ == nullptr) {
        return;
    }
    int idx{0};
    if (dialect == tfm::media::NfoDialect::KodiLegacy) {
        idx = 1;
    } else if (dialect == tfm::media::NfoDialect::Jellyfin) {
        idx = 2;
    } else if (dialect == tfm::media::NfoDialect::Plex) {
        idx = 3;
    } else if (dialect == tfm::media::NfoDialect::MediaPortal) {
        idx = 4;
    }
    nfoDialectCombo_->setCurrentIndex(idx);
}

tfm::media::NfoNamingPolicy ScanSettingsDialog::currentNfoNamingPolicy() const {
    tfm::media::NfoNamingPolicy pol{};
    pol.movieFilenames.clear();
    if (nfoStemCheck_ != nullptr && nfoStemCheck_->isChecked()) {
        pol.movieFilenames.push_back(tfm::media::MovieNfoFilename::FilenameNfo);
    }
    if (nfoMovieCheck_ != nullptr && nfoMovieCheck_->isChecked()) {
        pol.movieFilenames.push_back(tfm::media::MovieNfoFilename::MovieNfo);
    }
    if (nfoDiscCheck_ != nullptr && nfoDiscCheck_->isChecked()) {
        pol.movieFilenames.push_back(tfm::media::MovieNfoFilename::DiscFolderNfo);
    }
    if (nfoFolderCheck_ != nullptr && nfoFolderCheck_->isChecked()) {
        pol.movieFilenames.push_back(tfm::media::MovieNfoFilename::DirectoryNfo);
    }
    if (pol.movieFilenames.empty()) {
        pol.movieFilenames.push_back(tfm::media::MovieNfoFilename::FilenameNfo);
    }
    pol.discPlacement = (discPlacementCombo_ != nullptr && discPlacementCombo_->currentIndex() == 1)
                            ? tfm::media::DiscNfoPlacement::MovieRoot
                            : tfm::media::DiscNfoPlacement::DiscSubfolder;
    pol.skipGenericForMultiMovieDir =
        (skipMultiMovieCheck_ == nullptr) || skipMultiMovieCheck_->isChecked();
    return pol;
}

void ScanSettingsDialog::loadNfoNamingPolicy(const tfm::media::NfoNamingPolicy& policy) {
    bool hasStem{false};
    bool hasMovie{false};
    bool hasDisc{false};
    bool hasFolder{false};
    for (const tfm::media::MovieNfoFilename kind : policy.movieFilenames) {
        if (kind == tfm::media::MovieNfoFilename::FilenameNfo) {
            hasStem = true;
        } else if (kind == tfm::media::MovieNfoFilename::MovieNfo) {
            hasMovie = true;
        } else if (kind == tfm::media::MovieNfoFilename::DiscFolderNfo) {
            hasDisc = true;
        } else if (kind == tfm::media::MovieNfoFilename::DirectoryNfo) {
            hasFolder = true;
        }
    }
    if (nfoStemCheck_ != nullptr) {
        nfoStemCheck_->setChecked(hasStem);
    }
    if (nfoMovieCheck_ != nullptr) {
        nfoMovieCheck_->setChecked(hasMovie);
    }
    if (nfoDiscCheck_ != nullptr) {
        nfoDiscCheck_->setChecked(hasDisc);
    }
    if (nfoFolderCheck_ != nullptr) {
        nfoFolderCheck_->setChecked(hasFolder);
    }
    if (discPlacementCombo_ != nullptr) {
        discPlacementCombo_->setCurrentIndex(
            (policy.discPlacement == tfm::media::DiscNfoPlacement::MovieRoot) ? 1 : 0);
    }
    if (skipMultiMovieCheck_ != nullptr) {
        skipMultiMovieCheck_->setChecked(policy.skipGenericForMultiMovieDir);
    }
}

bool ScanSettingsDialog::cacheActorThumbs() const {
    return (cacheActorsCheck_ != nullptr) && cacheActorsCheck_->isChecked();
}

void ScanSettingsDialog::setCacheActorThumbs(bool enabled) {
    if (cacheActorsCheck_ != nullptr) {
        cacheActorsCheck_->setChecked(enabled);
    }
}

bool ScanSettingsDialog::autoWatchEnabled() const {
    return (autoWatchCheck_ != nullptr) && autoWatchCheck_->isChecked();
}

std::uint32_t ScanSettingsDialog::autoWatchDebounceMs() const {
    return (autoWatchDebounceSpin_ != nullptr)
               ? static_cast<std::uint32_t>(autoWatchDebounceSpin_->value())
               : 3000U;
}

void ScanSettingsDialog::setAutoWatchOptions(bool enabled, std::uint32_t debounceMs) {
    if (autoWatchCheck_ != nullptr) {
        autoWatchCheck_->setChecked(enabled);
    }
    if (autoWatchDebounceSpin_ != nullptr) {
        autoWatchDebounceSpin_->setValue(static_cast<int>(debounceMs < 100U ? 100U : debounceMs));
    }
}

bool ScanSettingsDialog::apiEnabled() const {
    return (apiEnabledCheck_ != nullptr) && apiEnabledCheck_->isChecked();
}

QString ScanSettingsDialog::apiHost() const {
    return (apiHostEdit_ != nullptr) ? apiHostEdit_->text().trimmed() : QStringLiteral("127.0.0.1");
}

std::uint16_t ScanSettingsDialog::apiPort() const {
    return (apiPortSpin_ != nullptr) ? static_cast<std::uint16_t>(apiPortSpin_->value())
                                     : static_cast<std::uint16_t>(7878U);
}

QString ScanSettingsDialog::apiKey() const {
    return (apiKeyEdit_ != nullptr) ? apiKeyEdit_->text() : QString{};
}

void ScanSettingsDialog::setApiOptions(bool enabled,
                                       const QString& host,
                                       std::uint16_t port,
                                       const QString& key) {
    if (apiEnabledCheck_ != nullptr) {
        apiEnabledCheck_->setChecked(enabled);
    }
    if (apiHostEdit_ != nullptr) {
        apiHostEdit_->setText(host);
    }
    if (apiPortSpin_ != nullptr) {
        apiPortSpin_->setValue(static_cast<int>(port));
    }
    if (apiKeyEdit_ != nullptr) {
        apiKeyEdit_->setText(key);
    }
}

void ScanSettingsDialog::applyAndAccept() {
    controller_.updateScanSettings(currentSettings());
    controller_.updateMediaScanSettings(currentMediaSettings());
    controller_.setAutoWatchDebounceMs(autoWatchDebounceMs());
    controller_.setAutoWatchEnabled(autoWatchEnabled());
    const std::string slug{tfm::media::NfoCodec::dialectSlug(currentNfoDialect())};
    const tfm::media::NfoNamingPolicy pol{currentNfoNamingPolicy()};
    tfm::media::MoviesConfig mCfg{controller_.moviesConfig()};
    mCfg.nfoFormat = slug;
    mCfg.nfoFilenames.clear();
    for (const tfm::media::MovieNfoFilename kind : pol.movieFilenames) {
        mCfg.nfoFilenames.emplace_back(tfm::media::NfoNamingPolicy::filenameSlug(kind));
    }
    if (!mCfg.nfoFilenames.empty()) {
        mCfg.nfoFilename = mCfg.nfoFilenames.front();
    }
    mCfg.discNfoPlacement = std::string{tfm::media::NfoNamingPolicy::placementSlug(pol.discPlacement)};
    mCfg.skipGenericNfoMultiMovie = pol.skipGenericForMultiMovieDir;
    mCfg.cacheActorThumbs = cacheActorThumbs();
    controller_.updateMoviesConfig(mCfg);
    tfm::media::TvShowsConfig tCfg{controller_.tvShowsConfig()};
    tCfg.nfoFormat = slug;
    tCfg.cacheActorThumbs = cacheActorThumbs();
    controller_.updateTvShowsConfig(tCfg);

    if (apiEnabled()) {
        tfm::media::HttpServerConfig apiCfg{};
        apiCfg.host = apiHost().isEmpty() ? std::string{"127.0.0.1"}
                                          : apiHost().toUtf8().toStdString();
        apiCfg.port = apiPort();
        const bool started{controller_.startApiServer(apiCfg, apiKey())};
        if (apiStatusLabel_ != nullptr) {
            apiStatusLabel_->setText(
                started ? QStringLiteral("Running on port %1").arg(controller_.apiServerPort())
                        : QStringLiteral("Failed (API key required or bind error)"));
        }
    } else {
        controller_.stopApiServer();
        if (apiStatusLabel_ != nullptr) {
            apiStatusLabel_->setText(QStringLiteral("Stopped"));
        }
    }
    accept();
}

void ScanSettingsDialog::resetDefaults() {
    loadFromSettings(tfm::file::ScanSettings{});
    loadMediaSettings(tfm::media::MediaScanSettings{});
    loadNfoDialect(tfm::media::NfoDialect::Kodi);
    loadNfoNamingPolicy(tfm::media::NfoNamingPolicy{});
    setCacheActorThumbs(false);
    setAutoWatchOptions(false, 3000U);
    setApiOptions(false, QStringLiteral("127.0.0.1"), 7878U, QString{});
}

} // namespace tfm::gui
