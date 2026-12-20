/// @file TraktSyncDialog.cpp
/// @brief Implementation of Qt6 TraktSyncDialog.
#include "TraktSyncDialog.h"

#include <memory>
#include <string>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

namespace tfm::gui {

TraktSyncDialog::TraktSyncDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Trakt.tv Bi-Directional Sync"));
    resize(560, 480);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto authStatusOwner{std::make_unique<QLabel>(this)};
    authStatusLabel_ = authStatusOwner.release();
    root->addWidget(authStatusLabel_);

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};

    auto cidOwner{std::make_unique<QLineEdit>(this)};
    clientIdEdit_ = cidOwner.release();
    clientIdEdit_->setPlaceholderText(QStringLiteral("Trakt Client ID"));
    form->addRow(QStringLiteral("Client ID:"), clientIdEdit_);

    auto csecOwner{std::make_unique<QLineEdit>(this)};
    clientSecretEdit_ = csecOwner.release();
    clientSecretEdit_->setEchoMode(QLineEdit::Password);
    clientSecretEdit_->setPlaceholderText(QStringLiteral("Trakt Client Secret"));
    form->addRow(QStringLiteral("Client Secret:"), clientSecretEdit_);

    auto authBtnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* authBtnRow{authBtnRowOwner.release()};
    auto reqBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Connect Trakt..."), this)};
    QPushButton* reqBtn{reqBtnOwner.release()};
    auto pollBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Verify Code"), this)};
    QPushButton* pollBtn{pollBtnOwner.release()};
    auto discBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Disconnect"), this)};
    QPushButton* discBtn{discBtnOwner.release()};
    authBtnRow->addWidget(reqBtn);
    authBtnRow->addWidget(pollBtn);
    authBtnRow->addWidget(discBtn);
    form->addRow(QStringLiteral("Authorization:"), authBtnRow);

    auto devCodeOwner{std::make_unique<QLabel>(this)};
    deviceCodeLabel_ = devCodeOwner.release();
    deviceCodeLabel_->setWordWrap(true);
    deviceCodeLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(QStringLiteral("Device Code:"), deviceCodeLabel_);

    auto dirOwner{std::make_unique<QComboBox>(this)};
    directionCombo_ = dirOwner.release();
    directionCombo_->addItems({QStringLiteral("Bi-Directional (Pull + Push)"),
                               QStringLiteral("Pull Only (Trakt -> Local)"),
                               QStringLiteral("Push Only (Local -> Trakt)")});
    form->addRow(QStringLiteral("Direction:"), directionCombo_);

    auto confOwner{std::make_unique<QComboBox>(this)};
    conflictCombo_ = confOwner.release();
    conflictCombo_->addItems({QStringLiteral("Merge (Prefer Watched)"),
                              QStringLiteral("Remote Wins (Trakt)"),
                              QStringLiteral("Local Wins")});
    form->addRow(QStringLiteral("Conflict Policy:"), conflictCombo_);

    auto makeCheck = [this](const QString& text, bool checked) -> QCheckBox* {
        auto cb{std::make_unique<QCheckBox>(text, this)};
        QCheckBox* ptr{cb.release()};
        ptr->setChecked(checked);
        return ptr;
    };
    collectionCheck_ = makeCheck(QStringLiteral("Sync Collection"), true);
    watchedCheck_ = makeCheck(QStringLiteral("Sync Watched Status & Play Counts"), true);
    ratingsCheck_ = makeCheck(QStringLiteral("Sync Personal Ratings (1-10)"), true);
    dryRunCheck_ = makeCheck(QStringLiteral("Dry Run (preview only, no writes)"), false);
    form->addRow(QStringLiteral("Domains:"), collectionCheck_);
    form->addRow(QString{}, watchedCheck_);
    form->addRow(QString{}, ratingsCheck_);
    form->addRow(QStringLiteral("Mode:"), dryRunCheck_);

    root->addLayout(form);

    auto reportOwner{std::make_unique<QPlainTextEdit>(this)};
    reportEdit_ = reportOwner.release();
    reportEdit_->setReadOnly(true);
    root->addWidget(reportEdit_, 1);

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    btnRow->addStretch(1);
    auto syncBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Sync Now"), this)};
    QPushButton* syncBtn{syncBtnOwner.release()};
    auto closeBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Close"), this)};
    QPushButton* closeBtn{closeBtnOwner.release()};
    btnRow->addWidget(syncBtn);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(reqBtn, &QPushButton::clicked, this, &TraktSyncDialog::onRequestCode);
    connect(pollBtn, &QPushButton::clicked, this, &TraktSyncDialog::onPollCode);
    connect(discBtn, &QPushButton::clicked, this, &TraktSyncDialog::onDisconnect);
    connect(syncBtn, &QPushButton::clicked, this, [this]() { static_cast<void>(executeSync()); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshAuthUi();
}

tfm::scraper::TraktSyncOptions TraktSyncDialog::currentOptions() const {
    tfm::scraper::TraktSyncOptions opts{};
    if (directionCombo_ != nullptr) {
        if (directionCombo_->currentIndex() == 1) {
            opts.direction = tfm::scraper::TraktSyncDirection::PullOnly;
        } else if (directionCombo_->currentIndex() == 2) {
            opts.direction = tfm::scraper::TraktSyncDirection::PushOnly;
        }
    }
    if (conflictCombo_ != nullptr) {
        if (conflictCombo_->currentIndex() == 1) {
            opts.conflictPolicy = tfm::scraper::TraktConflictPolicy::RemoteWins;
        } else if (conflictCombo_->currentIndex() == 2) {
            opts.conflictPolicy = tfm::scraper::TraktConflictPolicy::LocalWins;
        }
    }
    opts.syncCollection = (collectionCheck_ == nullptr) || collectionCheck_->isChecked();
    opts.syncWatched = (watchedCheck_ == nullptr) || watchedCheck_->isChecked();
    opts.syncRatings = (ratingsCheck_ == nullptr) || ratingsCheck_->isChecked();
    opts.dryRun = (dryRunCheck_ != nullptr) && dryRunCheck_->isChecked();
    return opts;
}

void TraktSyncDialog::setDryRun(bool dryRun) {
    if (dryRunCheck_ != nullptr) {
        dryRunCheck_->setChecked(dryRun);
    }
}

bool TraktSyncDialog::executeSync() {
    tfm::scraper::TraktSyncReport rep{};
    const bool ok{controller_.runTraktSync(currentOptions(), rep)};
    if (reportEdit_ != nullptr) {
        const std::string line{ok ? rep.formatSummary() : rep.errorMessage};
        reportEdit_->setPlainText(
            QString::fromUtf8(line.c_str(), static_cast<qsizetype>(line.size())));
    }
    refreshAuthUi();
    return ok;
}

QString TraktSyncDialog::reportText() const {
    return (reportEdit_ != nullptr) ? reportEdit_->toPlainText() : QString{};
}

void TraktSyncDialog::refreshAuthUi() {
    if (authStatusLabel_ != nullptr) {
        authStatusLabel_->setText(
            controller_.isTraktAuthorized()
                ? QStringLiteral("Status: Connected to Trakt.tv")
                : QStringLiteral("Status: Not connected"));
    }
}

void TraktSyncDialog::onRequestCode() {
    tfm::scraper::TraktDeviceCode code{};
    QString err{};
    const tfm::scraper::TraktAuthStatus st{controller_.requestTraktDeviceCode(
        clientIdEdit_ != nullptr ? clientIdEdit_->text() : QString{},
        clientSecretEdit_ != nullptr ? clientSecretEdit_->text() : QString{},
        code, err)};
    if (st == tfm::scraper::TraktAuthStatus::Ok) {
        pendingDeviceCode_ = QString::fromUtf8(
            code.deviceCode.c_str(), static_cast<qsizetype>(code.deviceCode.size()));
        if (deviceCodeLabel_ != nullptr) {
            deviceCodeLabel_->setText(
                QStringLiteral("Open %1 and enter code: %2")
                    .arg(QString::fromUtf8(code.verificationUrl.c_str()),
                         QString::fromUtf8(code.userCode.c_str())));
        }
    } else if (reportEdit_ != nullptr) {
        reportEdit_->setPlainText(err);
    }
}

void TraktSyncDialog::onPollCode() {
    QString err{};
    const tfm::scraper::TraktAuthStatus st{
        controller_.pollTraktDeviceToken(pendingDeviceCode_, err)};
    if (st == tfm::scraper::TraktAuthStatus::Ok) {
        pendingDeviceCode_.clear();
        if (deviceCodeLabel_ != nullptr) {
            deviceCodeLabel_->setText(QStringLiteral("Authorized!"));
        }
    } else if (st == tfm::scraper::TraktAuthStatus::Pending) {
        if (reportEdit_ != nullptr) {
            reportEdit_->setPlainText(QStringLiteral("Waiting for user approval on Trakt.tv..."));
        }
    } else if (reportEdit_ != nullptr) {
        reportEdit_->setPlainText(err);
    }
    refreshAuthUi();
}

void TraktSyncDialog::onDisconnect() {
    controller_.disconnectTrakt();
    pendingDeviceCode_.clear();
    if (deviceCodeLabel_ != nullptr) {
        deviceCodeLabel_->clear();
    }
    refreshAuthUi();
}

} // namespace tfm::gui
