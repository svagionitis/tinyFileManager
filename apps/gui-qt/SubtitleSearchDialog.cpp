/// @file SubtitleSearchDialog.cpp
/// @brief Implementation of VLsub-inspired Qt6 SubtitleSearchDialog.
#include "SubtitleSearchDialog.h"

#include <cstdint>

#include <memory>
#include <string>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QVBoxLayout>

#include "ScraperTypes.h"
#include "ScraperValueObjects.h"
#include "SrtCodec.h"
#include "SubtitleDownloader.h"
#include "ThemePalette.h"

namespace tfm::gui {

SubtitleSearchDialog::SubtitleSearchDialog(tfm::qt::FileManagerController& controller,
                                           const QString& videoPath,
                                           QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Subtitle Downloader (OpenSubtitles)"));
    resize(740, 480);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};
    root->addLayout(form);

    auto vidOwner{std::make_unique<QLineEdit>(this)};
    videoEdit_ = vidOwner.release();
    form->addRow(QStringLiteral("Video File:"), videoEdit_);

    auto hashOwner{std::make_unique<QLineEdit>(this)};
    hashEdit_ = hashOwner.release();
    hashEdit_->setReadOnly(true);
    form->addRow(QStringLiteral("OpenSubtitles Hash:"), hashEdit_);

    auto titleOwner{std::make_unique<QLineEdit>(this)};
    titleEdit_ = titleOwner.release();
    form->addRow(QStringLiteral("Title / Show:"), titleEdit_);

    auto seRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* seRow{seRowOwner.release()};
    auto sSpinOwner{std::make_unique<QSpinBox>(this)};
    seasonSpin_ = sSpinOwner.release();
    seasonSpin_->setRange(0, 999);
    seasonSpin_->setPrefix(QStringLiteral("S"));
    seRow->addWidget(seasonSpin_);

    auto eSpinOwner{std::make_unique<QSpinBox>(this)};
    episodeSpin_ = eSpinOwner.release();
    episodeSpin_->setRange(0, 999);
    episodeSpin_->setPrefix(QStringLiteral("E"));
    seRow->addWidget(episodeSpin_);

    auto langOwner{std::make_unique<QComboBox>(this)};
    langCombo_ = langOwner.release();
    langCombo_->addItems({QStringLiteral("en"), QStringLiteral("el"), QStringLiteral("es"),
                          QStringLiteral("fr"), QStringLiteral("de"), QStringLiteral("it"),
                          QStringLiteral("pt"), QStringLiteral("ja")});
    seRow->addWidget(langCombo_);

    auto hiOwner{std::make_unique<QComboBox>(this)};
    hiCombo_ = hiOwner.release();
    hiCombo_->addItem(QStringLiteral("HI: Include"),
                      static_cast<int>(tfm::scraper::HearingImpairedPolicy::Include));
    hiCombo_->addItem(QStringLiteral("HI: Exclude"),
                      static_cast<int>(tfm::scraper::HearingImpairedPolicy::Exclude));
    hiCombo_->addItem(QStringLiteral("HI: Only"),
                      static_cast<int>(tfm::scraper::HearingImpairedPolicy::Only));
    seRow->addWidget(hiCombo_);
    form->addRow(QStringLiteral("Episode / Lang:"), seRow);

    auto tableOwner{std::make_unique<QTableView>(this)};
    resultsView_ = tableOwner.release();
    resultsView_->setModel(controller_.subtitleModel());
    resultsView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    resultsView_->horizontalHeader()->setStretchLastSection(true);
    enableSmoothScroll(resultsView_);
    root->addWidget(resultsView_, 1);

    auto liveOwner{std::make_unique<QPlainTextEdit>(this)};
    livePreview_ = liveOwner.release();
    livePreview_->setReadOnly(true);
    livePreview_->setMaximumHeight(110);
    livePreview_->setPlaceholderText(
        QStringLiteral("Live Whisper captions will stream here when generating subtitles..."));
    root->addWidget(livePreview_);

    connect(&controller_, &tfm::qt::FileManagerController::liveCueReady, this,
            [this](qint64 startMs, qint64 endMs, const QString& text) {
                char sBuf[tfm::media::SrtCodec::kTimestampLen]{};
                char eBuf[tfm::media::SrtCodec::kTimestampLen]{};
                tfm::media::SrtCodec::formatTimestamp(
                    (startMs > 0) ? static_cast<std::uint64_t>(startMs) : 0U, sBuf);
                tfm::media::SrtCodec::formatTimestamp(
                    (endMs > 0) ? static_cast<std::uint64_t>(endMs) : 0U, eBuf);
                livePreview_->appendPlainText(
                    QStringLiteral("[%1 --> %2] %3")
                        .arg(QString::fromLatin1(sBuf, 12))
                        .arg(QString::fromLatin1(eBuf, 12))
                        .arg(text));
            });

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    auto closeOwner{std::make_unique<QPushButton>(QStringLiteral("Close"), this)};
    QPushButton* closeBtn{closeOwner.release()};
    btnRow->addStretch(1);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    if (!videoPath.isEmpty()) {
        loadVideoPath(videoPath);
    }
}

void SubtitleSearchDialog::loadVideoPath(const QString& videoPath) {
    videoEdit_->setText(videoPath);
    hashEdit_->setText(controller_.computeSubHash(videoPath));
    const std::string pathStd{videoPath.toUtf8().constData()};
    const tfm::scraper::SubtitleQuery parsed{
        tfm::scraper::SubtitleDownloader::parseQueryFromPath(pathStd)};
    titleEdit_->setText(QString::fromUtf8(parsed.title.c_str()));
    seasonSpin_->setValue(static_cast<int>(parsed.seasonNumber));
    episodeSpin_->setValue(static_cast<int>(parsed.episodeNumber));
}

QString SubtitleSearchDialog::movieHashText() const {
    return hashEdit_->text();
}

tfm::scraper::SubtitleQuery SubtitleSearchDialog::buildQuery(
    tfm::scraper::SubtitleSearchMode mode) const {
    tfm::scraper::SubtitleQuery q{};
    q.searchMode = mode;
    q.movieHash = hashEdit_->text().toUtf8().constData();
    q.title = titleEdit_->text().toUtf8().constData();
    q.seasonNumber = static_cast<std::uint16_t>(seasonSpin_->value());
    q.episodeNumber = static_cast<std::uint16_t>(episodeSpin_->value());
    const std::string langStd{langCombo_->currentText().toUtf8().constData()};
    const auto lang{tfm::scraper::LanguageCode::create(langStd)};
    q.languages = {lang.has_value() ? *lang : tfm::scraper::LanguageCode::english()};
    q.hiPolicy = static_cast<tfm::scraper::HearingImpairedPolicy>(
        hiCombo_->currentData().toInt());
    return q;
}

QString SubtitleSearchDialog::livePreviewText() const {
    return (livePreview_ != nullptr) ? livePreview_->toPlainText() : QString{};
}

} // namespace tfm::gui
