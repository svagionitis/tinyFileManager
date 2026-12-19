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
    btnRow->addStretch(1);

    auto refreshOwner{std::make_unique<QPushButton>(QStringLiteral("Refresh"), this)};
    QPushButton* refreshBtn{refreshOwner.release()};
    auto closeOwner{std::make_unique<QPushButton>(QStringLiteral("Close"), this)};
    QPushButton* closeBtn{closeOwner.release()};
    btnRow->addWidget(refreshBtn);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(refreshBtn, &QPushButton::clicked, this, &DiagnosticsDialog::refreshReport);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshReport();
}

void DiagnosticsDialog::refreshReport() {
    if (reportEdit_ != nullptr) {
        reportEdit_->setPlainText(controller_.checkExternalTools().join(QStringLiteral("\n")));
    }
}

QString DiagnosticsDialog::reportText() const {
    return reportEdit_ != nullptr ? reportEdit_->toPlainText() : QString{};
}

} // namespace tfm::gui
