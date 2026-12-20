/// @file NfoToolsDialog.cpp
/// @brief Implementation of Qt6 NfoToolsDialog.
#include "NfoToolsDialog.h"

#include <memory>

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace tfm::gui {

NfoToolsDialog::NfoToolsDialog(tfm::qt::FileManagerController& controller,
                               int movieRow,
                               QWidget* parent)
    : QDialog{parent}, controller_{controller}, movieRow_{movieRow} {
    setWindowTitle(QStringLiteral("NFO Preview & Dialect Converter"));
    resize(640, 440);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto topOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* top{topOwner.release()};
    auto lblOwner{std::make_unique<QLabel>(QStringLiteral("NFO Dialect:"), this)};
    top->addWidget(lblOwner.release());

    auto comboOwner{std::make_unique<QComboBox>(this)};
    dialectCombo_ = comboOwner.release();
    dialectCombo_->addItem(QStringLiteral("Kodi v17+ (kodi)"));
    dialectCombo_->addItem(QStringLiteral("Kodi v16 Legacy (kodi-legacy)"));
    dialectCombo_->addItem(QStringLiteral("Jellyfin / Emby (jellyfin)"));
    dialectCombo_->addItem(QStringLiteral("Plex (plex)"));
    dialectCombo_->addItem(QStringLiteral("MediaPortal (mediaportal)"));
    top->addWidget(dialectCombo_, 1);
    root->addLayout(top);

    auto targetOwner{std::make_unique<QLabel>(this)};
    targetPathsLabel_ = targetOwner.release();
    targetPathsLabel_->setWordWrap(true);
    root->addWidget(targetPathsLabel_);

    auto xmlOwner{std::make_unique<QPlainTextEdit>(this)};
    xmlEdit_ = xmlOwner.release();
    xmlEdit_->setReadOnly(true);
    root->addWidget(xmlEdit_, 1);

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    btnRow->addStretch(1);

    auto writeOwner{std::make_unique<QPushButton>(QStringLiteral("Write NFO"), this)};
    QPushButton* writeBtn{writeOwner.release()};
    auto closeOwner{std::make_unique<QPushButton>(QStringLiteral("Close"), this)};
    QPushButton* closeBtn{closeOwner.release()};
    btnRow->addWidget(writeBtn);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(dialectCombo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int) { refreshPreview(); });
    connect(writeBtn, &QPushButton::clicked, this, [this]() { static_cast<void>(writeNfo()); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshPreview();
}

void NfoToolsDialog::setDialect(tfm::media::NfoDialect dialect) {
    if (dialectCombo_ == nullptr) {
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
    dialectCombo_->setCurrentIndex(idx);
}

tfm::media::NfoDialect NfoToolsDialog::selectedDialect() const {
    const int idx{dialectCombo_ != nullptr ? dialectCombo_->currentIndex() : 0};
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

QString NfoToolsDialog::previewXml() const {
    return xmlEdit_ != nullptr ? xmlEdit_->toPlainText() : QString{};
}

QString NfoToolsDialog::targetPathsText() const {
    return targetPathsLabel_ != nullptr ? targetPathsLabel_->text() : QString{};
}

void NfoToolsDialog::refreshPreview() {
    if (targetPathsLabel_ != nullptr) {
        const QStringList paths{controller_.previewNfoPaths(movieRow_)};
        targetPathsLabel_->setText(
            paths.isEmpty() ? QStringLiteral("Target(s): (none)")
                            : QStringLiteral("Target(s): %1").arg(paths.join(QStringLiteral(", "))));
    }
    if (xmlEdit_ != nullptr) {
        xmlEdit_->setPlainText(controller_.renderNfoPreview(movieRow_, selectedDialect()));
    }
}

bool NfoToolsDialog::writeNfo() {
    return controller_.writeMovieNfo(movieRow_, selectedDialect());
}

} // namespace tfm::gui
