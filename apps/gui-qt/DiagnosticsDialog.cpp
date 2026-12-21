/// @file DiagnosticsDialog.cpp
/// @brief Implementation of Qt6 DiagnosticsDialog (`doctor`).
#include "DiagnosticsDialog.h"

#include <memory>

#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

namespace tfm::gui {

DiagnosticsDialog::DiagnosticsDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("External Tool Diagnostics"));
    resize(520, 260);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto reportOwner{std::make_unique<QPlainTextEdit>(this)};
    reportEdit_ = reportOwner.release();
    reportEdit_->setReadOnly(true);
    root->addWidget(reportEdit_, 1);

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};

    auto rollbackOwner{std::make_unique<QPushButton>(QStringLiteral("Rollback Journal"), this)};
    rollbackBtn_ = rollbackOwner.release();
    auto resumeOwner{std::make_unique<QPushButton>(QStringLiteral("Resume Journal"), this)};
    resumeBtn_ = resumeOwner.release();
    auto cleanOwner{std::make_unique<QPushButton>(QStringLiteral("Clean Temp Files"), this)};
    QPushButton* cleanBtn{cleanOwner.release()};

    btnRow->addWidget(rollbackBtn_);
    btnRow->addWidget(resumeBtn_);
    btnRow->addWidget(cleanBtn);
    btnRow->addStretch(1);

    auto refreshOwner{std::make_unique<QPushButton>(QStringLiteral("Refresh"), this)};
    QPushButton* refreshBtn{refreshOwner.release()};
    auto closeOwner{std::make_unique<QPushButton>(QStringLiteral("Close"), this)};
    QPushButton* closeBtn{closeOwner.release()};
    btnRow->addWidget(refreshBtn);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(rollbackBtn_, &QPushButton::clicked, this, [this]() {
        static_cast<void>(controller_.recoverRenameJournal(tfm::file::JournalRecoveryMode::Rollback));
        refreshReport();
    });
    connect(resumeBtn_, &QPushButton::clicked, this, [this]() {
        static_cast<void>(controller_.recoverRenameJournal(tfm::file::JournalRecoveryMode::Resume));
        refreshReport();
    });
    connect(cleanBtn, &QPushButton::clicked, this, [this]() {
        static_cast<void>(controller_.cleanOrphanTempFiles());
        refreshReport();
    });
    connect(refreshBtn, &QPushButton::clicked, this, &DiagnosticsDialog::refreshReport);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshReport();
}

void DiagnosticsDialog::refreshReport() {
    if (reportEdit_ != nullptr) {
        reportEdit_->setPlainText(controller_.checkExternalTools().join(QStringLiteral("\n")));
    }
    const bool pending{controller_.hasPendingRenameJournal()};
    if (rollbackBtn_ != nullptr) {
        rollbackBtn_->setEnabled(pending);
    }
    if (resumeBtn_ != nullptr) {
        resumeBtn_->setEnabled(pending);
    }
}

QString DiagnosticsDialog::reportText() const {
    return reportEdit_ != nullptr ? reportEdit_->toPlainText() : QString{};
}

} // namespace tfm::gui
