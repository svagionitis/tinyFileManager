/// @file EntityEditDialog.cpp
/// @brief Implementation of 7-tab Single-Entity Metadata Editor dialog.
#include "EntityEditDialog.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <QAbstractItemView>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "ArtworkDownloader.h"
#include "DisplayFormat.h"
#include "EditorDelegates.h"
#include "MediaValueObjects.h"

namespace tfm::gui {

namespace {

[[nodiscard]] QString toQt(const std::string& s) {
    return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size()));
}

[[nodiscard]] std::string toStd(const QString& s) {
    return s.trimmed().toUtf8().toStdString();
}

[[nodiscard]] QString joinList(const std::vector<std::string>& items) {
    QStringList out{};
    out.reserve(static_cast<qsizetype>(items.size()));
    for (const std::string& s : items) {
        out.push_back(toQt(s));
    }
    return out.join(QStringLiteral(", "));
}

[[nodiscard]] std::vector<std::string> splitList(const QString& text) {
    std::vector<std::string> out{};
    const QStringList parts{text.split(QLatin1Char(','), Qt::SkipEmptyParts)};
    for (const QString& p : parts) {
        const std::string trimmed{toStd(p)};
        if (!trimmed.empty()) {
            out.push_back(trimmed);
        }
    }
    return out;
}

[[nodiscard]] std::vector<ComboChoice> artKindChoices() {
    return {
        {QStringLiteral("Poster"), static_cast<int>(tfm::media::ArtworkKind::Poster)},
        {QStringLiteral("Fanart"), static_cast<int>(tfm::media::ArtworkKind::Fanart)},
        {QStringLiteral("Banner"), static_cast<int>(tfm::media::ArtworkKind::Banner)},
        {QStringLiteral("ClearLogo"), static_cast<int>(tfm::media::ArtworkKind::ClearLogo)},
        {QStringLiteral("Thumb"), static_cast<int>(tfm::media::ArtworkKind::Thumb)},
        {QStringLiteral("DiscArt"), static_cast<int>(tfm::media::ArtworkKind::DiscArt)},
        {QStringLiteral("ClearArt"), static_cast<int>(tfm::media::ArtworkKind::ClearArt)},
        {QStringLiteral("KeyArt"), static_cast<int>(tfm::media::ArtworkKind::KeyArt)},
        {QStringLiteral("CharacterArt"), static_cast<int>(tfm::media::ArtworkKind::CharacterArt)},
        {QStringLiteral("ExtraFanart"), static_cast<int>(tfm::media::ArtworkKind::ExtraFanart)},
        {QStringLiteral("ExtraThumbs"), static_cast<int>(tfm::media::ArtworkKind::ExtraThumbs)},
        {QStringLiteral("SeasonPoster"), static_cast<int>(tfm::media::ArtworkKind::SeasonPoster)},
        {QStringLiteral("SeasonFanart"), static_cast<int>(tfm::media::ArtworkKind::SeasonFanart)},
        {QStringLiteral("SeasonBanner"), static_cast<int>(tfm::media::ArtworkKind::SeasonBanner)},
        {QStringLiteral("SeasonThumb"), static_cast<int>(tfm::media::ArtworkKind::SeasonThumb)},
    };
}

[[nodiscard]] QString artKindLabel(tfm::media::ArtworkKind kind) {
    const int target{static_cast<int>(kind)};
    for (const ComboChoice& c : artKindChoices()) {
        if (c.value.toInt() == target) {
            return c.label;
        }
    }
    return QStringLiteral("Poster");
}

[[nodiscard]] std::vector<ComboChoice> providerChoices() {
    return {
        {QStringLiteral("TMDb"), static_cast<int>(tfm::media::ExternalProvider::Tmdb)},
        {QStringLiteral("IMDb"), static_cast<int>(tfm::media::ExternalProvider::Imdb)},
        {QStringLiteral("TVDb"), static_cast<int>(tfm::media::ExternalProvider::Tvdb)},
        {QStringLiteral("Trakt"), static_cast<int>(tfm::media::ExternalProvider::Trakt)},
        {QStringLiteral("OFDb"), static_cast<int>(tfm::media::ExternalProvider::Ofdb)},
        {QStringLiteral("AniDB"), static_cast<int>(tfm::media::ExternalProvider::AniDb)},
        {QStringLiteral("MAL"), static_cast<int>(tfm::media::ExternalProvider::Mal)},
        {QStringLiteral("MdbList"), static_cast<int>(tfm::media::ExternalProvider::MdbList)},
        {QStringLiteral("MPDB"), static_cast<int>(tfm::media::ExternalProvider::Mpdb)},
        {QStringLiteral("TVMaze"), static_cast<int>(tfm::media::ExternalProvider::TvMaze)},
        {QStringLiteral("AniList"), static_cast<int>(tfm::media::ExternalProvider::AniList)},
        {QStringLiteral("iTunes"), static_cast<int>(tfm::media::ExternalProvider::Itunes)},
        {QStringLiteral("Custom"), static_cast<int>(tfm::media::ExternalProvider::Custom)},
    };
}

[[nodiscard]] QString providerLabel(tfm::media::ExternalProvider provider) {
    const int target{static_cast<int>(provider)};
    for (const ComboChoice& c : providerChoices()) {
        if (c.value.toInt() == target) {
            return c.label;
        }
    }
    return QStringLiteral("Custom");
}

[[nodiscard]] bool isValidTrailerOrEmpty(const QString& url) {
    const std::string trimmed{toStd(url)};
    if (trimmed.empty()) {
        return true;
    }
    if (trimmed.rfind("plugin://", 0U) == 0U) {
        return trimmed.size() > 9U && trimmed.find('\0') == std::string::npos;
    }
    return tfm::scraper::ArtworkDownloader::isSafeHttpUrl(trimmed);
}

} // namespace

EntityEditDialog::EntityEditDialog(const tfm::media::Movie& movie, QWidget* parent)
    : QDialog{parent}, kind_{EntityEditKind::Movie}, baseMovie_{movie} {
    setupUi(QStringLiteral("Edit Movie Metadata"), QString{});
    titleEdit_->setText(toQt(movie.title));
    originalTitleEdit_->setText(toQt(movie.originalTitle));
    sortTitleEdit_->setText(toQt(movie.sortTitle));
    taglineEdit_->setText(toQt(movie.tagline));
    plotEdit_->setPlainText(toQt(movie.plot));
    setNameEdit_->setText(toQt(movie.setName));
    yearSpin_->setValue(movie.year.has_value() ? static_cast<int>(movie.year->value()) : 0);
    runtimeSpin_->setValue(movie.runtime.has_value() ? static_cast<int>(movie.runtime->value()) : 0);
    dateEdit_->setText(toQt(movie.premiered));
    certEdit_->setText(toQt(movie.certification));
    editionCombo_->setCurrentIndex(static_cast<int>(movie.edition));
    customEditionEdit_->setText(toQt(movie.customEdition));
    sourceCombo_->setCurrentIndex(static_cast<int>(movie.mediaSource));
    directorsEdit_->setText(joinList(movie.directors));
    writersEdit_->setText(joinList(movie.writers));
    producersEdit_->setText(joinList(movie.producers));
    studiosEdit_->setText(joinList(movie.studios));
    countriesEdit_->setText(joinList(movie.countries));
    languagesEdit_->setText(joinList(movie.spokenLanguages));
    top250Spin_->setValue(static_cast<int>(movie.top250));
    playCountSpin_->setValue(static_cast<int>(movie.playCount));
    watchedCheck_->setChecked(movie.watched);
    noteEdit_->setPlainText(toQt(movie.note));
    for (const tfm::media::Person& p : movie.cast) {
        addCastRow(toQt(p.name), toQt(p.role), toQt(p.thumbUrl));
    }
    for (const tfm::media::ArtworkRef& a : movie.artwork) {
        addArtworkRow(a.kind, toQt(a.urlOrPath));
    }
    trailerEdit_->setText(toQt(movie.trailerUrl));
    populateMediaFiles(movie.files);
    genresEdit_->setText(joinList(movie.genres));
    tagsEdit_->setText(joinList(movie.tags));
    populateExternalIds(movie.externalIds);
    populateRatings(movie.ratings);
    lockDataCheck_->setChecked(movie.lockData);
    is3DCheck_->setChecked(movie.is3D);
    isOfflineCheck_->setChecked(movie.isOffline);
    updateTrailerStatus();
}

EntityEditDialog::EntityEditDialog(const tfm::media::TvShow& show, QWidget* parent)
    : QDialog{parent}, kind_{EntityEditKind::TvShow}, baseShow_{show} {
    setupUi(QStringLiteral("Edit TV Show Metadata"), QString{});
    titleEdit_->setText(toQt(show.title));
    originalTitleEdit_->setText(toQt(show.originalTitle));
    plotEdit_->setPlainText(toQt(show.plot));
    yearSpin_->setValue(show.year.has_value() ? static_cast<int>(show.year->value()) : 0);
    dateEdit_->setText(toQt(show.premiered));
    certEdit_->setText(toQt(show.certification));
    statusCombo_->setCurrentText(toQt(show.status));
    studiosEdit_->setText(joinList(show.studios));
    countriesEdit_->setText(joinList(show.countries));
    languagesEdit_->setText(joinList(show.spokenLanguages));
    noteEdit_->setPlainText(toQt(show.note));
    for (const tfm::media::Person& p : show.cast) {
        addCastRow(toQt(p.name), toQt(p.role), toQt(p.thumbUrl));
    }
    for (const tfm::media::ArtworkRef& a : show.artwork) {
        addArtworkRow(a.kind, toQt(a.urlOrPath));
    }
    trailerEdit_->setText(toQt(show.trailerUrl));
    std::vector<tfm::media::MediaFile> aggFiles{};
    for (const tfm::media::Season& s : show.seasons) {
        for (const tfm::media::Episode& ep : s.episodes) {
            aggFiles.insert(aggFiles.end(), ep.files.begin(), ep.files.end());
        }
    }
    populateMediaFiles(aggFiles);
    genresEdit_->setText(joinList(show.genres));
    tagsEdit_->setText(joinList(show.tags));
    populateExternalIds(show.externalIds);
    populateRatings(show.ratings);
    lockDataCheck_->setChecked(show.lockData);
    updateTrailerStatus();
}

EntityEditDialog::EntityEditDialog(const tfm::media::Episode& episode,
                                   const QString& showTitle,
                                   QWidget* parent)
    : QDialog{parent}, kind_{EntityEditKind::Episode}, baseEpisode_{episode} {
    const QString hdr{QStringLiteral("%1 S%2E%3")
                          .arg(showTitle.isEmpty() ? QStringLiteral("Episode") : showTitle)
                          .arg(static_cast<int>(episode.seasonNumber), 2, 10, QLatin1Char('0'))
                          .arg(static_cast<int>(episode.episodeNumber), 2, 10, QLatin1Char('0'))};
    setupUi(QStringLiteral("Edit Episode Metadata"), hdr);
    titleEdit_->setText(toQt(episode.title));
    plotEdit_->setPlainText(toQt(episode.plot));
    dateEdit_->setText(toQt(episode.aired));
    sourceCombo_->setCurrentIndex(static_cast<int>(episode.mediaSource));
    directorsEdit_->setText(joinList(episode.directors));
    writersEdit_->setText(joinList(episode.writers));
    watchedCheck_->setChecked(episode.watched);
    populateMediaFiles(episode.files);
    populateExternalIds(episode.externalIds);
    if (episode.rating.has_value()) {
        epRatingSpin_->setValue(static_cast<double>(episode.rating->value()));
    }
    lockDataCheck_->setChecked(episode.lockData);
}

void EntityEditDialog::setupUi(const QString& windowTitle, const QString& headerNote) {
    setWindowTitle(windowTitle);
    resize(780, 580);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};
    if (!headerNote.isEmpty()) {
        auto hdrOwner{std::make_unique<QLabel>(headerNote, this)};
        root->addWidget(hdrOwner.release());
    }

    auto tabsOwner{std::make_unique<QTabWidget>(this)};
    tabs_ = tabsOwner.release();
    root->addWidget(tabs_, 1);

    // Tab 1: Details
    auto scrollOwner{std::make_unique<QScrollArea>(tabs_)};
    QScrollArea* scroll{scrollOwner.release()};
    scroll->setWidgetResizable(true);
    auto detailPageOwner{std::make_unique<QWidget>(scroll)};
    QWidget* detailPage{detailPageOwner.release()};
    auto formOwner{std::make_unique<QFormLayout>(detailPage)};
    QFormLayout* form{formOwner.release()};

    titleEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    originalTitleEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    sortTitleEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    taglineEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    plotEdit_ = std::make_unique<QPlainTextEdit>(detailPage).release();
    plotEdit_->setMaximumHeight(90);
    setNameEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    yearSpin_ = std::make_unique<QSpinBox>(detailPage).release();
    yearSpin_->setRange(0, 2100);
    runtimeSpin_ = std::make_unique<QSpinBox>(detailPage).release();
    runtimeSpin_->setRange(0, static_cast<int>(tfm::media::RuntimeSeconds::kMaxSeconds));
    dateEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    dateEdit_->setPlaceholderText(QStringLiteral("YYYY-MM-DD"));
    certEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    statusCombo_ = std::make_unique<QComboBox>(detailPage).release();
    statusCombo_->setEditable(true);
    statusCombo_->addItems({QStringLiteral(""), QStringLiteral("Continuing"),
                            QStringLiteral("Ended"), QStringLiteral("Canceled"),
                            QStringLiteral("Upcoming")});
    editionCombo_ = std::make_unique<QComboBox>(detailPage).release();
    editionCombo_->addItems({QStringLiteral("None"), QStringLiteral("DirectorsCut"),
                             QStringLiteral("Extended"), QStringLiteral("Theatrical"),
                             QStringLiteral("Unrated"), QStringLiteral("Special"),
                             QStringLiteral("Collectors"), QStringLiteral("Remastered"),
                             QStringLiteral("Imax"), QStringLiteral("Custom")});
    customEditionEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    sourceCombo_ = std::make_unique<QComboBox>(detailPage).release();
    sourceCombo_->addItems({QStringLiteral("Unknown"), QStringLiteral("BluRay"),
                            QStringLiteral("UhdBluRay"), QStringLiteral("Dvd"),
                            QStringLiteral("WebDl"), QStringLiteral("WebRip"),
                            QStringLiteral("Hdtv"), QStringLiteral("Vhs"),
                            QStringLiteral("LaserDisc"), QStringLiteral("Cam"),
                            QStringLiteral("DiscStub")});
    directorsEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    writersEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    producersEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    studiosEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    countriesEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    languagesEdit_ = std::make_unique<QLineEdit>(detailPage).release();
    top250Spin_ = std::make_unique<QSpinBox>(detailPage).release();
    top250Spin_->setRange(0, 250);
    playCountSpin_ = std::make_unique<QSpinBox>(detailPage).release();
    playCountSpin_->setRange(0, 100000);
    watchedCheck_ = std::make_unique<QCheckBox>(QStringLiteral("Watched"), detailPage).release();
    noteEdit_ = std::make_unique<QPlainTextEdit>(detailPage).release();
    noteEdit_->setMaximumHeight(64);

    form->addRow(QStringLiteral("Title:"), titleEdit_);
    if (kind_ != EntityEditKind::Episode) {
        form->addRow(QStringLiteral("Original Title:"), originalTitleEdit_);
    }
    if (kind_ == EntityEditKind::Movie) {
        form->addRow(QStringLiteral("Sort Title:"), sortTitleEdit_);
        form->addRow(QStringLiteral("Tagline:"), taglineEdit_);
        form->addRow(QStringLiteral("Movie Set:"), setNameEdit_);
    }
    form->addRow(QStringLiteral("Plot:"), plotEdit_);
    if (kind_ != EntityEditKind::Episode) {
        form->addRow(QStringLiteral("Year (0=unset):"), yearSpin_);
    }
    if (kind_ == EntityEditKind::Movie) {
        form->addRow(QStringLiteral("Runtime (sec):"), runtimeSpin_);
    }
    form->addRow(kind_ == EntityEditKind::Episode ? QStringLiteral("Aired:") : QStringLiteral("Premiered:"),
                 dateEdit_);
    if (kind_ != EntityEditKind::Episode) {
        form->addRow(QStringLiteral("Certification:"), certEdit_);
    }
    if (kind_ == EntityEditKind::TvShow) {
        form->addRow(QStringLiteral("Status:"), statusCombo_);
    }
    if (kind_ == EntityEditKind::Movie) {
        form->addRow(QStringLiteral("Edition:"), editionCombo_);
        form->addRow(QStringLiteral("Custom Edition:"), customEditionEdit_);
    }
    if (kind_ != EntityEditKind::TvShow) {
        form->addRow(QStringLiteral("Media Source:"), sourceCombo_);
        form->addRow(QStringLiteral("Directors:"), directorsEdit_);
        form->addRow(QStringLiteral("Writers:"), writersEdit_);
    }
    if (kind_ == EntityEditKind::Movie) {
        form->addRow(QStringLiteral("Producers:"), producersEdit_);
    }
    if (kind_ != EntityEditKind::Episode) {
        form->addRow(QStringLiteral("Studios:"), studiosEdit_);
        form->addRow(QStringLiteral("Countries:"), countriesEdit_);
        form->addRow(QStringLiteral("Languages:"), languagesEdit_);
    }
    if (kind_ == EntityEditKind::Movie) {
        form->addRow(QStringLiteral("IMDb Top 250:"), top250Spin_);
        form->addRow(QStringLiteral("Play Count:"), playCountSpin_);
    }
    if (kind_ != EntityEditKind::TvShow) {
        form->addRow(QStringLiteral(""), watchedCheck_);
    }
    if (kind_ != EntityEditKind::Episode) {
        form->addRow(QStringLiteral("Note:"), noteEdit_);
    }
    scroll->setWidget(detailPage);
    tabs_->addTab(scroll, QStringLiteral("Details"));

    // Tab 2: Cast
    auto castPageOwner{std::make_unique<QWidget>(tabs_)};
    QWidget* castPage{castPageOwner.release()};
    auto castLayout{std::make_unique<QVBoxLayout>(castPage).release()};
    castTable_ = std::make_unique<QTableWidget>(0, 3, castPage).release();
    castTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("Role"), QStringLiteral("Thumb URL")});
    castTable_->horizontalHeader()->setStretchLastSection(true);
    castLayout->addWidget(castTable_, 1);
    auto castBtns{std::make_unique<QHBoxLayout>().release()};
    QPushButton* addCastBtn{std::make_unique<QPushButton>(QStringLiteral("Add"), castPage).release()};
    QPushButton* rmCastBtn{std::make_unique<QPushButton>(QStringLiteral("Remove"), castPage).release()};
    QPushButton* upCastBtn{std::make_unique<QPushButton>(QStringLiteral("Move Up"), castPage).release()};
    QPushButton* dnCastBtn{std::make_unique<QPushButton>(QStringLiteral("Move Down"), castPage).release()};
    castBtns->addWidget(addCastBtn);
    castBtns->addWidget(rmCastBtn);
    castBtns->addWidget(upCastBtn);
    castBtns->addWidget(dnCastBtn);
    castBtns->addStretch(1);
    castLayout->addLayout(castBtns);
    connect(addCastBtn, &QPushButton::clicked, this, [this]() { addCastRow(); });
    connect(rmCastBtn, &QPushButton::clicked, this, [this]() {
        removeCastRow(castTable_->currentRow());
    });
    connect(upCastBtn, &QPushButton::clicked, this, [this]() {
        moveCastRow(castTable_->currentRow(), -1);
    });
    connect(dnCastBtn, &QPushButton::clicked, this, [this]() {
        moveCastRow(castTable_->currentRow(), 1);
    });
    castPage->setEnabled(kind_ != EntityEditKind::Episode);
    tabs_->addTab(castPage, QStringLiteral("Cast"));

    // Tab 3: Artwork
    auto artPage{std::make_unique<QWidget>(tabs_).release()};
    auto artLayout{std::make_unique<QVBoxLayout>(artPage).release()};
    artworkTable_ = std::make_unique<QTableWidget>(0, 2, artPage).release();
    artworkTable_->setHorizontalHeaderLabels({QStringLiteral("Kind"), QStringLiteral("URL / Path")});
    artworkTable_->horizontalHeader()->setStretchLastSection(true);
    auto artDel{std::make_unique<ComboBoxDelegate>(artKindChoices(), artworkTable_)};
    artworkTable_->setItemDelegateForColumn(0, artDel.release());
    artLayout->addWidget(artworkTable_, 1);
    auto artBtns{std::make_unique<QHBoxLayout>().release()};
    QPushButton* addArtBtn{std::make_unique<QPushButton>(QStringLiteral("Add"), artPage).release()};
    QPushButton* rmArtBtn{std::make_unique<QPushButton>(QStringLiteral("Remove"), artPage).release()};
    artBtns->addWidget(addArtBtn);
    artBtns->addWidget(rmArtBtn);
    artBtns->addStretch(1);
    artLayout->addLayout(artBtns);
    connect(addArtBtn, &QPushButton::clicked, this, [this]() {
        addArtworkRow(tfm::media::ArtworkKind::Poster, QString{});
    });
    connect(rmArtBtn, &QPushButton::clicked, this, [this]() {
        removeArtworkRow(artworkTable_->currentRow());
    });
    artPage->setEnabled(kind_ != EntityEditKind::Episode);
    tabs_->addTab(artPage, QStringLiteral("Artwork"));

    // Tab 4: Trailers
    auto trPage{std::make_unique<QWidget>(tabs_).release()};
    auto trForm{std::make_unique<QFormLayout>(trPage).release()};
    trailerEdit_ = std::make_unique<QLineEdit>(trPage).release();
    trailerEdit_->setPlaceholderText(QStringLiteral("https://... or plugin://..."));
    trailerStatusLabel_ = std::make_unique<QLabel>(trPage).release();
    trForm->addRow(QStringLiteral("Trailer URL:"), trailerEdit_);
    trForm->addRow(QStringLiteral("Validation:"), trailerStatusLabel_);
    connect(trailerEdit_, &QLineEdit::textChanged, this, [this]() { updateTrailerStatus(); });
    trPage->setEnabled(kind_ != EntityEditKind::Episode);
    tabs_->addTab(trPage, QStringLiteral("Trailers"));

    // Tab 5: Media Files (read-only)
    auto mfPage{std::make_unique<QWidget>(tabs_).release()};
    auto mfLayout{std::make_unique<QVBoxLayout>(mfPage).release()};
    mediaFilesTable_ = std::make_unique<QTableWidget>(0, 4, mfPage).release();
    mediaFilesTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Relative Path"), QStringLiteral("Kind"),
         QStringLiteral("Size"), QStringLiteral("Tech Info")});
    mediaFilesTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    mediaFilesTable_->horizontalHeader()->setStretchLastSection(true);
    mfLayout->addWidget(mediaFilesTable_, 1);
    tabs_->addTab(mfPage, QStringLiteral("Media Files"));

    // Tab 6: Tags & IDs
    auto tagPage{std::make_unique<QWidget>(tabs_).release()};
    auto tagLayout{std::make_unique<QVBoxLayout>(tagPage).release()};
    auto tagForm{std::make_unique<QFormLayout>().release()};
    genresEdit_ = std::make_unique<QLineEdit>(tagPage).release();
    tagsEdit_ = std::make_unique<QLineEdit>(tagPage).release();
    epRatingSpin_ = std::make_unique<QDoubleSpinBox>(tagPage).release();
    epRatingSpin_->setRange(0.0, 10.0);
    epRatingSpin_->setSingleStep(0.1);
    if (kind_ != EntityEditKind::Episode) {
        tagForm->addRow(QStringLiteral("Genres:"), genresEdit_);
        tagForm->addRow(QStringLiteral("Tags:"), tagsEdit_);
    } else {
        tagForm->addRow(QStringLiteral("Rating (0-10):"), epRatingSpin_);
    }
    tagLayout->addLayout(tagForm);

    extIdTable_ = std::make_unique<QTableWidget>(0, 3, tagPage).release();
    extIdTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Provider"), QStringLiteral("ID"), QStringLiteral("Primary")});
    extIdTable_->horizontalHeader()->setStretchLastSection(true);
    auto provDel{std::make_unique<ComboBoxDelegate>(providerChoices(), extIdTable_)};
    extIdTable_->setItemDelegateForColumn(0, provDel.release());
    tagLayout->addWidget(extIdTable_, 1);
    auto idBtns{std::make_unique<QHBoxLayout>().release()};
    QPushButton* addIdBtn{std::make_unique<QPushButton>(QStringLiteral("Add ID"), tagPage).release()};
    QPushButton* rmIdBtn{std::make_unique<QPushButton>(QStringLiteral("Remove ID"), tagPage).release()};
    idBtns->addWidget(addIdBtn);
    idBtns->addWidget(rmIdBtn);
    idBtns->addStretch(1);
    tagLayout->addLayout(idBtns);
    connect(addIdBtn, &QPushButton::clicked, this, [this]() {
        addExtIdRow(tfm::media::ExternalProvider::Imdb, QString{}, false);
    });
    connect(rmIdBtn, &QPushButton::clicked, this, [this]() {
        const int r{extIdTable_->currentRow()};
        if (r >= 0) {
            extIdTable_->removeRow(r);
        }
    });

    ratingsTable_ = std::make_unique<QTableWidget>(0, 4, tagPage).release();
    ratingsTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Source"), QStringLiteral("Score"),
         QStringLiteral("Votes"), QStringLiteral("Default")});
    ratingsTable_->horizontalHeader()->setStretchLastSection(true);
    if (kind_ != EntityEditKind::Episode) {
        tagLayout->addWidget(ratingsTable_, 1);
        auto ratBtns{std::make_unique<QHBoxLayout>().release()};
        QPushButton* addRatBtn{std::make_unique<QPushButton>(QStringLiteral("Add Rating"), tagPage).release()};
        QPushButton* rmRatBtn{std::make_unique<QPushButton>(QStringLiteral("Remove Rating"), tagPage).release()};
        ratBtns->addWidget(addRatBtn);
        ratBtns->addWidget(rmRatBtn);
        ratBtns->addStretch(1);
        tagLayout->addLayout(ratBtns);
        connect(addRatBtn, &QPushButton::clicked, this, [this]() {
            addRatingRow(QStringLiteral("imdb"), 0.0, 0U, false);
        });
        connect(rmRatBtn, &QPushButton::clicked, this, [this]() {
            const int r{ratingsTable_->currentRow()};
            if (r >= 0) {
                ratingsTable_->removeRow(r);
            }
        });
    } else {
        ratingsTable_->setVisible(false);
    }
    tabs_->addTab(tagPage, QStringLiteral("Tags & IDs"));

    // Tab 7: Lock & Flags
    auto lockPage{std::make_unique<QWidget>(tabs_).release()};
    auto lockLayout{std::make_unique<QVBoxLayout>(lockPage).release()};
    lockDataCheck_ = std::make_unique<QCheckBox>(
        QStringLiteral("Lock metadata (<lockdata>): prevent automated scraper overwrites"), lockPage).release();
    is3DCheck_ = std::make_unique<QCheckBox>(QStringLiteral("Stereoscopic 3D release"), lockPage).release();
    isOfflineCheck_ = std::make_unique<QCheckBox>(QStringLiteral("Offline / disc stub entry"), lockPage).release();
    writeNfoCheck_ = std::make_unique<QCheckBox>(QStringLiteral("Write NFO file on Save"), lockPage).release();
    lockLayout->addWidget(lockDataCheck_);
    if (kind_ == EntityEditKind::Movie) {
        lockLayout->addWidget(is3DCheck_);
        lockLayout->addWidget(isOfflineCheck_);
    }
    if (kind_ != EntityEditKind::Episode) {
        lockLayout->addWidget(writeNfoCheck_);
    }
    lockLayout->addStretch(1);
    tabs_->addTab(lockPage, QStringLiteral("Lock & Flags"));

    // Validation notice + OK/Cancel buttons
    validationLabel_ = std::make_unique<QLabel>(this).release();
    validationLabel_->setVisible(false);
    root->addWidget(validationLabel_);

    auto btnBox{std::make_unique<QDialogButtonBox>(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, this).release()};
    root->addWidget(btnBox);
    connect(btnBox, &QDialogButtonBox::accepted, this, &EntityEditDialog::onAcceptClicked);
    connect(btnBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void EntityEditDialog::populateMediaFiles(const std::vector<tfm::media::MediaFile>& files) {
    mediaFilesTable_->setRowCount(static_cast<int>(files.size()));
    for (int i{0}; i < static_cast<int>(files.size()); ++i) {
        const tfm::media::MediaFile& mf{files[static_cast<std::size_t>(i)]};
        mediaFilesTable_->setItem(i, 0, std::make_unique<QTableWidgetItem>(toQt(mf.relativePath)).release());
        mediaFilesTable_->setItem(
            i, 1, std::make_unique<QTableWidgetItem>(QString::number(static_cast<int>(mf.kind))).release());
        mediaFilesTable_->setItem(
            i, 2,
            std::make_unique<QTableWidgetItem>(
                QString::fromStdString(tfm::file::formatFileSize(mf.size.value())))
                .release());
        const QString tech{QStringLiteral("%1 %2x%3 %4")
                               .arg(toQt(mf.tech.container))
                               .arg(static_cast<int>(mf.tech.width))
                               .arg(static_cast<int>(mf.tech.height))
                               .arg(toQt(mf.tech.videoCodec))
                               .trimmed()};
        mediaFilesTable_->setItem(i, 3, std::make_unique<QTableWidgetItem>(tech).release());
    }
}

void EntityEditDialog::populateExternalIds(const std::vector<tfm::media::ExternalId>& ids) {
    for (const tfm::media::ExternalId& id : ids) {
        addExtIdRow(id.provider, toQt(id.id), id.isDefault);
    }
}

void EntityEditDialog::populateRatings(const std::vector<tfm::media::RatingEntry>& ratings) {
    for (const tfm::media::RatingEntry& r : ratings) {
        const double score{r.score.has_value() ? static_cast<double>(r.score->value()) : 0.0};
        addRatingRow(toQt(r.source), score, r.votes, r.isDefault);
    }
}

void EntityEditDialog::addCastRow(const QString& name, const QString& role, const QString& thumbUrl) {
    const int r{castTable_->rowCount()};
    castTable_->insertRow(r);
    castTable_->setItem(r, 0, std::make_unique<QTableWidgetItem>(name).release());
    castTable_->setItem(r, 1, std::make_unique<QTableWidgetItem>(role).release());
    castTable_->setItem(r, 2, std::make_unique<QTableWidgetItem>(thumbUrl).release());
}

void EntityEditDialog::moveCastRow(int row, int delta) {
    const int target{row + delta};
    if (row < 0 || row >= castTable_->rowCount() || target < 0 || target >= castTable_->rowCount()) {
        return;
    }
    for (int col{0}; col < 3; ++col) {
        const QString curText{(castTable_->item(row, col) != nullptr) ? castTable_->item(row, col)->text() : QString{}};
        const QString tgtText{(castTable_->item(target, col) != nullptr) ? castTable_->item(target, col)->text() : QString{}};
        castTable_->setItem(row, col, std::make_unique<QTableWidgetItem>(tgtText).release());
        castTable_->setItem(target, col, std::make_unique<QTableWidgetItem>(curText).release());
    }
    castTable_->selectRow(target);
}

void EntityEditDialog::removeCastRow(int row) {
    if (row >= 0 && row < castTable_->rowCount()) {
        castTable_->removeRow(row);
    }
}

void EntityEditDialog::addArtworkRow(tfm::media::ArtworkKind kind, const QString& urlOrPath) {
    const int r{artworkTable_->rowCount()};
    artworkTable_->insertRow(r);
    auto kindItemOwner{std::make_unique<QTableWidgetItem>(artKindLabel(kind))};
    QTableWidgetItem* kindItem{kindItemOwner.release()};
    kindItem->setData(Qt::UserRole, static_cast<int>(kind));
    artworkTable_->setItem(r, 0, kindItem);
    artworkTable_->setItem(r, 1, std::make_unique<QTableWidgetItem>(urlOrPath).release());
}

void EntityEditDialog::removeArtworkRow(int row) {
    if (row >= 0 && row < artworkTable_->rowCount()) {
        artworkTable_->removeRow(row);
    }
}

void EntityEditDialog::addExtIdRow(tfm::media::ExternalProvider provider, const QString& id, bool isPrimary) {
    const int r{extIdTable_->rowCount()};
    extIdTable_->insertRow(r);
    auto provItemOwner{std::make_unique<QTableWidgetItem>(providerLabel(provider))};
    QTableWidgetItem* provItem{provItemOwner.release()};
    provItem->setData(Qt::UserRole, static_cast<int>(provider));
    extIdTable_->setItem(r, 0, provItem);
    extIdTable_->setItem(r, 1, std::make_unique<QTableWidgetItem>(id).release());
    auto chk{std::make_unique<QTableWidgetItem>().release()};
    chk->setFlags(chk->flags() | Qt::ItemIsUserCheckable);
    chk->setCheckState(isPrimary ? Qt::Checked : Qt::Unchecked);
    extIdTable_->setItem(r, 2, chk);
}

void EntityEditDialog::addRatingRow(const QString& source, double score, std::uint32_t votes, bool isDefault) {
    const int r{ratingsTable_->rowCount()};
    ratingsTable_->insertRow(r);
    ratingsTable_->setItem(r, 0, std::make_unique<QTableWidgetItem>(source).release());
    ratingsTable_->setItem(r, 1, std::make_unique<QTableWidgetItem>(QString::number(score, 'f', 1)).release());
    ratingsTable_->setItem(r, 2, std::make_unique<QTableWidgetItem>(QString::number(votes)).release());
    auto chk{std::make_unique<QTableWidgetItem>().release()};
    chk->setFlags(chk->flags() | Qt::ItemIsUserCheckable);
    chk->setCheckState(isDefault ? Qt::Checked : Qt::Unchecked);
    ratingsTable_->setItem(r, 3, chk);
}

void EntityEditDialog::updateTrailerStatus() {
    if (trailerStatusLabel_ == nullptr || trailerEdit_ == nullptr) {
        return;
    }
    if (trailerEdit_->text().trimmed().isEmpty()) {
        trailerStatusLabel_->setText(QStringLiteral("(none)"));
    } else if (isValidTrailerOrEmpty(trailerEdit_->text())) {
        trailerStatusLabel_->setText(QStringLiteral("OK"));
    } else {
        trailerStatusLabel_->setText(QStringLiteral("Invalid URL (must be http(s):// or plugin://)"));
    }
}

bool EntityEditDialog::validateInput(QString& outError) const {
    outError.clear();
    if (toStd(titleEdit_->text()).empty()) {
        outError = QStringLiteral("Title cannot be empty.");
        return false;
    }
    if (kind_ != EntityEditKind::Episode) {
        const int y{yearSpin_->value()};
        if (y != 0 && (y < static_cast<int>(tfm::media::ReleaseYear::kMinYear) ||
                       y > static_cast<int>(tfm::media::ReleaseYear::kMaxYear))) {
            outError = QStringLiteral("Year must be 0 (unset) or between %1 and %2.")
                           .arg(static_cast<int>(tfm::media::ReleaseYear::kMinYear))
                           .arg(static_cast<int>(tfm::media::ReleaseYear::kMaxYear));
            return false;
        }
    }
    const std::string dt{toStd(dateEdit_->text())};
    if (!dt.empty() && !tfm::media::isValidIsoDate(dt)) {
        outError = QStringLiteral("Date must be empty or valid YYYY-MM-DD.");
        return false;
    }
    if (kind_ != EntityEditKind::Episode && !isValidTrailerOrEmpty(trailerEdit_->text())) {
        outError = QStringLiteral("Trailer URL must be empty, http(s)://, or plugin://.");
        return false;
    }
    if (kind_ != EntityEditKind::Episode) {
        for (int r{0}; r < ratingsTable_->rowCount(); ++r) {
            const QTableWidgetItem* const item{ratingsTable_->item(r, 1)};
            if (item == nullptr) {
                continue;
            }
            bool ok{false};
            const double val{item->text().toDouble(&ok)};
            if (!ok || val < 0.0 || val > 10.0) {
                outError = QStringLiteral("Rating score must be between 0.0 and 10.0.");
                return false;
            }
        }
    }
    return true;
}

void EntityEditDialog::onAcceptClicked() {
    QString err{};
    if (!validateInput(err)) {
        validationLabel_->setText(err);
        validationLabel_->setVisible(true);
        return;
    }
    validationLabel_->setVisible(false);
    accept();
}

tfm::media::Movie EntityEditDialog::buildMovie() const {
    tfm::media::Movie m{baseMovie_};
    m.title = toStd(titleEdit_->text());
    m.originalTitle = toStd(originalTitleEdit_->text());
    m.sortTitle = toStd(sortTitleEdit_->text());
    m.tagline = toStd(taglineEdit_->text());
    m.plot = toStd(plotEdit_->toPlainText());
    m.setName = toStd(setNameEdit_->text());
    m.year = (yearSpin_->value() > 0)
                 ? tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yearSpin_->value()))
                 : std::nullopt;
    m.runtime = (runtimeSpin_->value() > 0)
                    ? tfm::media::RuntimeSeconds::create(static_cast<std::uint32_t>(runtimeSpin_->value()))
                    : std::nullopt;
    m.premiered = toStd(dateEdit_->text());
    m.certification = toStd(certEdit_->text());
    m.edition = static_cast<tfm::media::MediaEdition>(editionCombo_->currentIndex());
    m.customEdition = toStd(customEditionEdit_->text());
    m.mediaSource = static_cast<tfm::media::MediaSource>(sourceCombo_->currentIndex());
    m.directors = splitList(directorsEdit_->text());
    m.writers = splitList(writersEdit_->text());
    m.producers = splitList(producersEdit_->text());
    m.studios = splitList(studiosEdit_->text());
    m.countries = splitList(countriesEdit_->text());
    m.spokenLanguages = splitList(languagesEdit_->text());
    m.top250 = static_cast<std::uint16_t>(top250Spin_->value());
    m.playCount = static_cast<std::uint32_t>(playCountSpin_->value());
    m.watched = watchedCheck_->isChecked();
    m.note = toStd(noteEdit_->toPlainText());
    m.trailerUrl = toStd(trailerEdit_->text());
    m.genres = splitList(genresEdit_->text());
    m.tags = splitList(tagsEdit_->text());
    m.lockData = lockDataCheck_->isChecked();
    m.is3D = is3DCheck_->isChecked();
    m.isOffline = isOfflineCheck_->isChecked();

    m.cast.clear();
    for (int r{0}; r < castTable_->rowCount(); ++r) {
        const std::string name{(castTable_->item(r, 0) != nullptr) ? toStd(castTable_->item(r, 0)->text()) : std::string{}};
        if (name.empty()) {
            continue;
        }
        const std::string role{(castTable_->item(r, 1) != nullptr) ? toStd(castTable_->item(r, 1)->text()) : std::string{}};
        const std::string thumb{(castTable_->item(r, 2) != nullptr) ? toStd(castTable_->item(r, 2)->text()) : std::string{}};
        m.cast.push_back(tfm::media::Person{name, role, thumb});
    }

    m.artwork.clear();
    for (int r{0}; r < artworkTable_->rowCount(); ++r) {
        const std::string url{(artworkTable_->item(r, 1) != nullptr) ? toStd(artworkTable_->item(r, 1)->text()) : std::string{}};
        if (url.empty()) {
            continue;
        }
        const QTableWidgetItem* kindItem{artworkTable_->item(r, 0)};
        const auto kind{(kindItem != nullptr)
                            ? static_cast<tfm::media::ArtworkKind>(kindItem->data(Qt::UserRole).toInt())
                            : tfm::media::ArtworkKind::Poster};
        m.artwork.push_back(tfm::media::ArtworkRef{url, kind});
    }

    m.externalIds.clear();
    for (int r{0}; r < extIdTable_->rowCount(); ++r) {
        const std::string id{(extIdTable_->item(r, 1) != nullptr) ? toStd(extIdTable_->item(r, 1)->text()) : std::string{}};
        if (id.empty()) {
            continue;
        }
        const QTableWidgetItem* provItem{extIdTable_->item(r, 0)};
        const auto prov{(provItem != nullptr)
                            ? static_cast<tfm::media::ExternalProvider>(provItem->data(Qt::UserRole).toInt())
                            : tfm::media::ExternalProvider::Custom};
        const bool isPri{(extIdTable_->item(r, 2) != nullptr) &&
                         (extIdTable_->item(r, 2)->checkState() == Qt::Checked)};
        m.externalIds.push_back(tfm::media::ExternalId{id, prov, isPri});
    }

    m.ratings.clear();
    for (int r{0}; r < ratingsTable_->rowCount(); ++r) {
        const std::string src{(ratingsTable_->item(r, 0) != nullptr) ? toStd(ratingsTable_->item(r, 0)->text()) : std::string{}};
        if (src.empty()) {
            continue;
        }
        const double scoreVal{(ratingsTable_->item(r, 1) != nullptr) ? ratingsTable_->item(r, 1)->text().toDouble() : 0.0};
        const std::uint32_t votes{(ratingsTable_->item(r, 2) != nullptr) ? ratingsTable_->item(r, 2)->text().toUInt() : 0U};
        const bool isDef{(ratingsTable_->item(r, 3) != nullptr) &&
                         (ratingsTable_->item(r, 3)->checkState() == Qt::Checked)};
        m.ratings.push_back(tfm::media::RatingEntry{
            src, votes, tfm::media::RatingScore::create(static_cast<float>(scoreVal)), isDef});
    }
    return m;
}

tfm::media::TvShow EntityEditDialog::buildTvShow() const {
    tfm::media::TvShow s{baseShow_};
    s.title = toStd(titleEdit_->text());
    s.originalTitle = toStd(originalTitleEdit_->text());
    s.plot = toStd(plotEdit_->toPlainText());
    s.status = toStd(statusCombo_->currentText());
    s.year = (yearSpin_->value() > 0)
                 ? tfm::media::ReleaseYear::create(static_cast<std::uint16_t>(yearSpin_->value()))
                 : std::nullopt;
    s.premiered = toStd(dateEdit_->text());
    s.certification = toStd(certEdit_->text());
    s.studios = splitList(studiosEdit_->text());
    s.countries = splitList(countriesEdit_->text());
    s.spokenLanguages = splitList(languagesEdit_->text());
    s.note = toStd(noteEdit_->toPlainText());
    s.trailerUrl = toStd(trailerEdit_->text());
    s.genres = splitList(genresEdit_->text());
    s.tags = splitList(tagsEdit_->text());
    s.lockData = lockDataCheck_->isChecked();

    s.cast.clear();
    for (int r{0}; r < castTable_->rowCount(); ++r) {
        const std::string name{(castTable_->item(r, 0) != nullptr) ? toStd(castTable_->item(r, 0)->text()) : std::string{}};
        if (name.empty()) {
            continue;
        }
        const std::string role{(castTable_->item(r, 1) != nullptr) ? toStd(castTable_->item(r, 1)->text()) : std::string{}};
        const std::string thumb{(castTable_->item(r, 2) != nullptr) ? toStd(castTable_->item(r, 2)->text()) : std::string{}};
        s.cast.push_back(tfm::media::Person{name, role, thumb});
    }

    s.artwork.clear();
    for (int r{0}; r < artworkTable_->rowCount(); ++r) {
        const std::string url{(artworkTable_->item(r, 1) != nullptr) ? toStd(artworkTable_->item(r, 1)->text()) : std::string{}};
        if (url.empty()) {
            continue;
        }
        const QTableWidgetItem* kindItem{artworkTable_->item(r, 0)};
        const auto kind{(kindItem != nullptr)
                            ? static_cast<tfm::media::ArtworkKind>(kindItem->data(Qt::UserRole).toInt())
                            : tfm::media::ArtworkKind::Poster};
        s.artwork.push_back(tfm::media::ArtworkRef{url, kind});
    }

    s.externalIds.clear();
    for (int r{0}; r < extIdTable_->rowCount(); ++r) {
        const std::string id{(extIdTable_->item(r, 1) != nullptr) ? toStd(extIdTable_->item(r, 1)->text()) : std::string{}};
        if (id.empty()) {
            continue;
        }
        const QTableWidgetItem* provItem{extIdTable_->item(r, 0)};
        const auto prov{(provItem != nullptr)
                            ? static_cast<tfm::media::ExternalProvider>(provItem->data(Qt::UserRole).toInt())
                            : tfm::media::ExternalProvider::Custom};
        const bool isPri{(extIdTable_->item(r, 2) != nullptr) &&
                         (extIdTable_->item(r, 2)->checkState() == Qt::Checked)};
        s.externalIds.push_back(tfm::media::ExternalId{id, prov, isPri});
    }

    s.ratings.clear();
    for (int r{0}; r < ratingsTable_->rowCount(); ++r) {
        const std::string src{(ratingsTable_->item(r, 0) != nullptr) ? toStd(ratingsTable_->item(r, 0)->text()) : std::string{}};
        if (src.empty()) {
            continue;
        }
        const double scoreVal{(ratingsTable_->item(r, 1) != nullptr) ? ratingsTable_->item(r, 1)->text().toDouble() : 0.0};
        const std::uint32_t votes{(ratingsTable_->item(r, 2) != nullptr) ? ratingsTable_->item(r, 2)->text().toUInt() : 0U};
        const bool isDef{(ratingsTable_->item(r, 3) != nullptr) &&
                         (ratingsTable_->item(r, 3)->checkState() == Qt::Checked)};
        s.ratings.push_back(tfm::media::RatingEntry{
            src, votes, tfm::media::RatingScore::create(static_cast<float>(scoreVal)), isDef});
    }
    return s;
}

tfm::media::Episode EntityEditDialog::buildEpisode() const {
    tfm::media::Episode ep{baseEpisode_};
    ep.title = toStd(titleEdit_->text());
    ep.plot = toStd(plotEdit_->toPlainText());
    ep.aired = toStd(dateEdit_->text());
    ep.mediaSource = static_cast<tfm::media::MediaSource>(sourceCombo_->currentIndex());
    ep.directors = splitList(directorsEdit_->text());
    ep.writers = splitList(writersEdit_->text());
    ep.watched = watchedCheck_->isChecked();
    ep.lockData = lockDataCheck_->isChecked();
    const double rVal{epRatingSpin_->value()};
    ep.rating = (rVal > 0.0) ? tfm::media::RatingScore::create(static_cast<float>(rVal)) : std::nullopt;
    ep.externalIds.clear();
    for (int r{0}; r < extIdTable_->rowCount(); ++r) {
        const std::string id{(extIdTable_->item(r, 1) != nullptr) ? toStd(extIdTable_->item(r, 1)->text()) : std::string{}};
        if (id.empty()) {
            continue;
        }
        const QTableWidgetItem* provItem{extIdTable_->item(r, 0)};
        const auto prov{(provItem != nullptr)
                            ? static_cast<tfm::media::ExternalProvider>(provItem->data(Qt::UserRole).toInt())
                            : tfm::media::ExternalProvider::Custom};
        const bool isPri{(extIdTable_->item(r, 2) != nullptr) &&
                         (extIdTable_->item(r, 2)->checkState() == Qt::Checked)};
        ep.externalIds.push_back(tfm::media::ExternalId{id, prov, isPri});
    }
    return ep;
}

bool EntityEditDialog::writeNfoRequested() const noexcept {
    return (writeNfoCheck_ != nullptr) && writeNfoCheck_->isChecked();
}

void EntityEditDialog::setTitleText(const QString& title) { titleEdit_->setText(title); }
void EntityEditDialog::setDateText(const QString& isoDate) { dateEdit_->setText(isoDate); }
void EntityEditDialog::setYearValue(int year) { yearSpin_->setValue(year); }
void EntityEditDialog::setTrailerUrl(const QString& url) { trailerEdit_->setText(url); }
void EntityEditDialog::setLockData(bool locked) { lockDataCheck_->setChecked(locked); }
void EntityEditDialog::setWriteNfo(bool writeNfo) { writeNfoCheck_->setChecked(writeNfo); }

} // namespace tfm::gui
