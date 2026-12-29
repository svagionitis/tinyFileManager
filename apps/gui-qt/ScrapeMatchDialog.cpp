/// @file ScrapeMatchDialog.cpp
/// @brief Implementation of Tier 3 Qt6 Interactive Scrape & Match Dialog.
#include "ScrapeMatchDialog.h"

#include <cstddef>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <QAbstractItemView>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QPixmap>
#include <QSplitter>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include "ThemePalette.h"

#include "ScrapeCandidateModel.h"

namespace tfm::gui {

ScrapeMatchDialog::ScrapeMatchDialog(tfm::qt::FileManagerController& controller,
                                     tfm::scraper::ScraperMediaKind kind,
                                     int sourceRow,
                                     QWidget* parent)
    : QDialog{parent}
    , controller_{controller}
    , kind_{kind}
    , sourceRow_{sourceRow} {
    setWindowTitle(QStringLiteral("Interactive Scrape & Match"));
    resize(880, 640);
    setupUi();
    prefillTargetQuery();

    connect(&controller_, &tfm::qt::FileManagerController::scrapeSearchCompleted,
            this, [this](int count, const QString& errMsg) {
                if (!errMsg.isEmpty()) {
                    statusLabel_->setText(errMsg);
                } else {
                    statusLabel_->setText(
                        QStringLiteral("Found %1 candidate(s). Pick a match to inspect fields.").arg(count));
                }
                if (count > 0 && candidateList_ != nullptr && candidateList_->model() != nullptr) {
                    const QModelIndex first{candidateList_->model()->index(0, 0)};
                    candidateList_->setCurrentIndex(first);
                }
            });

    connect(&controller_, &tfm::qt::FileManagerController::scrapePosterReady,
            this, &ScrapeMatchDialog::onPosterReady);
}

void ScrapeMatchDialog::setupUi() {
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    // Stage 1: Search bar.
    auto searchBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* searchBar{searchBarOwner.release()};

    auto provOwner{std::make_unique<QComboBox>(this)};
    providerCombo_ = provOwner.release();
    providerCombo_->addItems(controller_.availableScrapers(kind_));
    searchBar->addWidget(providerCombo_);

    auto queryOwner{std::make_unique<QLineEdit>(this)};
    queryEdit_ = queryOwner.release();
    queryEdit_->setPlaceholderText(QStringLiteral("Title to search..."));
    searchBar->addWidget(queryEdit_, 1);

    auto yearOwner{std::make_unique<QSpinBox>(this)};
    yearSpin_ = yearOwner.release();
    yearSpin_->setRange(0, 2150);
    yearSpin_->setSpecialValueText(QStringLiteral("Any Year"));
    yearSpin_->setValue(0);
    searchBar->addWidget(yearSpin_);

    auto langOwner{std::make_unique<QComboBox>(this)};
    langCombo_ = langOwner.release();
    langCombo_->addItems(QStringList{
        QStringLiteral("en"), QStringLiteral("de"), QStringLiteral("fr"),
        QStringLiteral("es"), QStringLiteral("it"), QStringLiteral("ja"),
        QStringLiteral("el")});
    searchBar->addWidget(langCombo_);

    auto searchBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Search"), this)};
    searchBtn_ = searchBtnOwner.release();
    searchBtn_->setDefault(true);
    searchBar->addWidget(searchBtn_);
    root->addLayout(searchBar);

    auto statusOwner{std::make_unique<QLabel>(
        QStringLiteral("Enter a title and click Search to find matches."), this)};
    statusLabel_ = statusOwner.release();
    root->addWidget(statusLabel_);

    // Stage 2: Candidate picker + poster/plot preview.
    auto midSplitOwner{std::make_unique<QSplitter>(Qt::Horizontal, this)};
    QSplitter* midSplit{midSplitOwner.release()};

    auto listOwner{std::make_unique<QListView>(midSplit)};
    candidateList_ = listOwner.release();
    candidateList_->setModel(controller_.scrapeCandidateModel());
    candidateList_->setSelectionMode(QAbstractItemView::SingleSelection);
    candidateList_->setUniformItemSizes(true);
    enableSmoothScroll(candidateList_);
    midSplit->addWidget(candidateList_);

    auto detailWrapOwner{std::make_unique<QWidget>(midSplit)};
    QWidget* detailWrap{detailWrapOwner.release()};
    auto detailRowOwner{std::make_unique<QHBoxLayout>(detailWrap)};
    QHBoxLayout* detailRow{detailRowOwner.release()};

    auto posterOwner{std::make_unique<QLabel>(QStringLiteral("No Poster"), detailWrap)};
    posterLabel_ = posterOwner.release();
    posterLabel_->setFixedSize(140, 210);
    posterLabel_->setAlignment(Qt::AlignCenter);
    posterLabel_->setFrameShape(QFrame::StyledPanel);
    detailRow->addWidget(posterLabel_);

    auto textColOwner{std::make_unique<QVBoxLayout>()};
    QVBoxLayout* textCol{textColOwner.release()};
    auto hdrOwner{std::make_unique<QLabel>(QStringLiteral("Select a candidate"), detailWrap)};
    metaHeaderLabel_ = hdrOwner.release();
    metaHeaderLabel_->setWordWrap(true);
    QFont boldFont{metaHeaderLabel_->font()};
    boldFont.setBold(true);
    metaHeaderLabel_->setFont(boldFont);
    textCol->addWidget(metaHeaderLabel_);

    auto overviewOwner{std::make_unique<QPlainTextEdit>(detailWrap)};
    overviewEdit_ = overviewOwner.release();
    overviewEdit_->setReadOnly(true);
    overviewEdit_->setPlaceholderText(QStringLiteral("Candidate plot / synopsis preview..."));
    textCol->addWidget(overviewEdit_, 1);

    auto pinRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* pinRow{pinRowOwner.release()};
    auto pinBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Pin Match"), detailWrap)};
    pinBtn_ = pinBtnOwner.release();
    pinBtn_->setObjectName(QStringLiteral("pinMatchBtn"));
    auto rejBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Reject Candidate"), detailWrap)};
    rejectBtn_ = rejBtnOwner.release();
    rejectBtn_->setObjectName(QStringLiteral("rejectCandidateBtn"));
    pinRow->addWidget(pinBtn_);
    pinRow->addWidget(rejectBtn_);
    pinRow->addStretch(1);
    textCol->addLayout(pinRow);
    connect(pinBtn_, &QPushButton::clicked, this, &ScrapeMatchDialog::onPinClicked);
    connect(rejectBtn_, &QPushButton::clicked, this, &ScrapeMatchDialog::onRejectClicked);

    detailRow->addLayout(textCol, 1);

    midSplit->addWidget(detailWrap);
    midSplit->setSizes(QList<int>{340, 500});
    root->addWidget(midSplit, 2);

    // Stage 3: Field selection & overwrite controls.
    auto ctrlBarOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* ctrlBar{ctrlBarOwner.release()};

    auto owOwner{std::make_unique<QComboBox>(this)};
    overwriteCombo_ = owOwner.release();
    overwriteCombo_->addItem(QStringLiteral("Overwrite selected fields"));
    overwriteCombo_->addItem(QStringLiteral("Fill empty fields only"));
    ctrlBar->addWidget(overwriteCombo_);

    auto allBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Select All"), this)};
    QPushButton* allBtn{allBtnOwner.release()};
    ctrlBar->addWidget(allBtn);

    auto noneBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Select None"), this)};
    QPushButton* noneBtn{noneBtnOwner.release()};
    ctrlBar->addWidget(noneBtn);

    auto chgBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Changed Only"), this)};
    QPushButton* chgBtn{chgBtnOwner.release()};
    ctrlBar->addWidget(chgBtn);

    ctrlBar->addStretch(1);

    auto nfoCheckOwner{std::make_unique<QCheckBox>(QStringLiteral("Write NFO after apply"), this)};
    writeNfoCheck_ = nfoCheckOwner.release();
    writeNfoCheck_->setVisible(kind_ == tfm::scraper::ScraperMediaKind::Movie);
    ctrlBar->addWidget(writeNfoCheck_);
    root->addLayout(ctrlBar);

    auto diffOwner{std::make_unique<QTableWidget>(0, 3, this)};
    diffTable_ = diffOwner.release();
    diffTable_->setHorizontalHeaderLabels(
        QStringList{QStringLiteral("Field"), QStringLiteral("Current"), QStringLiteral("Scraped")});
    diffTable_->horizontalHeader()->setStretchLastSection(true);
    diffTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    diffTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    root->addWidget(diffTable_, 2);

    // Bottom dialog buttons.
    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    btnRow->addStretch(1);

    auto applyOwner{std::make_unique<QPushButton>(QStringLiteral("Apply Selected Fields"), this)};
    applyBtn_ = applyOwner.release();
    applyBtn_->setEnabled(false);
    btnRow->addWidget(applyBtn_);

    auto cancelOwner{std::make_unique<QPushButton>(QStringLiteral("Cancel"), this)};
    QPushButton* cancelBtn{cancelOwner.release()};
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    connect(searchBtn_, &QPushButton::clicked, this, &ScrapeMatchDialog::onSearchClicked);
    connect(queryEdit_, &QLineEdit::returnPressed, this, &ScrapeMatchDialog::onSearchClicked);
    connect(allBtn, &QPushButton::clicked, this, [this]() { setAllFieldsChecked(true); });
    connect(noneBtn, &QPushButton::clicked, this, [this]() { setAllFieldsChecked(false); });
    connect(chgBtn, &QPushButton::clicked, this, &ScrapeMatchDialog::selectChangedFields);
    connect(diffTable_, &QTableWidget::itemChanged, this, [this]() { updateApplyEnabled(); });
    connect(applyBtn_, &QPushButton::clicked, this, [this]() {
        (void)applySelection();
        accept();
    });
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);

    if (candidateList_->selectionModel() != nullptr) {
        connect(candidateList_->selectionModel(), &QItemSelectionModel::currentRowChanged,
                this, [this](const QModelIndex& cur, const QModelIndex&) {
                    onCandidateChanged(cur);
                });
    }
}

void ScrapeMatchDialog::prefillTargetQuery() {
    if (kind_ == tfm::scraper::ScraperMediaKind::Movie) {
        const tfm::media::Movie* m{controller_.movieModel()->movieAt(sourceRow_)};
        if (m != nullptr) {
            setSearchQuery(QString::fromUtf8(m->title.c_str(), static_cast<qsizetype>(m->title.size())),
                           m->year.has_value() ? static_cast<int>(m->year->value()) : 0);
        }
        return;
    }
    if (kind_ == tfm::scraper::ScraperMediaKind::TvShow) {
        const tfm::media::TvShow* s{controller_.tvShowModel()->showAt(sourceRow_)};
        if (s != nullptr) {
            setSearchQuery(QString::fromUtf8(s->title.c_str(), static_cast<qsizetype>(s->title.size())),
                           s->year.has_value() ? static_cast<int>(s->year->value()) : 0);
        }
        return;
    }
    const tfm::media::Song* song{controller_.musicModel()->songAt(sourceRow_)};
    if (song != nullptr) {
        setSearchQuery(QString::fromUtf8(song->title.c_str(), static_cast<qsizetype>(song->title.size())),
                       song->year.has_value() ? static_cast<int>(song->year->value()) : 0);
    }
}

void ScrapeMatchDialog::setSearchQuery(const QString& title, int year) {
    if (queryEdit_ != nullptr) {
        queryEdit_->setText(title);
    }
    if (yearSpin_ != nullptr) {
        yearSpin_->setValue(year >= 1888 && year <= 2150 ? year : 0);
    }
}

void ScrapeMatchDialog::triggerSearch() {
    onSearchClicked();
}

void ScrapeMatchDialog::onSearchClicked() {
    selectedCandidateRow_ = -1;
    hasFetchedDetails_ = false;
    diffKeys_.clear();
    if (diffTable_ != nullptr) {
        diffTable_->setRowCount(0);
    }
    updateApplyEnabled();

    const QString provider{providerCombo_ != nullptr ? providerCombo_->currentText() : QStringLiteral("all")};
    const QString title{queryEdit_ != nullptr ? queryEdit_->text().trimmed() : QString{}};
    const int year{yearSpin_ != nullptr ? yearSpin_->value() : 0};
    const QString lang{langCombo_ != nullptr ? langCombo_->currentText() : QStringLiteral("en")};
    statusLabel_->setText(QStringLiteral("Searching %1 for \"%2\"...").arg(provider, title));
    controller_.searchScrapeMatches(provider, kind_, title, year, lang);
}

void ScrapeMatchDialog::onCandidateChanged(const QModelIndex& current) {
    if (!current.isValid()) {
        return;
    }
    (void)selectCandidate(current.row());
}

bool ScrapeMatchDialog::selectCandidate(int row) {
    const tfm::scraper::SearchResult* cand{controller_.scrapeCandidateModel()->candidateAt(row)};
    if (cand == nullptr) {
        selectedCandidateRow_ = -1;
        hasFetchedDetails_ = false;
        updateApplyEnabled();
        return false;
    }
    selectedCandidateRow_ = row;

    QString hdr{QString::fromUtf8(cand->title.c_str(), static_cast<qsizetype>(cand->title.size()))};
    if (cand->year.has_value()) {
        hdr.append(QStringLiteral(" (%1)").arg(static_cast<int>(cand->year->value())));
    }
    if (!cand->originalTitle.empty() && cand->originalTitle != cand->title) {
        hdr.append(QStringLiteral("\nOriginal: %1")
                       .arg(QString::fromUtf8(cand->originalTitle.c_str(),
                                              static_cast<qsizetype>(cand->originalTitle.size()))));
    }
    if (!cand->externalId.id.empty()) {
        const std::string_view provSlug{tfm::media::providerSlug(cand->externalId.provider)};
        hdr.append(QStringLiteral("\nID: %1:%2")
                       .arg(QString::fromUtf8(provSlug.data(), static_cast<qsizetype>(provSlug.size())),
                            QString::fromUtf8(cand->externalId.id.c_str(),
                                              static_cast<qsizetype>(cand->externalId.id.size()))));
    }
    metaHeaderLabel_->setText(hdr);
    overviewEdit_->setPlainText(
        QString::fromUtf8(cand->overview.c_str(), static_cast<qsizetype>(cand->overview.size())));

    currentPosterUrl_ =
        QString::fromUtf8(cand->posterUrl.c_str(), static_cast<qsizetype>(cand->posterUrl.size()));
    updatePosterLabel(currentPosterUrl_);
    if (!currentPosterUrl_.isEmpty()) {
        controller_.fetchScrapePoster(currentPosterUrl_);
    }

    const QString lang{langCombo_ != nullptr ? langCombo_->currentText() : QStringLiteral("en")};
    QString errMsg{};
    hasFetchedDetails_ = false;
    std::vector<tfm::scraper::FieldDiffRow> diffs{};

    if (kind_ == tfm::scraper::ScraperMediaKind::Movie) {
        fetchedMovie_ = tfm::media::Movie{};
        if (controller_.fetchScrapeMovie(row, lang, fetchedMovie_, errMsg)) {
            hasFetchedDetails_ = true;
            const tfm::media::Movie* cur{controller_.movieModel()->movieAt(sourceRow_)};
            const tfm::media::Movie emptyMovie{};
            diffs = tfm::scraper::MetadataMerge::diffMovie(cur != nullptr ? *cur : emptyMovie, fetchedMovie_);
            if (overviewEdit_->toPlainText().isEmpty() && !fetchedMovie_.plot.empty()) {
                overviewEdit_->setPlainText(QString::fromUtf8(
                    fetchedMovie_.plot.c_str(), static_cast<qsizetype>(fetchedMovie_.plot.size())));
            }
        }
    } else if (kind_ == tfm::scraper::ScraperMediaKind::TvShow) {
        fetchedShow_ = tfm::media::TvShow{};
        if (controller_.fetchScrapeShow(row, lang, fetchedShow_, errMsg)) {
            hasFetchedDetails_ = true;
            const tfm::media::TvShow* cur{controller_.tvShowModel()->showAt(sourceRow_)};
            const tfm::media::TvShow emptyShow{};
            diffs = tfm::scraper::MetadataMerge::diffTvShow(cur != nullptr ? *cur : emptyShow, fetchedShow_);
            if (overviewEdit_->toPlainText().isEmpty() && !fetchedShow_.plot.empty()) {
                overviewEdit_->setPlainText(QString::fromUtf8(
                    fetchedShow_.plot.c_str(), static_cast<qsizetype>(fetchedShow_.plot.size())));
            }
        }
    } else {
        fetchedSong_ = tfm::media::Song{};
        if (controller_.fetchScrapeSong(row, lang, fetchedSong_, errMsg)) {
            hasFetchedDetails_ = true;
            const tfm::media::Song* cur{controller_.musicModel()->songAt(sourceRow_)};
            const tfm::media::Song emptySong{};
            diffs = tfm::scraper::MetadataMerge::diffSong(cur != nullptr ? *cur : emptySong, fetchedSong_);
        }
    }

    if (!hasFetchedDetails_) {
        statusLabel_->setText(errMsg.isEmpty() ? QStringLiteral("Failed to fetch candidate details") : errMsg);
        diffTable_->setRowCount(0);
        diffKeys_.clear();
    } else {
        statusLabel_->setText(QStringLiteral("Review field differences and click Apply."));
        populateDiffTable(diffs);
    }
    updateApplyEnabled();
    return hasFetchedDetails_;
}

void ScrapeMatchDialog::onPinClicked() {
    const tfm::scraper::SearchResult* cand{
        controller_.scrapeCandidateModel()->candidateAt(selectedCandidateRow_)};
    if (cand == nullptr) {
        statusLabel_->setText(QStringLiteral("Select a candidate to pin"));
        return;
    }
    const QString prov{cand->providerId.has_value()
                           ? QString::fromUtf8(cand->providerId->view().data(),
                                               static_cast<qsizetype>(cand->providerId->view().size()))
                           : QString::fromUtf8(
                                 tfm::media::providerSlug(cand->externalId.provider).data(),
                                 static_cast<qsizetype>(
                                     tfm::media::providerSlug(cand->externalId.provider).size()))};
    const QString extId{QString::fromUtf8(cand->externalId.id.c_str())};
    const bool ok{controller_.pinScrapeCandidate(
        kind_, queryEdit_->text().trimmed(), yearSpin_->value(), prov, extId)};
    statusLabel_->setText(ok ? QStringLiteral("Pinned %1:%2").arg(prov, extId)
                             : QStringLiteral("Failed to pin candidate"));
}

void ScrapeMatchDialog::onRejectClicked() {
    const tfm::scraper::SearchResult* cand{
        controller_.scrapeCandidateModel()->candidateAt(selectedCandidateRow_)};
    if (cand == nullptr) {
        statusLabel_->setText(QStringLiteral("Select a candidate to reject"));
        return;
    }
    const QString prov{cand->providerId.has_value()
                           ? QString::fromUtf8(cand->providerId->view().data(),
                                               static_cast<qsizetype>(cand->providerId->view().size()))
                           : QString::fromUtf8(
                                 tfm::media::providerSlug(cand->externalId.provider).data(),
                                 static_cast<qsizetype>(
                                     tfm::media::providerSlug(cand->externalId.provider).size()))};
    const QString extId{QString::fromUtf8(cand->externalId.id.c_str())};
    const bool ok{controller_.rejectScrapeCandidate(
        kind_, queryEdit_->text().trimmed(), yearSpin_->value(), prov, extId)};
    statusLabel_->setText(ok ? QStringLiteral("Rejected %1:%2").arg(prov, extId)
                             : QStringLiteral("Failed to reject candidate"));
}

void ScrapeMatchDialog::onPosterReady(const QString& posterUrl) {
    if (posterUrl == currentPosterUrl_) {
        updatePosterLabel(posterUrl);
    }
}

void ScrapeMatchDialog::updatePosterLabel(const QString& posterUrl) {
    if (posterLabel_ == nullptr) {
        return;
    }
    if (!posterUrl.isEmpty()) {
        QPixmap pm{};
        if (controller_.artworkCache().get(posterUrl.toUtf8().toStdString(), pm) && !pm.isNull()) {
            posterLabel_->setPixmap(pm.scaled(posterLabel_->size(), Qt::KeepAspectRatio,
                                              Qt::SmoothTransformation));
            return;
        }
    }
    posterLabel_->setPixmap(QPixmap{});
    posterLabel_->setText(QStringLiteral("No Poster"));
}

void ScrapeMatchDialog::populateDiffTable(const std::vector<tfm::scraper::FieldDiffRow>& rows) {
    diffTable_->blockSignals(true);
    diffTable_->setRowCount(static_cast<int>(rows.size()));
    diffKeys_.clear();
    diffKeys_.reserve(rows.size());

    for (std::size_t i{0U}; i < rows.size(); ++i) {
        const tfm::scraper::FieldDiffRow& r{rows[i]};
        diffKeys_.push_back(r.fieldKey);
        const int rowIdx{static_cast<int>(i)};

        auto fieldOwner{std::make_unique<QTableWidgetItem>(
            QString::fromUtf8(r.fieldLabel.c_str(), static_cast<qsizetype>(r.fieldLabel.size())))};
        QTableWidgetItem* fieldItem{fieldOwner.release()};
        fieldItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        fieldItem->setCheckState(!r.scrapedEmpty ? Qt::Checked : Qt::Unchecked);
        diffTable_->setItem(rowIdx, 0, fieldItem);

        auto curOwner{std::make_unique<QTableWidgetItem>(
            QString::fromUtf8(r.currentSummary.c_str(), static_cast<qsizetype>(r.currentSummary.size())))};
        diffTable_->setItem(rowIdx, 1, curOwner.release());

        auto scrOwner{std::make_unique<QTableWidgetItem>(
            QString::fromUtf8(r.scrapedSummary.c_str(), static_cast<qsizetype>(r.scrapedSummary.size())))};
        diffTable_->setItem(rowIdx, 2, scrOwner.release());
    }
    diffTable_->blockSignals(false);
}

void ScrapeMatchDialog::setAllFieldsChecked(bool checked) {
    if (diffTable_ == nullptr) {
        return;
    }
    diffTable_->blockSignals(true);
    for (int r{0}; r < diffTable_->rowCount(); ++r) {
        QTableWidgetItem* item{diffTable_->item(r, 0)};
        if (item != nullptr) {
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
        }
    }
    diffTable_->blockSignals(false);
    updateApplyEnabled();
}

void ScrapeMatchDialog::selectChangedFields() {
    if (diffTable_ == nullptr) {
        return;
    }
    diffTable_->blockSignals(true);
    for (int r{0}; r < diffTable_->rowCount(); ++r) {
        QTableWidgetItem* fieldItem{diffTable_->item(r, 0)};
        QTableWidgetItem* curItem{diffTable_->item(r, 1)};
        QTableWidgetItem* scrItem{diffTable_->item(r, 2)};
        if (fieldItem == nullptr || curItem == nullptr || scrItem == nullptr) {
            continue;
        }
        const bool hasScraped{!scrItem->text().isEmpty()};
        const bool differs{curItem->text() != scrItem->text()};
        fieldItem->setCheckState((hasScraped && differs) ? Qt::Checked : Qt::Unchecked);
    }
    diffTable_->blockSignals(false);
    updateApplyEnabled();
}

QString ScrapeMatchDialog::candidateOverviewText() const {
    return overviewEdit_ != nullptr ? overviewEdit_->toPlainText() : QString{};
}

int ScrapeMatchDialog::fieldRowCount() const {
    return diffTable_ != nullptr ? diffTable_->rowCount() : 0;
}

void ScrapeMatchDialog::setFieldChecked(const QString& fieldKey, bool checked) {
    if (diffTable_ == nullptr) {
        return;
    }
    const std::string keyUtf8{fieldKey.toUtf8().toStdString()};
    for (std::size_t i{0U}; i < diffKeys_.size(); ++i) {
        if (diffKeys_[i] == keyUtf8) {
            QTableWidgetItem* item{diffTable_->item(static_cast<int>(i), 0)};
            if (item != nullptr) {
                item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
            }
            break;
        }
    }
    updateApplyEnabled();
}

tfm::scraper::ScrapeFieldMask ScrapeMatchDialog::fieldMask() const {
    tfm::scraper::ScrapeFieldMask mask{tfm::scraper::ScrapeFieldMask::none()};
    if (diffTable_ == nullptr) {
        return mask;
    }
    for (std::size_t i{0U}; i < diffKeys_.size(); ++i) {
        const QTableWidgetItem* item{diffTable_->item(static_cast<int>(i), 0)};
        if (item != nullptr && item->checkState() == Qt::Checked) {
            (void)mask.setByKey(diffKeys_[i], true);
        }
    }
    return mask;
}

tfm::scraper::OverwriteMode ScrapeMatchDialog::overwriteMode() const noexcept {
    if (overwriteCombo_ != nullptr && overwriteCombo_->currentIndex() == 1) {
        return tfm::scraper::OverwriteMode::FillEmptyOnly;
    }
    return tfm::scraper::OverwriteMode::OverwriteAll;
}

void ScrapeMatchDialog::setOverwriteMode(tfm::scraper::OverwriteMode mode) {
    if (overwriteCombo_ != nullptr) {
        overwriteCombo_->setCurrentIndex(mode == tfm::scraper::OverwriteMode::FillEmptyOnly ? 1 : 0);
    }
}

void ScrapeMatchDialog::updateApplyEnabled() {
    if (applyBtn_ != nullptr) {
        applyBtn_->setEnabled(hasFetchedDetails_ && fieldMask().anySelected());
    }
}

int ScrapeMatchDialog::applySelection() {
    if (!hasFetchedDetails_) {
        return 0;
    }
    const tfm::scraper::ScrapeFieldMask mask{fieldMask()};
    if (!mask.anySelected()) {
        return 0;
    }
    const tfm::scraper::OverwriteMode mode{overwriteMode()};
    if (kind_ == tfm::scraper::ScraperMediaKind::Movie) {
        const bool writeNfo{writeNfoCheck_ != nullptr && writeNfoCheck_->isChecked()};
        return controller_.applyScrapedMovie(sourceRow_, fetchedMovie_, mask, mode, writeNfo);
    }
    if (kind_ == tfm::scraper::ScraperMediaKind::TvShow) {
        return controller_.applyScrapedShow(sourceRow_, fetchedShow_, mask, mode);
    }
    return controller_.applyScrapedSong(sourceRow_, fetchedSong_, mask, mode);
}

} // namespace tfm::gui
