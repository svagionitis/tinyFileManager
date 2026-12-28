/// @file PostProcessDialog.cpp
/// @brief Implementation of Qt6 PostProcessDialog.
#include "PostProcessDialog.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>

#include <QFormLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include "ThemePalette.h"

namespace tfm::gui {

PostProcessDialog::PostProcessDialog(tfm::qt::FileManagerController& controller,
                                     tfm::media::PostProcessScope scope,
                                     int row,
                                     QWidget* parent)
    : QDialog{parent}, controller_{controller}, scope_{scope}, row_{row} {
    setWindowTitle(QStringLiteral("Custom Post-Processing Scripts"));
    resize(660, 540);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto listOwner{std::make_unique<QListWidget>(this)};
    actionList_ = listOwner.release();
    actionList_->setMaximumHeight(110);
    actionList_->setUniformItemSizes(true);
    enableSmoothScroll(actionList_);
    root->addWidget(actionList_);

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};

    auto nameOwner{std::make_unique<QLineEdit>(this)};
    nameEdit_ = nameOwner.release();
    nameEdit_->setPlaceholderText(QStringLiteral("Action name (e.g. Notify Plex)"));
    form->addRow(QStringLiteral("Name:"), nameEdit_);

    auto modeOwner{std::make_unique<QComboBox>(this)};
    modeCombo_ = modeOwner.release();
    modeCombo_->addItems({QStringLiteral("Direct Command (argv, no shell)"),
                          QStringLiteral("Inline POSIX Shell (/bin/sh -c)"),
                          QStringLiteral("Inline PowerShell (pwsh -Command)")});
    form->addRow(QStringLiteral("Mode:"), modeCombo_);

    auto trigOwner{std::make_unique<QComboBox>(this)};
    triggerCombo_ = trigOwner.release();
    triggerCombo_->addItems({QStringLiteral("Manual"),
                             QStringLiteral("After Scrape"),
                             QStringLiteral("After Rename"),
                             QStringLiteral("After NFO Write")});
    form->addRow(QStringLiteral("Trigger:"), triggerCombo_);

    auto scopeOwner{std::make_unique<QComboBox>(this)};
    scopeCombo_ = scopeOwner.release();
    scopeCombo_->addItems({QStringLiteral("All"),
                           QStringLiteral("Movies"),
                           QStringLiteral("TV Shows"),
                           QStringLiteral("Music")});
    form->addRow(QStringLiteral("Scope:"), scopeCombo_);

    auto cmdOwner{std::make_unique<QLineEdit>(this)};
    commandEdit_ = cmdOwner.release();
    commandEdit_->setPlaceholderText(QStringLiteral("Executable path or inline script"));
    form->addRow(QStringLiteral("Command / Script:"), commandEdit_);

    auto argsOwner{std::make_unique<QPlainTextEdit>(this)};
    argsEdit_ = argsOwner.release();
    argsEdit_->setMaximumHeight(70);
    argsEdit_->setPlaceholderText(QStringLiteral("One argument per line (e.g. ${path}, ${title})"));
    form->addRow(QStringLiteral("Arguments:"), argsEdit_);

    auto timeoutOwner{std::make_unique<QSpinBox>(this)};
    timeoutSpin_ = timeoutOwner.release();
    timeoutSpin_->setRange(1000, 600000);
    timeoutSpin_->setSingleStep(1000);
    timeoutSpin_->setSuffix(QStringLiteral(" ms"));
    timeoutSpin_->setValue(30000);
    form->addRow(QStringLiteral("Timeout:"), timeoutSpin_);

    auto enOwner{std::make_unique<QCheckBox>(QStringLiteral("Enabled"), this)};
    enabledCheck_ = enOwner.release();
    enabledCheck_->setChecked(true);
    form->addRow(QString{}, enabledCheck_);

    auto dryOwner{std::make_unique<QCheckBox>(QStringLiteral("Dry Run (preview argv only)"), this)};
    dryRunCheck_ = dryOwner.release();
    form->addRow(QString{}, dryRunCheck_);

    root->addLayout(form);

    auto outOwner{std::make_unique<QPlainTextEdit>(this)};
    outputEdit_ = outOwner.release();
    outputEdit_->setReadOnly(true);
    root->addWidget(outputEdit_, 1);

    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    auto saveBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Save Action"), this)};
    QPushButton* saveBtn{saveBtnOwner.release()};
    auto delBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Delete"), this)};
    QPushButton* delBtn{delBtnOwner.release()};
    auto runBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Run Now"), this)};
    QPushButton* runBtn{runBtnOwner.release()};
    auto closeBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Close"), this)};
    QPushButton* closeBtn{closeBtnOwner.release()};
    btnRow->addWidget(saveBtn);
    btnRow->addWidget(delBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(runBtn);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);

    connect(actionList_, &QListWidget::currentRowChanged,
            this, [this](int) { onListSelectionChanged(); });
    connect(saveBtn, &QPushButton::clicked, this, [this]() { (void)saveCurrent(); });
    connect(delBtn, &QPushButton::clicked, this, [this]() {
        if (nameEdit_ != nullptr && !nameEdit_->text().trimmed().isEmpty()) {
            (void)controller_.removePostProcess(nameEdit_->text().trimmed());
            refreshList();
        }
    });
    connect(runBtn, &QPushButton::clicked, this, [this]() {
        const bool dry{(dryRunCheck_ != nullptr) && dryRunCheck_->isChecked()};
        (void)runSelected(dry);
    });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    refreshList();
}

tfm::media::PostProcessAction PostProcessDialog::currentAction() const {
    tfm::media::PostProcessAction act{};
    if (nameEdit_ != nullptr) {
        act.name = nameEdit_->text().trimmed().toUtf8().toStdString();
    }
    if (modeCombo_ != nullptr) {
        if (modeCombo_->currentIndex() == 1) {
            act.mode = tfm::media::PostProcessMode::InlinePosixShell;
        } else if (modeCombo_->currentIndex() == 2) {
            act.mode = tfm::media::PostProcessMode::InlinePowerShell;
        }
    }
    if (triggerCombo_ != nullptr) {
        const int idx{triggerCombo_->currentIndex()};
        if (idx == 1) {
            act.trigger = tfm::media::PostProcessTrigger::AfterScrape;
        } else if (idx == 2) {
            act.trigger = tfm::media::PostProcessTrigger::AfterRename;
        } else if (idx == 3) {
            act.trigger = tfm::media::PostProcessTrigger::AfterNfoWrite;
        }
    }
    if (scopeCombo_ != nullptr) {
        const int idx{scopeCombo_->currentIndex()};
        if (idx == 1) {
            act.scope = tfm::media::PostProcessScope::Movies;
        } else if (idx == 2) {
            act.scope = tfm::media::PostProcessScope::TvShows;
        } else if (idx == 3) {
            act.scope = tfm::media::PostProcessScope::Music;
        }
    }
    if (commandEdit_ != nullptr) {
        act.command = commandEdit_->text().toUtf8().toStdString();
    }
    if (argsEdit_ != nullptr) {
        const QStringList lines{argsEdit_->toPlainText().split('\n', Qt::SkipEmptyParts)};
        for (const QString& ln : lines) {
            const QString trimmed{ln.trimmed()};
            if (!trimmed.isEmpty()) {
                act.args.push_back(trimmed.toUtf8().toStdString());
            }
        }
    }
    if (timeoutSpin_ != nullptr) {
        act.timeoutMs = static_cast<std::uint32_t>(timeoutSpin_->value());
    }
    act.enabled = (enabledCheck_ == nullptr) || enabledCheck_->isChecked();
    return act;
}

void PostProcessDialog::loadAction(const tfm::media::PostProcessAction& action) {
    if (nameEdit_ != nullptr) {
        nameEdit_->setText(QString::fromUtf8(
            action.name.c_str(), static_cast<qsizetype>(action.name.size())));
    }
    if (modeCombo_ != nullptr) {
        int idx{0};
        if (action.mode == tfm::media::PostProcessMode::InlinePosixShell) {
            idx = 1;
        } else if (action.mode == tfm::media::PostProcessMode::InlinePowerShell) {
            idx = 2;
        }
        modeCombo_->setCurrentIndex(idx);
    }
    if (triggerCombo_ != nullptr) {
        int idx{0};
        if (action.trigger == tfm::media::PostProcessTrigger::AfterScrape) {
            idx = 1;
        } else if (action.trigger == tfm::media::PostProcessTrigger::AfterRename) {
            idx = 2;
        } else if (action.trigger == tfm::media::PostProcessTrigger::AfterNfoWrite) {
            idx = 3;
        }
        triggerCombo_->setCurrentIndex(idx);
    }
    if (scopeCombo_ != nullptr) {
        int idx{0};
        if (action.scope == tfm::media::PostProcessScope::Movies) {
            idx = 1;
        } else if (action.scope == tfm::media::PostProcessScope::TvShows) {
            idx = 2;
        } else if (action.scope == tfm::media::PostProcessScope::Music) {
            idx = 3;
        }
        scopeCombo_->setCurrentIndex(idx);
    }
    if (commandEdit_ != nullptr) {
        commandEdit_->setText(QString::fromUtf8(
            action.command.c_str(), static_cast<qsizetype>(action.command.size())));
    }
    if (argsEdit_ != nullptr) {
        QStringList lines{};
        for (const std::string& a : action.args) {
            lines.push_back(QString::fromUtf8(a.c_str(), static_cast<qsizetype>(a.size())));
        }
        argsEdit_->setPlainText(lines.join('\n'));
    }
    if (timeoutSpin_ != nullptr) {
        timeoutSpin_->setValue(static_cast<int>(action.timeoutMs));
    }
    if (enabledCheck_ != nullptr) {
        enabledCheck_->setChecked(action.enabled);
    }
}

bool PostProcessDialog::saveCurrent() {
    const tfm::media::PostProcessAction act{currentAction()};
    if (!controller_.savePostProcess(act)) {
        return false;
    }
    refreshList();
    return true;
}

bool PostProcessDialog::runSelected(bool dryRun) {
    if (!saveCurrent()) {
        if (outputEdit_ != nullptr) {
            outputEdit_->setPlainText(QStringLiteral("Invalid post-process action (name/command required)."));
        }
        return false;
    }
    const QString name{nameEdit_ != nullptr ? nameEdit_->text().trimmed() : QString{}};
    tfm::media::PostProcessResult res{};
    const bool ok{controller_.runPostProcess(name, scope_, row_, dryRun, res)};
    if (outputEdit_ != nullptr) {
        QStringList lines{};
        QStringList argvQt{};
        for (const std::string& a : res.argv) {
            argvQt.push_back(QString::fromUtf8(a.c_str(), static_cast<qsizetype>(a.size())));
        }
        lines.push_back(QStringLiteral("argv: [%1]").arg(argvQt.join(QStringLiteral(", "))));
        if (!res.output.empty()) {
            lines.push_back(QString::fromUtf8(
                res.output.c_str(), static_cast<qsizetype>(res.output.size())));
        }
        if (!res.errorMessage.empty()) {
            lines.push_back(QString::fromUtf8(
                res.errorMessage.c_str(), static_cast<qsizetype>(res.errorMessage.size())));
        }
        outputEdit_->setPlainText(lines.join('\n'));
    }
    return ok;
}

QString PostProcessDialog::outputText() const {
    return (outputEdit_ != nullptr) ? outputEdit_->toPlainText() : QString{};
}

void PostProcessDialog::refreshList() {
    if (actionList_ == nullptr) {
        return;
    }
    actionList_->clear();
    for (const tfm::media::PostProcessAction& a : controller_.postProcessActions()) {
        actionList_->addItem(
            QString::fromUtf8(a.name.c_str(), static_cast<qsizetype>(a.name.size())));
    }
}

void PostProcessDialog::onListSelectionChanged() {
    if (actionList_ == nullptr) {
        return;
    }
    const int idx{actionList_->currentRow()};
    const auto& acts{controller_.postProcessActions()};
    if (idx >= 0 && static_cast<std::size_t>(idx) < acts.size()) {
        loadAction(acts[static_cast<std::size_t>(idx)]);
    }
}

} // namespace tfm::gui
