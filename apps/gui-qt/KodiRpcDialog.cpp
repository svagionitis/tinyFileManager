/// @file KodiRpcDialog.cpp
/// @brief Implementation of KodiRpcDialog.
#include "KodiRpcDialog.h"

#include <memory>
#include <string>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>

namespace tfm::gui {

KodiRpcDialog::KodiRpcDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(tr("Kodi JSON-RPC"));
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};
    const tfm::scraper::KodiRpcConfig& cur{controller_.kodiConfig()};
    auto urlOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.baseUrl.c_str(), static_cast<qsizetype>(cur.baseUrl.size())), this)};
    urlEdit_ = urlOwner.release();
    urlEdit_->setPlaceholderText(QStringLiteral("http://127.0.0.1:8080"));
    auto userOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.username.c_str(), static_cast<qsizetype>(cur.username.size())), this)};
    userEdit_ = userOwner.release();
    auto passOwner{std::make_unique<QLineEdit>(
        QString::fromUtf8(cur.password.c_str(), static_cast<qsizetype>(cur.password.size())), this)};
    passEdit_ = passOwner.release();
    passEdit_->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Server URL:"), urlEdit_);
    form->addRow(tr("Username:"), userEdit_);
    form->addRow(tr("Password:"), passEdit_);
    root->addLayout(form);

    auto statusOwner{std::make_unique<QLabel>(this)};
    statusLbl_ = statusOwner.release();
    root->addWidget(statusLbl_);

    auto rowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* row{rowOwner.release()};
    auto pingBtn{std::make_unique<QPushButton>(tr("Ping"), this)};
    auto scanVBtn{std::make_unique<QPushButton>(tr("Scan Video"), this)};
    auto scanABtn{std::make_unique<QPushButton>(tr("Scan Audio"), this)};
    auto cleanVBtn{std::make_unique<QPushButton>(tr("Clean Video"), this)};
    auto cleanABtn{std::make_unique<QPushButton>(tr("Clean Audio"), this)};
    connect(pingBtn.get(), &QPushButton::clicked, this, [this]() {
        applyConfig();
        showResult(controller_.kodiPing());
    });
    connect(scanVBtn.get(), &QPushButton::clicked, this, [this]() {
        applyConfig();
        showResult(controller_.kodiScanVideo());
    });
    connect(scanABtn.get(), &QPushButton::clicked, this, [this]() {
        applyConfig();
        showResult(controller_.kodiScanAudio());
    });
    connect(cleanVBtn.get(), &QPushButton::clicked, this, [this]() {
        applyConfig();
        showResult(controller_.kodiCleanVideo());
    });
    connect(cleanABtn.get(), &QPushButton::clicked, this, [this]() {
        applyConfig();
        showResult(controller_.kodiCleanAudio());
    });
    row->addWidget(pingBtn.release());
    row->addWidget(scanVBtn.release());
    row->addWidget(scanABtn.release());
    row->addWidget(cleanVBtn.release());
    row->addWidget(cleanABtn.release());
    root->addLayout(row);
}

void KodiRpcDialog::applyConfig() {
    tfm::scraper::KodiRpcConfig cfg{};
    cfg.baseUrl = urlEdit_->text().trimmed().toUtf8().toStdString();
    cfg.username = userEdit_->text().toUtf8().toStdString();
    cfg.password = passEdit_->text().toUtf8().toStdString();
    controller_.setKodiConfig(cfg);
}

void KodiRpcDialog::showResult(const tfm::scraper::KodiRpcResult& res) {
    statusLbl_->setText(
        QString::fromUtf8(res.detail.c_str(), static_cast<qsizetype>(res.detail.size())));
}

} // namespace tfm::gui
