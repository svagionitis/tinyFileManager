/// @file ScraperSettingsDialog.cpp
/// @brief Tabbed Qt6 dialog for common per-module ScrapeSettings and per-provider ScraperConfig.
#include "ScraperSettingsDialog.h"

#include <cstddef>
#include <cstdint>

#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStringList>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>

#include "FileManagerController.h"
#include "ModuleConfigs.h"
#include "ScraperDoctor.h"
#include "ScraperTypes.h"

namespace tfm::qt {

namespace {

struct FieldEntry final {
    const char* key;
    const char* label;
};

// Matches canonical keys in MetadataMerge.cpp (ScrapeFieldMask::setByKey).
constexpr FieldEntry kScrapeFields[]{
    {"title", "Title"},
    {"originalTitle", "Original Title"},
    {"sortTitle", "Sort Title"},
    {"tagline", "Tagline"},
    {"plot", "Plot"},
    {"year", "Year"},
    {"runtime", "Runtime"},
    {"ratings", "Ratings"},
    {"externalIds", "External IDs"},
    {"genres", "Genres"},
    {"tags", "Tags"},
    {"directors", "Directors"},
    {"cast", "Cast"},
    {"artwork", "Artwork"},
    {"setName", "Movie Set"},
    {"status", "Status"},
    {"artistName", "Artist"},
    {"albumTitle", "Album"},
    {"lyrics", "Lyrics"},
    {"trackNumber", "Track #"},
    {"certification", "Certification"},
    {"studios", "Studios"},
    {"countries", "Countries"},
    {"spokenLanguages", "Spoken Languages"},
    {"premiered", "Premiered"},
    {"writers", "Writers"},
    {"producers", "Producers"},
    {"trailerUrl", "Trailer URL"},
    {"top250", "Top 250"},
};

[[nodiscard]] std::vector<std::string> splitCsv(const QString& text) {
    std::vector<std::string> out{};
    std::set<std::string> seen{};
    const QStringList parts{text.split(QLatin1Char(','))};
    for (const QString& part : parts) {
        const std::string trimmed{part.trimmed().toStdString()};
        if (trimmed.empty() || !seen.insert(trimmed).second) {
            continue;
        }
        out.push_back(trimmed);
    }
    return out;
}

[[nodiscard]] QString joinCsv(const std::vector<std::string>& items) {
    QStringList parts{};
    parts.reserve(static_cast<qsizetype>(items.size()));
    for (const std::string& item : items) {
        parts.push_back(QString::fromStdString(item));
    }
    return parts.join(QStringLiteral(", "));
}

} // namespace

ScraperSettingsDialog::ScraperSettingsDialog(FileManagerController& controller, QWidget* parent)
    : QDialog{parent}
    , controller_{controller} {
    setWindowTitle(tr("Scraper Settings"));
    resize(780, 560);

    auto* root{new QVBoxLayout{this}};

    tabs_ = new QTabWidget{this};
    tabs_->setObjectName(QStringLiteral("scraperSettingsTabs"));
    tabs_->addTab(buildCommonTab(), tr("Common"));
    tabs_->addTab(buildProvidersTab(), tr("Providers"));
    tabs_->addTab(buildDoctorTab(), tr("Doctor"));
    tabs_->addTab(buildPinsRetryTab(), tr("Pins && Retry"));
    tabs_->addTab(buildHttpLogTab(), tr("HTTP Log"));
    root->addWidget(tabs_, 1);
    connect(&controller_, &FileManagerController::httpLogRecorded,
            this, &ScraperSettingsDialog::onHttpLogRecorded);

    auto* btnRow{new QHBoxLayout{}};
    auto* resetBtn{new QPushButton{tr("Reset to Defaults"), this}};
    resetBtn->setObjectName(QStringLiteral("scraperResetBtn"));
    healthBtn_ = new QPushButton{tr("Check Health"), this};
    healthBtn_->setObjectName(QStringLiteral("scraperHealthBtn"));
    healthStatusLabel_ = new QLabel{this};
    healthStatusLabel_->setObjectName(QStringLiteral("scraperHealthLabel"));
    auto* saveBtn{new QPushButton{tr("Save"), this}};
    saveBtn->setObjectName(QStringLiteral("scraperSaveBtn"));
    auto* closeBtn{new QPushButton{tr("Close"), this}};
    btnRow->addWidget(resetBtn);
    btnRow->addWidget(healthBtn_);
    btnRow->addWidget(healthStatusLabel_, 1);
    btnRow->addWidget(saveBtn);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(moduleCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ScraperSettingsDialog::onModuleChanged);
    connect(providerList_, &QListWidget::currentRowChanged,
            this, &ScraperSettingsDialog::onProviderChanged);
    connect(healthBtn_, &QPushButton::clicked,
            this, &ScraperSettingsDialog::onCheckHealthClicked);
    connect(&controller_, &FileManagerController::scraperDoctorCompleted,
            this, &ScraperSettingsDialog::onDoctorCompleted);
    connect(saveBtn, &QPushButton::clicked, this, &ScraperSettingsDialog::onSaveClicked);
    connect(resetBtn, &QPushButton::clicked, this, &ScraperSettingsDialog::onResetClicked);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    loadCommon(0);
    if (providerList_->count() > 0) {
        providerList_->setCurrentRow(0);
    }
}

QWidget* ScraperSettingsDialog::buildCommonTab() {
    auto* scroll{new QScrollArea{this}};
    scroll->setWidgetResizable(true);
    auto* container{new QWidget{scroll}};
    auto* layout{new QVBoxLayout{container}};

    auto* moduleRow{new QHBoxLayout{}};
    moduleRow->addWidget(new QLabel{tr("Module:"), container});
    moduleCombo_ = new QComboBox{container};
    moduleCombo_->setObjectName(QStringLiteral("commonModuleCombo"));
    moduleCombo_->addItems({tr("Movies"), tr("TV Shows"), tr("Music")});
    moduleRow->addWidget(moduleCombo_);
    moduleRow->addStretch(1);
    layout->addLayout(moduleRow);

    auto* provGroup{new QGroupBox{tr("Providers"), container}};
    auto* provForm{new QFormLayout{provGroup}};
    preferredCombo_ = new QComboBox{provGroup};
    preferredCombo_->setObjectName(QStringLiteral("commonPreferredCombo"));
    preferredCombo_->addItem(QString{});
    preferredCombo_->addItems(controller_.allScraperIds());
    fallbackEdit_ = new QLineEdit{provGroup};
    fallbackEdit_->setObjectName(QStringLiteral("commonFallbackEdit"));
    fallbackEdit_->setPlaceholderText(tr("Comma-separated IDs (e.g. omdb, imdb)"));
    artworkEdit_ = new QLineEdit{provGroup};
    artworkEdit_->setObjectName(QStringLiteral("commonArtworkEdit"));
    subtitleEdit_ = new QLineEdit{provGroup};
    subtitleEdit_->setObjectName(QStringLiteral("commonSubtitleEdit"));
    trailerEdit_ = new QLineEdit{provGroup};
    trailerEdit_->setObjectName(QStringLiteral("commonTrailerEdit"));
    provForm->addRow(tr("Preferred Scraper"), preferredCombo_);
    provForm->addRow(tr("Fallback Scrapers"), fallbackEdit_);
    provForm->addRow(tr("Artwork Scrapers"), artworkEdit_);
    provForm->addRow(tr("Subtitle Scrapers"), subtitleEdit_);
    provForm->addRow(tr("Trailer Scrapers"), trailerEdit_);
    layout->addWidget(provGroup);

    auto* locGroup{new QGroupBox{tr("Localization & Matching"), container}};
    auto* locForm{new QFormLayout{locGroup}};
    languageCombo_ = new QComboBox{locGroup};
    languageCombo_->setObjectName(QStringLiteral("commonLanguageCombo"));
    languageCombo_->setEditable(true);
    languageCombo_->addItems({QStringLiteral("en"), QStringLiteral("de"), QStringLiteral("fr"),
                              QStringLiteral("es"), QStringLiteral("it"), QStringLiteral("ja"),
                              QStringLiteral("el")});
    certCountryEdit_ = new QLineEdit{locGroup};
    certCountryEdit_->setObjectName(QStringLiteral("commonCertCountryEdit"));
    certCountryEdit_->setPlaceholderText(QStringLiteral("US"));
    relCountryEdit_ = new QLineEdit{locGroup};
    relCountryEdit_->setObjectName(QStringLiteral("commonReleaseCountryEdit"));
    relCountryEdit_->setPlaceholderText(tr("Optional ISO 3166-1 alpha-2"));
    minScoreSpin_ = new QDoubleSpinBox{locGroup};
    minScoreSpin_->setObjectName(QStringLiteral("commonMinScoreSpin"));
    minScoreSpin_->setRange(0.0, 1.0);
    minScoreSpin_->setSingleStep(0.05);
    minScoreSpin_->setDecimals(2);
    enableFallbackChk_ = new QCheckBox{tr("Enable fallback scrapers"), locGroup};
    enableFallbackChk_->setObjectName(QStringLiteral("commonEnableFallbackChk"));
    overwriteCombo_ = new QComboBox{locGroup};
    overwriteCombo_->setObjectName(QStringLiteral("commonOverwriteCombo"));
    overwriteCombo_->addItem(tr("Keep Existing (Fill Empty Only)"),
                             static_cast<int>(tfm::media::ScrapeOverwritePolicy::KeepExisting));
    overwriteCombo_->addItem(tr("Overwrite Selected Fields"),
                             static_cast<int>(tfm::media::ScrapeOverwritePolicy::OverwriteSelected));
    overwriteCombo_->addItem(tr("Force Overwrite All"),
                             static_cast<int>(tfm::media::ScrapeOverwritePolicy::ForceOverwrite));
    locForm->addRow(tr("Language"), languageCombo_);
    locForm->addRow(tr("Certification Country"), certCountryEdit_);
    locForm->addRow(tr("Release Date Country"), relCountryEdit_);
    locForm->addRow(tr("Min Match Score"), minScoreSpin_);
    locForm->addRow(enableFallbackChk_);
    locForm->addRow(tr("Overwrite Policy"), overwriteCombo_);
    layout->addWidget(locGroup);

    auto* rateGroup{new QGroupBox{tr("Ratings & Titles"), container}};
    auto* rateForm{new QFormLayout{rateGroup}};
    fetchRatingsChk_ = new QCheckBox{tr("Fetch all ratings"), rateGroup};
    fetchRatingsChk_->setObjectName(QStringLiteral("commonFetchRatingsChk"));
    ratingSourcesEdit_ = new QLineEdit{rateGroup};
    ratingSourcesEdit_->setObjectName(QStringLiteral("commonRatingSourcesEdit"));
    ratingSourcesEdit_->setPlaceholderText(tr("e.g. imdb, tmdb, rotten_tomatoes"));
    capitalizeTitlesChk_ = new QCheckBox{tr("Capitalize titles"), rateGroup};
    capitalizeTitlesChk_->setObjectName(QStringLiteral("commonCapitalizeChk"));
    rateForm->addRow(fetchRatingsChk_);
    rateForm->addRow(tr("Rating Sources"), ratingSourcesEdit_);
    rateForm->addRow(capitalizeTitlesChk_);
    layout->addWidget(rateGroup);

    auto* mediaGroup{new QGroupBox{tr("Artwork & Subtitles"), container}};
    auto* mediaForm{new QFormLayout{mediaGroup}};
    artLangsEdit_ = new QLineEdit{mediaGroup};
    artLangsEdit_->setObjectName(QStringLiteral("commonArtLangsEdit"));
    textlessFanartChk_ = new QCheckBox{tr("Prefer textless fanart"), mediaGroup};
    textlessFanartChk_->setObjectName(QStringLiteral("commonTextlessFanartChk"));
    subLangsEdit_ = new QLineEdit{mediaGroup};
    subLangsEdit_->setObjectName(QStringLiteral("commonSubLangsEdit"));
    autoSubChk_ = new QCheckBox{tr("Auto-download subtitles"), mediaGroup};
    autoSubChk_->setObjectName(QStringLiteral("commonAutoSubChk"));
    mediaForm->addRow(tr("Artwork Languages"), artLangsEdit_);
    mediaForm->addRow(textlessFanartChk_);
    mediaForm->addRow(tr("Subtitle Languages"), subLangsEdit_);
    mediaForm->addRow(autoSubChk_);
    layout->addWidget(mediaGroup);

    auto* fieldsGroup{new QGroupBox{tr("Enabled Scrape Fields"), container}};
    auto* fieldsOuter{new QVBoxLayout{fieldsGroup}};
    auto* grid{new QGridLayout{}};
    constexpr int kCols{3};
    int idx{0};
    const QStringList allProviders{controller_.allScraperIds()};
    for (const FieldEntry& entry : kScrapeFields) {
        auto* cell{new QWidget{fieldsGroup}};
        auto* cellLayout{new QHBoxLayout{cell}};
        cellLayout->setContentsMargins(0, 0, 0, 0);
        auto* chk{new QCheckBox{tr(entry.label), cell}};
        chk->setObjectName(QStringLiteral("field_%1").arg(QLatin1String(entry.key)));
        auto* provCombo{new QComboBox{cell}};
        provCombo->setObjectName(
            QStringLiteral("field_provider_%1").arg(QLatin1String(entry.key)));
        provCombo->addItem(tr("(Default)"), QString{});
        for (const QString& slug : allProviders) {
            provCombo->addItem(slug, slug);
        }
        cellLayout->addWidget(chk);
        cellLayout->addWidget(provCombo);
        fieldChecks_[entry.key] = chk;
        fieldProviderCombos_[entry.key] = provCombo;
        grid->addWidget(cell, idx / kCols, idx % kCols);
        ++idx;
    }
    fieldsOuter->addLayout(grid);

    auto* fieldBtns{new QHBoxLayout{}};
    auto* selectAllBtn{new QPushButton{tr("Select All"), fieldsGroup}};
    auto* clearAllBtn{new QPushButton{tr("Clear All"), fieldsGroup}};
    fieldBtns->addWidget(selectAllBtn);
    fieldBtns->addWidget(clearAllBtn);
    fieldBtns->addStretch(1);
    fieldsOuter->addLayout(fieldBtns);
    connect(selectAllBtn, &QPushButton::clicked, this, [this]() { setAllFields(true); });
    connect(clearAllBtn, &QPushButton::clicked, this, [this]() { setAllFields(false); });
    layout->addWidget(fieldsGroup);

    auto* cacheGroup{new QGroupBox{tr("HTTP Cache && Retry Queue"), container}};
    auto* cacheLayout{new QVBoxLayout{cacheGroup}};
    auto* cacheRow{new QHBoxLayout{}};
    cacheStatusLabel_ = new QLabel{cacheGroup};
    cacheStatusLabel_->setObjectName(QStringLiteral("cacheStatusLabel"));
    auto* pruneCacheBtn{new QPushButton{tr("Prune Expired"), cacheGroup}};
    auto* clearCacheBtn{new QPushButton{tr("Clear Cache"), cacheGroup}};
    cacheRow->addWidget(cacheStatusLabel_);
    cacheRow->addStretch(1);
    cacheRow->addWidget(pruneCacheBtn);
    cacheRow->addWidget(clearCacheBtn);
    cacheLayout->addLayout(cacheRow);

    auto* retryRow{new QHBoxLayout{}};
    retryStatusLabel_ = new QLabel{cacheGroup};
    retryStatusLabel_->setObjectName(QStringLiteral("retryStatusLabel"));
    auto* pruneRetryBtn{new QPushButton{tr("Prune Exhausted"), cacheGroup}};
    retryRow->addWidget(retryStatusLabel_);
    retryRow->addStretch(1);
    retryRow->addWidget(pruneRetryBtn);
    cacheLayout->addLayout(retryRow);
    layout->addWidget(cacheGroup);

    connect(pruneCacheBtn, &QPushButton::clicked, this, [this]() {
        (void)controller_.pruneHttpCache();
        refreshCacheRetryLabels();
    });
    connect(clearCacheBtn, &QPushButton::clicked, this, [this]() {
        controller_.clearHttpCache();
        refreshCacheRetryLabels();
    });
    connect(pruneRetryBtn, &QPushButton::clicked, this, [this]() {
        (void)controller_.pruneRetryQueue();
        refreshCacheRetryLabels();
    });
    refreshCacheRetryLabels();

    layout->addStretch(1);
    scroll->setWidget(container);
    return scroll;
}

void ScraperSettingsDialog::refreshCacheRetryLabels() {
    if (cacheStatusLabel_ != nullptr) {
        cacheStatusLabel_->setText(tr("Cache: %1 entries (%2 bytes)")
                                       .arg(controller_.httpCacheEntryCount())
                                       .arg(controller_.httpCacheTotalBytes()));
    }
    if (retryStatusLabel_ != nullptr) {
        retryStatusLabel_->setText(tr("Retry Queue: %1 pending").arg(controller_.retryQueueSize()));
    }
}

QWidget* ScraperSettingsDialog::buildProvidersTab() {
    auto* tab{new QWidget{this}};
    auto* mainLayout{new QHBoxLayout{tab}};

    providerList_ = new QListWidget{tab};
    providerList_->setObjectName(QStringLiteral("providerList"));
    providerList_->setMaximumWidth(200);
    providerList_->setUniformItemSizes(true);
    providerList_->addItems(controller_.allScraperIds());
    mainLayout->addWidget(providerList_);

    auto* scroll{new QScrollArea{tab}};
    scroll->setWidgetResizable(true);
    formContainer_ = new QWidget{scroll};
    formLayout_ = new QFormLayout{formContainer_};
    scroll->setWidget(formContainer_);
    mainLayout->addWidget(scroll, 1);
    return tab;
}

void ScraperSettingsDialog::onModuleChanged(int index) {
    loadCommon(index);
}

void ScraperSettingsDialog::loadCommon(int moduleIdx) {
    tfm::media::ScrapeSettings s{};
    if (moduleIdx == 1) {
        s = controller_.tvShowsConfig().scrape;
    } else if (moduleIdx == 2) {
        s = controller_.musicConfig().scrape;
    } else {
        s = controller_.moviesConfig().scrape;
    }

    const int prefIdx{preferredCombo_->findText(QString::fromStdString(s.preferredScraper))};
    preferredCombo_->setCurrentIndex((prefIdx >= 0) ? prefIdx : 0);
    fallbackEdit_->setText(joinCsv(s.fallbackScrapers));
    artworkEdit_->setText(joinCsv(s.artworkScrapers));
    subtitleEdit_->setText(joinCsv(s.subtitleScrapers));
    trailerEdit_->setText(joinCsv(s.trailerScrapers));

    languageCombo_->setCurrentText(QString::fromStdString(s.language));
    certCountryEdit_->setText(QString::fromStdString(s.certificationCountry));
    relCountryEdit_->setText(QString::fromStdString(s.releaseDateCountry));
    minScoreSpin_->setValue(tfm::media::ScrapeSettings::clampMatchScore(s.minMatchScore));
    enableFallbackChk_->setChecked(s.enableFallback);
    const int owIdx{overwriteCombo_->findData(static_cast<int>(s.overwritePolicy))};
    overwriteCombo_->setCurrentIndex((owIdx >= 0) ? owIdx : 0);

    fetchRatingsChk_->setChecked(s.fetchAllRatings);
    ratingSourcesEdit_->setText(joinCsv(s.ratingSources));
    capitalizeTitlesChk_->setChecked(s.capitalizeTitles);

    artLangsEdit_->setText(joinCsv(s.artworkLanguages));
    textlessFanartChk_->setChecked(s.preferTextlessFanart);
    subLangsEdit_->setText(joinCsv(s.subtitleLanguages));
    autoSubChk_->setChecked(s.autoDownloadSubtitles);

    if (s.enabledFields.empty()) {
        setAllFields(true);
    } else {
        const std::set<std::string> enabled{s.enabledFields.begin(), s.enabledFields.end()};
        for (const auto& [key, chk] : fieldChecks_) {
            chk->setChecked(enabled.count(key) > 0U);
        }
    }
    for (const auto& [key, combo] : fieldProviderCombos_) {
        const auto it{s.fieldProviders.find(key)};
        if ((it != s.fieldProviders.end()) && !it->second.empty()) {
            const int pIdx{combo->findData(QString::fromStdString(it->second.front()))};
            combo->setCurrentIndex((pIdx >= 0) ? pIdx : 0);
        } else {
            combo->setCurrentIndex(0);
        }
    }
}

void ScraperSettingsDialog::saveCommon() {
    tfm::media::ScrapeSettings s{};
    s.preferredScraper = preferredCombo_->currentText().trimmed().toStdString();
    s.fallbackScrapers = splitCsv(fallbackEdit_->text());
    s.artworkScrapers = splitCsv(artworkEdit_->text());
    s.subtitleScrapers = splitCsv(subtitleEdit_->text());
    s.trailerScrapers = splitCsv(trailerEdit_->text());

    s.language = languageCombo_->currentText().trimmed().toStdString();
    s.certificationCountry = certCountryEdit_->text().trimmed().toStdString();
    s.releaseDateCountry = relCountryEdit_->text().trimmed().toStdString();
    s.minMatchScore = tfm::media::ScrapeSettings::clampMatchScore(minScoreSpin_->value());
    s.enableFallback = enableFallbackChk_->isChecked();
    s.overwritePolicy =
        static_cast<tfm::media::ScrapeOverwritePolicy>(overwriteCombo_->currentData().toInt());

    s.fetchAllRatings = fetchRatingsChk_->isChecked();
    s.ratingSources = splitCsv(ratingSourcesEdit_->text());
    s.capitalizeTitles = capitalizeTitlesChk_->isChecked();

    s.artworkLanguages = splitCsv(artLangsEdit_->text());
    s.preferTextlessFanart = textlessFanartChk_->isChecked();
    s.subtitleLanguages = splitCsv(subLangsEdit_->text());
    s.autoDownloadSubtitles = autoSubChk_->isChecked();

    std::vector<std::string> checked{};
    checked.reserve(fieldChecks_.size());
    for (const auto& [key, chk] : fieldChecks_) {
        if (chk->isChecked()) {
            checked.push_back(key);
        }
    }
    // Empty vector denotes all fields enabled (matches ScrapeSettings default semantics).
    if (checked.size() != fieldChecks_.size()) {
        s.enabledFields = std::move(checked);
    }
    for (const auto& [key, combo] : fieldProviderCombos_) {
        const QString slug{combo->currentData().toString().trimmed()};
        if (!slug.isEmpty()) {
            s.fieldProviders[key] = {slug.toStdString()};
        }
    }

    const int idx{moduleCombo_->currentIndex()};
    if (idx == 1) {
        tfm::media::TvShowsConfig cfg{controller_.tvShowsConfig()};
        cfg.scrape = std::move(s);
        controller_.updateTvShowsConfig(cfg);
    } else if (idx == 2) {
        tfm::media::MusicConfig cfg{controller_.musicConfig()};
        cfg.scrape = std::move(s);
        controller_.updateMusicConfig(cfg);
    } else {
        tfm::media::MoviesConfig cfg{controller_.moviesConfig()};
        cfg.scrape = std::move(s);
        controller_.updateMoviesConfig(cfg);
    }
}

void ScraperSettingsDialog::resetCommon() {
    const int idx{moduleCombo_->currentIndex()};
    if (idx == 1) {
        tfm::media::TvShowsConfig cfg{controller_.tvShowsConfig()};
        cfg.scrape = tfm::media::ScrapeSettings::defaultTvShows();
        controller_.updateTvShowsConfig(cfg);
    } else if (idx == 2) {
        tfm::media::MusicConfig cfg{controller_.musicConfig()};
        cfg.scrape = tfm::media::ScrapeSettings::defaultMusic();
        controller_.updateMusicConfig(cfg);
    } else {
        tfm::media::MoviesConfig cfg{controller_.moviesConfig()};
        cfg.scrape = tfm::media::ScrapeSettings::defaultMovies();
        controller_.updateMoviesConfig(cfg);
    }
    loadCommon(idx);
}

void ScraperSettingsDialog::setAllFields(bool checked) {
    for (const auto& [key, chk] : fieldChecks_) {
        (void)key;
        chk->setChecked(checked);
    }
}

void ScraperSettingsDialog::clearFormWidgets() {
    textEdits_.clear();
    boolEdits_.clear();
    intEdits_.clear();
    selectEdits_.clear();
    listEdits_.clear();
    apiKeyEdit_ = nullptr;
    baseUrlEdit_ = nullptr;
    timeoutSpin_ = nullptr;
    allowPrivateChk_ = nullptr;

    while (formLayout_->rowCount() > 0) {
        formLayout_->removeRow(0);
    }
}

void ScraperSettingsDialog::onProviderChanged(int row) {
    if ((row < 0) || (row >= providerList_->count())) {
        clearFormWidgets();
        activeProviderId_.clear();
        activeSchema_.clear();
        return;
    }
    rebuildForm(providerList_->item(row)->text());
}

void ScraperSettingsDialog::rebuildForm(const QString& providerId) {
    clearFormWidgets();
    activeProviderId_ = providerId;
    activeSchema_ = controller_.scraperConfigSchema(providerId);

    tfm::scraper::ScraperConfig cfg{};
    (void)controller_.loadScraperConfig(providerId, cfg);

    apiKeyEdit_ = new QLineEdit{formContainer_};
    apiKeyEdit_->setEchoMode(QLineEdit::Password);
    apiKeyEdit_->setText(QString::fromUtf8(cfg.apiKey.raw().data(),
                                           static_cast<qsizetype>(cfg.apiKey.raw().size())));
    formLayout_->addRow(tr("API Key"), apiKeyEdit_);

    baseUrlEdit_ = new QLineEdit{formContainer_};
    const QString defBaseUrl{controller_.defaultBaseUrl(providerId)};
    baseUrlEdit_->setPlaceholderText(defBaseUrl);
    baseUrlEdit_->setText(cfg.baseUrl.empty() ? defBaseUrl : QString::fromStdString(cfg.baseUrl));
    formLayout_->addRow(tr("Base URL"), baseUrlEdit_);

    timeoutSpin_ = new QSpinBox{formContainer_};
    timeoutSpin_->setRange(500, 120000);
    timeoutSpin_->setSuffix(tr(" ms"));
    timeoutSpin_->setValue(static_cast<int>(cfg.timeoutMs));
    formLayout_->addRow(tr("HTTP Timeout"), timeoutSpin_);

    allowPrivateChk_ = new QCheckBox{tr("Allow Private / Local Base URL (SSRF guard relaxed)"),
                                       formContainer_};
    allowPrivateChk_->setObjectName(QStringLiteral("allowPrivateBaseUrlChk"));
    allowPrivateChk_->setChecked(cfg.allowPrivateBaseUrl);
    formLayout_->addRow(QString{}, allowPrivateChk_);

    for (const auto& def : activeSchema_) {
        if (!def.visible) {
            continue;
        }
        const QString label{QString::fromStdString(def.label.empty() ? def.key : def.label)};
        const QString tip{QString::fromStdString(def.description)};

        switch (def.type) {
            case tfm::scraper::ScraperOptionType::SectionLabel: {
                auto* hdr{new QLabel{QStringLiteral("<b>%1</b>").arg(label), formContainer_}};
                formLayout_->addRow(hdr);
                break;
            }
            case tfm::scraper::ScraperOptionType::Text:
            case tfm::scraper::ScraperOptionType::Secret: {
                auto* edit{new QLineEdit{formContainer_}};
                edit->setToolTip(tip);
                if (def.type == tfm::scraper::ScraperOptionType::Secret) {
                    edit->setEchoMode(QLineEdit::Password);
                }
                const auto val{cfg.getString(def.key, def.defaultValue.textValue)};
                edit->setText(QString::fromUtf8(val.data(), static_cast<qsizetype>(val.size())));
                textEdits_[def.key] = edit;
                formLayout_->addRow(label, edit);
                break;
            }
            case tfm::scraper::ScraperOptionType::Bool: {
                auto* cb{new QCheckBox{formContainer_}};
                cb->setToolTip(tip);
                cb->setChecked(cfg.getBool(def.key, def.defaultValue.boolValue));
                boolEdits_[def.key] = cb;
                formLayout_->addRow(label, cb);
                break;
            }
            case tfm::scraper::ScraperOptionType::Int: {
                auto* spin{new QSpinBox{formContainer_}};
                spin->setToolTip(tip);
                if (def.minInt < def.maxInt) {
                    spin->setRange(static_cast<int>(def.minInt), static_cast<int>(def.maxInt));
                } else {
                    spin->setRange(-1000000, 1000000);
                }
                spin->setValue(static_cast<int>(cfg.getInt(def.key, def.defaultValue.intValue)));
                intEdits_[def.key] = spin;
                formLayout_->addRow(label, spin);
                break;
            }
            case tfm::scraper::ScraperOptionType::Select: {
                auto* combo{new QComboBox{formContainer_}};
                combo->setToolTip(tip);
                for (const std::string& choice : def.choices) {
                    combo->addItem(QString::fromStdString(choice));
                }
                const auto val{cfg.getString(def.key, def.defaultValue.textValue)};
                const int idx{combo->findText(
                    QString::fromUtf8(val.data(), static_cast<qsizetype>(val.size())))};
                if (idx >= 0) {
                    combo->setCurrentIndex(idx);
                }
                selectEdits_[def.key] = combo;
                formLayout_->addRow(label, combo);
                break;
            }
            case tfm::scraper::ScraperOptionType::MultiSelect: {
                auto* list{new QListWidget{formContainer_}};
                list->setToolTip(tip);
                list->setUniformItemSizes(true);
                list->setMaximumHeight(96);
                const auto* current{cfg.getList(def.key)};
                for (const std::string& choice : def.choices) {
                    auto* item{new QListWidgetItem{QString::fromStdString(choice), list}};
                    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                    bool checked{false};
                    if (current != nullptr) {
                        for (const std::string& sel : *current) {
                            if (sel == choice) {
                                checked = true;
                                break;
                            }
                        }
                    }
                    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
                }
                listEdits_[def.key] = list;
                formLayout_->addRow(label, list);
                break;
            }
        }
    }
}

void ScraperSettingsDialog::onSaveClicked() {
    if ((tabs_ != nullptr) && (tabs_->currentIndex() == 0)) {
        saveCommon();
        return;
    }
    if (activeProviderId_.isEmpty()) {
        return;
    }

    tfm::scraper::ScraperConfig cfg{};
    cfg.providerId = activeProviderId_.toStdString();
    if (apiKeyEdit_ != nullptr) {
        cfg.apiKey = tfm::scraper::ApiKey{apiKeyEdit_->text().toStdString()};
    }
    if (baseUrlEdit_ != nullptr) {
        const QString entered{baseUrlEdit_->text().trimmed()};
        const QString defBaseUrl{controller_.defaultBaseUrl(activeProviderId_)};
        cfg.baseUrl = (entered.isEmpty() || entered == defBaseUrl) ? std::string{}
                                                                   : entered.toStdString();
    }
    if (timeoutSpin_ != nullptr) {
        cfg.timeoutMs = static_cast<std::uint32_t>(timeoutSpin_->value());
    }
    if (allowPrivateChk_ != nullptr) {
        cfg.allowPrivateBaseUrl = allowPrivateChk_->isChecked();
    }

    for (const auto& def : activeSchema_) {
        if (!def.visible) {
            continue;
        }
        switch (def.type) {
            case tfm::scraper::ScraperOptionType::Text:
                if (const auto it{textEdits_.find(def.key)}; it != textEdits_.end()) {
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeText(it->second->text().toStdString());
                }
                break;
            case tfm::scraper::ScraperOptionType::Secret:
                if (const auto it{textEdits_.find(def.key)}; it != textEdits_.end()) {
                    cfg.options[def.key] = tfm::scraper::ScraperOptionValue::makeSecret(
                        it->second->text().toStdString());
                }
                break;
            case tfm::scraper::ScraperOptionType::Bool:
                if (const auto it{boolEdits_.find(def.key)}; it != boolEdits_.end()) {
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeBool(it->second->isChecked());
                }
                break;
            case tfm::scraper::ScraperOptionType::Int:
                if (const auto it{intEdits_.find(def.key)}; it != intEdits_.end()) {
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeInt(it->second->value());
                }
                break;
            case tfm::scraper::ScraperOptionType::Select:
                if (const auto it{selectEdits_.find(def.key)}; it != selectEdits_.end()) {
                    cfg.options[def.key] = tfm::scraper::ScraperOptionValue::makeSelect(
                        it->second->currentText().toStdString());
                }
                break;
            case tfm::scraper::ScraperOptionType::MultiSelect:
                if (const auto it{listEdits_.find(def.key)}; it != listEdits_.end()) {
                    std::vector<std::string> selected{};
                    for (int i{0}; i < it->second->count(); ++i) {
                        const auto* item{it->second->item(i)};
                        if (item->checkState() == Qt::Checked) {
                            selected.push_back(item->text().toStdString());
                        }
                    }
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeList(std::move(selected));
                }
                break;
            case tfm::scraper::ScraperOptionType::SectionLabel:
                break;
        }
    }

    if (!controller_.saveScraperConfig(activeProviderId_, cfg)) {
        QMessageBox::warning(this, tr("Save Failed"),
                             tr("Could not save settings for %1.").arg(activeProviderId_));
    }
}

void ScraperSettingsDialog::onResetClicked() {
    if ((tabs_ != nullptr) && (tabs_->currentIndex() == 0)) {
        resetCommon();
        return;
    }
    if (activeProviderId_.isEmpty()) {
        return;
    }
    if (!controller_.resetScraperConfig(activeProviderId_)) {
        QMessageBox::warning(this, tr("Reset Failed"),
                             tr("Could not reset settings for %1.").arg(activeProviderId_));
        return;
    }
    rebuildForm(activeProviderId_);
}

void ScraperSettingsDialog::onCheckHealthClicked() {
    if (healthBtn_ != nullptr) {
        healthBtn_->setEnabled(false);
    }
    if (healthStatusLabel_ != nullptr) {
        healthStatusLabel_->setText(tr("Checking..."));
    }
    const QString target{
        (tabs_ != nullptr && tabs_->currentIndex() == 1) ? activeProviderId_ : QString{}};
    controller_.runScraperDoctor(target);
}

void ScraperSettingsDialog::onDoctorCompleted(int count, int unhealthyCount) {
    if (healthBtn_ != nullptr) {
        healthBtn_->setEnabled(true);
    }
    refreshDoctorTable();
    if (healthStatusLabel_ == nullptr) {
        return;
    }
    const auto results{controller_.lastScraperDoctorResults()};
    if (count == 1 && results.size() == 1U) {
        const auto& d{results[0U]};
        const std::string_view label{tfm::scraper::healthLabel(d.status)};
        healthStatusLabel_->setText(
            tr("%1: %2 (%3 ms)")
                .arg(QString::fromStdString(d.providerId),
                     QString::fromUtf8(label.data(), static_cast<qsizetype>(label.size())))
                .arg(d.latencyMs));
        return;
    }
    if (count == 0) {
        healthStatusLabel_->setText(tr("No providers available"));
        return;
    }
    healthStatusLabel_->setText(
        tr("Checked %1 providers (%2 unhealthy)").arg(count).arg(unhealthyCount));
}

void ScraperSettingsDialog::onHttpLogRecorded(const QString& line) {
    if (httpLogEdit_ != nullptr) {
        httpLogEdit_->appendPlainText(line);
    }
}

QWidget* ScraperSettingsDialog::buildDoctorTab() {
    auto* page{new QWidget{this}};
    auto* layout{new QVBoxLayout{page}};
    auto* bar{new QHBoxLayout{}};
    auto* checkAllBtn{new QPushButton{tr("Check All Providers"), page}};
    checkAllBtn->setObjectName(QStringLiteral("doctorCheckAllBtn"));
    connect(checkAllBtn, &QPushButton::clicked, this, [this]() {
        controller_.runScraperDoctor(QString{});
    });
    auto* checkActiveBtn{new QPushButton{tr("Check Active"), page}};
    connect(checkActiveBtn, &QPushButton::clicked, this, [this]() {
        controller_.runScraperDoctor(activeProviderId_);
    });
    bar->addWidget(checkAllBtn);
    bar->addWidget(checkActiveBtn);
    bar->addStretch(1);
    layout->addLayout(bar);

    doctorTable_ = new QTableWidget{0, 6, page};
    doctorTable_->setObjectName(QStringLiteral("doctorResultsTable"));
    doctorTable_->setHorizontalHeaderLabels(
        {tr("Provider"), tr("Status"), tr("HTTP"), tr("Latency (ms)"), tr("Quota"), tr("Detail")});
    doctorTable_->setSortingEnabled(true);
    doctorTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    doctorTable_->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(doctorTable_, 1);
    refreshDoctorTable();
    return page;
}

void ScraperSettingsDialog::refreshDoctorTable() {
    if (doctorTable_ == nullptr) {
        return;
    }
    const auto results{controller_.lastScraperDoctorResults()};
    doctorTable_->setSortingEnabled(false);
    doctorTable_->setRowCount(static_cast<int>(results.size()));
    for (std::size_t i{0U}; i < results.size(); ++i) {
        const auto& d{results[i]};
        const int r{static_cast<int>(i)};
        const std::string_view label{tfm::scraper::healthLabel(d.status)};
        doctorTable_->setItem(r, 0, new QTableWidgetItem{QString::fromStdString(d.providerId)});
        auto* stItem{new QTableWidgetItem{
            QString::fromUtf8(label.data(), static_cast<qsizetype>(label.size()))}};
        if (d.status == tfm::scraper::ProviderHealth::Ok) {
            stItem->setForeground(QColor{55, 175, 85});
        } else if (d.status == tfm::scraper::ProviderHealth::RateLimited ||
                   d.status == tfm::scraper::ProviderHealth::CircuitOpen) {
            stItem->setForeground(QColor{215, 155, 30});
        } else if (d.status != tfm::scraper::ProviderHealth::Unconfigured) {
            stItem->setForeground(QColor{215, 65, 65});
        }
        doctorTable_->setItem(r, 1, stItem);
        doctorTable_->setItem(
            r, 2, new QTableWidgetItem{d.httpStatus > 0U ? QString::number(d.httpStatus)
                                                         : QStringLiteral("-")});
        doctorTable_->setItem(r, 3, new QTableWidgetItem{QString::number(d.latencyMs)});
        doctorTable_->setItem(
            r, 4, new QTableWidgetItem{d.quotaRemaining.has_value()
                                           ? QString::number(*d.quotaRemaining)
                                           : QStringLiteral("-")});
        doctorTable_->setItem(r, 5, new QTableWidgetItem{QString::fromStdString(d.detail)});
    }
    doctorTable_->setSortingEnabled(true);
}

QWidget* ScraperSettingsDialog::buildPinsRetryTab() {
    auto* page{new QWidget{this}};
    auto* layout{new QVBoxLayout{page}};

    auto* pinBar{new QHBoxLayout{}};
    pinBar->addWidget(new QLabel{tr("<b>Match Pins & Rejections</b>"), page});
    auto* refBtn{new QPushButton{tr("Refresh"), page}};
    connect(refBtn, &QPushButton::clicked, this, &ScraperSettingsDialog::refreshPinsRetryTables);
    pinBar->addStretch(1);
    pinBar->addWidget(refBtn);
    layout->addLayout(pinBar);

    pinsTable_ = new QTableWidget{0, 5, page};
    pinsTable_->setObjectName(QStringLiteral("pinsTable"));
    pinsTable_->setHorizontalHeaderLabels(
        {tr("Key"), tr("Provider"), tr("Pinned ID"), tr("Rejections"), tr("Actions")});
    pinsTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pinsTable_->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(pinsTable_, 1);

    auto* retryBar{new QHBoxLayout{}};
    retryBar->addWidget(new QLabel{tr("<b>Batch Retry Queue</b>"), page});
    retryMaxAttemptsSpin_ = new QSpinBox{page};
    retryMaxAttemptsSpin_->setRange(1, 50);
    retryMaxAttemptsSpin_->setValue(
        static_cast<int>(tfm::scraper::BatchRetryQueue::kDefaultMaxAttempts));
    auto* pruneBtn{new QPushButton{tr("Prune Exhausted"), page}};
    connect(pruneBtn, &QPushButton::clicked, this, [this]() {
        (void)controller_.pruneRetryQueue(
            static_cast<std::uint32_t>(retryMaxAttemptsSpin_->value()));
        refreshPinsRetryTables();
    });
    auto* clearQBtn{new QPushButton{tr("Clear Queue"), page}};
    connect(clearQBtn, &QPushButton::clicked, this, [this]() {
        controller_.clearRetryQueue();
        refreshPinsRetryTables();
    });
    retryBar->addStretch(1);
    retryBar->addWidget(new QLabel{tr("Max Attempts:"), page});
    retryBar->addWidget(retryMaxAttemptsSpin_);
    retryBar->addWidget(pruneBtn);
    retryBar->addWidget(clearQBtn);
    layout->addLayout(retryBar);

    retryTable_ = new QTableWidget{0, 5, page};
    retryTable_->setObjectName(QStringLiteral("retryQueueTable"));
    retryTable_->setHorizontalHeaderLabels(
        {tr("Item Key"), tr("Provider"), tr("Attempts"), tr("Next Retry"), tr("Action")});
    retryTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    retryTable_->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(retryTable_, 1);

    refreshPinsRetryTables();
    return page;
}

void ScraperSettingsDialog::refreshPinsRetryTables() {
    if (pinsTable_ != nullptr) {
        const auto pins{controller_.listPinEntries()};
        pinsTable_->setRowCount(static_cast<int>(pins.size()));
        for (std::size_t i{0U}; i < pins.size(); ++i) {
            const int r{static_cast<int>(i)};
            const QString key{QString::fromStdString(pins[i].first)};
            const auto& entry{pins[i].second};
            pinsTable_->setItem(r, 0, new QTableWidgetItem{key});
            pinsTable_->setItem(
                r, 1, new QTableWidgetItem{QString::fromStdString(entry.pinnedProvider)});
            pinsTable_->setItem(
                r, 2, new QTableWidgetItem{entry.pinnedId.has_value()
                                               ? QString::fromStdString(entry.pinnedId->id)
                                               : QStringLiteral("-")});
            pinsTable_->setItem(
                r, 3, new QTableWidgetItem{QString::number(entry.rejectedKeys.size())});
            auto* actCell{new QWidget{pinsTable_}};
            auto* actLayout{new QHBoxLayout{actCell}};
            actLayout->setContentsMargins(2, 0, 2, 0);
            if (entry.pinnedId.has_value()) {
                auto* unpinBtn{new QPushButton{tr("Unpin"), actCell}};
                connect(unpinBtn, &QPushButton::clicked, this, [this, key]() {
                    (void)controller_.unpinByKey(key);
                    refreshPinsRetryTables();
                });
                actLayout->addWidget(unpinBtn);
            }
            if (!entry.rejectedKeys.empty()) {
                auto* clrBtn{new QPushButton{tr("Clear Rej"), actCell}};
                connect(clrBtn, &QPushButton::clicked, this, [this, key]() {
                    (void)controller_.clearRejectionsByKey(key);
                    refreshPinsRetryTables();
                });
                actLayout->addWidget(clrBtn);
            }
            pinsTable_->setCellWidget(r, 4, actCell);
        }
    }
    if (retryTable_ != nullptr) {
        const auto items{controller_.listRetryItems()};
        retryTable_->setRowCount(static_cast<int>(items.size()));
        for (std::size_t i{0U}; i < items.size(); ++i) {
            const int r{static_cast<int>(i)};
            const auto& item{items[i]};
            const QString key{QString::fromStdString(item.itemKey)};
            retryTable_->setItem(r, 0, new QTableWidgetItem{key});
            retryTable_->setItem(r, 1, new QTableWidgetItem{QString::fromStdString(item.providerId)});
            retryTable_->setItem(r, 2, new QTableWidgetItem{QString::number(item.attempts)});
            retryTable_->setItem(r, 3, new QTableWidgetItem{QString::number(item.nextRetryAtMs)});
            auto* dropBtn{new QPushButton{tr("Drop"), retryTable_}};
            connect(dropBtn, &QPushButton::clicked, this, [this, key]() {
                (void)controller_.dropRetryItem(key);
                refreshPinsRetryTables();
            });
            retryTable_->setCellWidget(r, 4, dropBtn);
        }
    }
}

QWidget* ScraperSettingsDialog::buildHttpLogTab() {
    auto* page{new QWidget{this}};
    auto* layout{new QVBoxLayout{page}};
    auto* bar{new QHBoxLayout{}};
    bar->addWidget(new QLabel{tr("Redacted HTTP activity (host, status, latency, bytes)"), page});
    auto* clearBtn{new QPushButton{tr("Clear Logs"), page}};
    clearBtn->setObjectName(QStringLiteral("clearHttpLogBtn"));
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        controller_.clearHttpLog();
        if (httpLogEdit_ != nullptr) {
            httpLogEdit_->clear();
        }
    });
    bar->addStretch(1);
    bar->addWidget(clearBtn);
    layout->addLayout(bar);

    httpLogEdit_ = new QPlainTextEdit{page};
    httpLogEdit_->setObjectName(QStringLiteral("httpLogEdit"));
    httpLogEdit_->setReadOnly(true);
    httpLogEdit_->setPlainText(controller_.httpLogLines().join(QLatin1Char('\n')));
    layout->addWidget(httpLogEdit_, 1);
    return page;
}

} // namespace tfm::qt
