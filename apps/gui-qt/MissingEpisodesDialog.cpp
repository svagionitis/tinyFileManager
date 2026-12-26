/// @file MissingEpisodesDialog.cpp
/// @brief Implementation of MissingEpisodesDialog.
#include "MissingEpisodesDialog.h"

#include <memory>
#include <string>

#include <QDate>
#include <QHBoxLayout>
#include <QLatin1Char>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>

namespace tfm::gui {

MissingEpisodesDialog::MissingEpisodesDialog(tfm::qt::FileManagerController& controller,
                                             int showRow,
                                             QWidget* parent)
    : QDialog{parent}
    , controller_{controller}
    , showRow_{showRow}
    , todayIso_{QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")).toStdString()} {
    const tfm::media::TvShow* show{controller_.tvShowModel()->showAt(showRow_)};
    const QString showTitle{
        (show != nullptr)
            ? QString::fromUtf8(show->title.c_str(), static_cast<qsizetype>(show->title.size()))
            : QString{}};
    setWindowTitle(tr("Missing Episodes - %1").arg(showTitle));
    resize(520, 360);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto topOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* top{topOwner.release()};
    auto spCheckOwner{std::make_unique<QCheckBox>(tr("Include Specials"), this)};
    spCheck_ = spCheckOwner.release();
    auto unCheckOwner{std::make_unique<QCheckBox>(tr("Include Unaired"), this)};
    unCheck_ = unCheckOwner.release();
    top->addWidget(spCheck_);
    top->addWidget(unCheck_);
    top->addStretch(1);
    root->addLayout(top);

    auto summaryOwner{std::make_unique<QLabel>(this)};
    summaryLbl_ = summaryOwner.release();
    root->addWidget(summaryLbl_);

    auto listOwner{std::make_unique<QPlainTextEdit>(this)};
    listEdit_ = listOwner.release();
    listEdit_->setReadOnly(true);
    root->addWidget(listEdit_, 1);

    connect(spCheck_, &QCheckBox::toggled, this, [this](bool) { refresh(); });
    connect(unCheck_, &QCheckBox::toggled, this, [this](bool) { refresh(); });
    refresh();
}

void MissingEpisodesDialog::refresh() {
    tfm::media::MissingEpisodeOptions opts{};
    opts.includeSpecials = spCheck_->isChecked();
    opts.includeUnaired = unCheck_->isChecked();
    opts.todayIso = todayIso_;
    const tfm::media::MissingEpisodeReport report{
        controller_.detectMissingEpisodes(showRow_, opts)};
    summaryLbl_->setText(
        tr("Missing: %1 | Local: %2 | Skipped specials: %3 | Skipped unaired: %4")
            .arg(report.missing.size())
            .arg(report.localCount)
            .arg(report.specialsSkipped)
            .arg(report.unairedSkipped));
    QStringList lines{};
    for (const tfm::media::MissingEpisodeEntry& e : report.missing) {
        lines.push_back(
            QStringLiteral("S%1E%2 - %3 (%4)")
                .arg(e.seasonNumber, 2, 10, QLatin1Char{'0'})
                .arg(e.episodeNumber, 2, 10, QLatin1Char{'0'})
                .arg(QString::fromUtf8(e.title.c_str(), static_cast<qsizetype>(e.title.size())))
                .arg(e.aired.empty()
                         ? QStringLiteral("TBD")
                         : QString::fromUtf8(e.aired.c_str(), static_cast<qsizetype>(e.aired.size()))));
    }
    listEdit_->setPlainText(lines.join(QLatin1Char{'\n'}));
}

} // namespace tfm::gui
