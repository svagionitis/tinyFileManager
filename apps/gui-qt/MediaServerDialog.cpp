/// @file MediaServerDialog.cpp
/// @brief Implementation of MediaServerDialog.
#include "MediaServerDialog.h"

#include <memory>
#include <string>

#include <QFormLayout>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>

namespace tfm::gui {

MediaServerDialog::MediaServerDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(tr("Media Server Refresh"));
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};
    const tfm::scraper::MediaServerConfig& cur{controller_.serverConfig()};
    auto kindOwner{std::make_unique<QComboBox>(this)};
    kindCombo_ = kindOwner.release();
    kindCombo_->addItem(QStringLiteral("Jellyfin"),
                        static_cast<int>(tfm::scraper::MediaServerKind::Jellyfin));
    kindCombo_->addItem(QStringLiteral("Emby"),
                        static_cast<int>(tfm::scraper::MediaServerKind::Emby));
    kindCombo_->addItem(QStringLiteral("Plex"),
                        static_cast<int>(tfm::scraper::MediaServerKind::Plex));
    kindCombo_->setCurrentIndex(static_cast<int>(cur.kind));

    auto urlOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.baseUrl.c_str(), static_cast<qsizetype>(cur.baseUrl.size())), this)};
    urlEdit_ = urlOwner.release();
    urlEdit_->setPlaceholderText(QStringLiteral("http://127.0.0.1:8096"));
    auto keyOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.apiKey.c_str(), static_cast<qsizetype>(cur.apiKey.size())), this)};
    keyEdit_ = keyOwner.release();
    keyEdit_->setEchoMode(QLineEdit::Password);
    auto secOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.plexSectionId.c_str(),
                          static_cast<qsizetype>(cur.plexSectionId.size())),
        this)};
    secEdit_ = secOwner.release();
    secEdit_->setPlaceholderText(QStringLiteral("all (Plex numeric ID optional)"));

    form->addRow(tr("Server:"), kindCombo_);
    form->addRow(tr("Base URL:"), urlEdit_);
    form->addRow(tr("API Key / Token:"), keyEdit_);
    form->addRow(tr("Plex Section:"), secEdit_);
    root->addLayout(form);

    auto statusOwner{std::make_unique<QLabel>(this)};
    statusLbl_ = statusOwner.release();
    root->addWidget(statusLbl_);

    auto refreshBtn{std::make_unique<QPushButton>(tr("Trigger Refresh"), this)};
    connect(refreshBtn.get(), &QPushButton::clicked, this, [this]() {
        tfm::scraper::MediaServerConfig cfg{};
        cfg.kind = static_cast<tfm::scraper::MediaServerKind>(kindCombo_->currentData().toInt());
        cfg.baseUrl = urlEdit_->text().trimmed().toUtf8().toStdString();
        cfg.apiKey = keyEdit_->text().toUtf8().toStdString();
        cfg.plexSectionId = secEdit_->text().trimmed().toUtf8().toStdString();
        controller_.setServerConfig(cfg);
        const tfm::scraper::ServerRefreshResult res{controller_.refreshMediaServer()};
        statusLbl_->setText(
            QString::fromUtf8(res.detail.c_str(), static_cast<qsizetype>(res.detail.size())));
    });
    root->addWidget(refreshBtn.release());
}

} // namespace tfm::gui
