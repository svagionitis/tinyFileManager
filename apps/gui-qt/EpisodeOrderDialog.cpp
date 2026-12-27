/// @file EpisodeOrderDialog.cpp
/// @brief Implementation of EpisodeOrderDialog.
#include "EpisodeOrderDialog.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <utility>
#include <vector>

#include <QHBoxLayout>
#include <QLatin1Char>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>

namespace tfm::gui {

EpisodeOrderDialog::EpisodeOrderDialog(tfm::qt::FileManagerController& controller,
                                       int showRow,
                                       QWidget* parent)
    : QDialog{parent}, controller_{controller}, showRow_{showRow} {
    const tfm::media::TvShow* show{controller_.tvShowModel()->showAt(showRow_)};
    const QString showTitle{
        (show != nullptr)
            ? QString::fromUtf8(show->title.c_str(), static_cast<qsizetype>(show->title.size()))
            : QString{}};
    setWindowTitle(tr("Episode Order Compare - %1").arg(showTitle));
    resize(560, 380);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto topOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* top{topOwner.release()};
    auto orderOwner{std::make_unique<QComboBox>(this)};
    orderCombo_ = orderOwner.release();
    auto fetchOwner{std::make_unique<QPushButton>(tr("Fetch Remote Groups"), this)};
    QPushButton* fetchBtn{fetchOwner.release()};
    top->addWidget(orderCombo_);
    top->addWidget(fetchBtn);
    top->addStretch(1);
    root->addLayout(top);

    auto statusOwner{std::make_unique<QLabel>(this)};
    statusLbl_ = statusOwner.release();
    root->addWidget(statusLbl_);

    auto tableOwner{std::make_unique<QPlainTextEdit>(this)};
    diffEdit_ = tableOwner.release();
    diffEdit_->setReadOnly(true);
    root->addWidget(diffEdit_, 1);

    seedLocalGroups();

    auto applyBtn{std::make_unique<QPushButton>(tr("Apply Order"), this)};
    connect(fetchBtn, &QPushButton::clicked, this, [this]() { fetchRemote(); });
    connect(orderCombo_, &QComboBox::currentIndexChanged, this, [this](int) { refresh(); });
    connect(applyBtn.get(), &QPushButton::clicked, this, [this]() {
        if (controller_.applyEpisodeOrder(showRow_, currentGroup(), false)) {
            accept();
        }
    });
    root->addWidget(applyBtn.release());
    refresh();
}

void EpisodeOrderDialog::seedLocalGroups() {
    groups_.clear();
    orderCombo_->clear();
    const tfm::media::TvShow* show{controller_.tvShowModel()->showAt(showRow_)};
    const struct {
        const char* label;
        tfm::media::EpisodeOrder order;
    } kLocal[]{
        {"Aired", tfm::media::EpisodeOrder::Aired},
        {"DVD", tfm::media::EpisodeOrder::Dvd},
        {"Absolute (Local)", tfm::media::EpisodeOrder::Absolute},
        {"Streaming", tfm::media::EpisodeOrder::Streaming},
        {"Digital", tfm::media::EpisodeOrder::Digital}};
    for (const auto& item : kLocal) {
        tfm::media::EpisodeGroup grp{};
        grp.order = item.order;
        if ((show != nullptr) && (item.order == tfm::media::EpisodeOrder::Absolute)) {
            std::uint16_t absEp{1U};
            for (const tfm::media::Season& s : show->seasons) {
                for (const tfm::media::Episode& ep : s.episodes) {
                    if (s.seasonNumber > 0U) {
                        grp.entries.push_back({ep.seasonNumber, ep.episodeNumber, 1U, absEp});
                        ++absEp;
                    }
                }
            }
        }
        orderCombo_->addItem(QString::fromLatin1(item.label), static_cast<int>(groups_.size()));
        groups_.push_back(std::move(grp));
    }
}

tfm::media::EpisodeGroup EpisodeOrderDialog::currentGroup() const {
    const int idx{orderCombo_->currentData().toInt()};
    if ((idx >= 0) && (static_cast<std::size_t>(idx) < groups_.size())) {
        return groups_[static_cast<std::size_t>(idx)];
    }
    return tfm::media::EpisodeGroup{};
}

void EpisodeOrderDialog::refresh() {
    const auto diffs{controller_.compareEpisodeOrder(showRow_, currentGroup())};
    QStringList lines{};
    for (const tfm::media::EpisodeOrderDiff& d : diffs) {
        lines.push_back(
            QStringLiteral("S%1E%2 -> S%3E%4  %5%6")
                .arg(d.sourceSeason, 2, 10, QLatin1Char{'0'})
                .arg(d.sourceEpisode, 2, 10, QLatin1Char{'0'})
                .arg(d.targetSeason, 2, 10, QLatin1Char{'0'})
                .arg(d.targetEpisode, 2, 10, QLatin1Char{'0'})
                .arg(QString::fromUtf8(d.title.c_str(), static_cast<qsizetype>(d.title.size())))
                .arg(d.changed ? QStringLiteral("  [CHANGED]") : QString{}));
    }
    diffEdit_->setPlainText(lines.join(QLatin1Char{'\n'}));
}

void EpisodeOrderDialog::fetchRemote() {
    std::vector<tfm::media::EpisodeGroup> remote{};
    QString err{};
    if (!controller_.fetchEpisodeGroups(showRow_, remote, err)) {
        statusLbl_->setText(
            err.isEmpty() ? tr("Remote fetch unavailable; using local fallback.") : err);
        return;
    }
    if (remote.empty()) {
        statusLbl_->setText(tr("No remote episode groups found for this show."));
        return;
    }
    seedLocalGroups();
    const int firstRemote{orderCombo_->count()};
    for (tfm::media::EpisodeGroup& grp : remote) {
        const auto slug{tfm::media::EpisodeOrdering::orderSlug(grp.order)};
        const QString label{
            QStringLiteral("[%1] %2 (%3 eps)%4")
                .arg(QString::fromLatin1(slug.data(), static_cast<qsizetype>(slug.size())))
                .arg(QString::fromUtf8(grp.name.c_str(), static_cast<qsizetype>(grp.name.size())))
                .arg(static_cast<qulonglong>(grp.entries.size()))
                .arg(grp.truncated ? QStringLiteral(" [partial]") : QString{})};
        orderCombo_->addItem(label, static_cast<int>(groups_.size()));
        groups_.push_back(std::move(grp));
    }
    orderCombo_->setCurrentIndex(firstRemote);
    statusLbl_->setText(
        tr("Loaded %1 remote episode group(s).").arg(orderCombo_->count() - firstRemote));
    refresh();
}

} // namespace tfm::gui
