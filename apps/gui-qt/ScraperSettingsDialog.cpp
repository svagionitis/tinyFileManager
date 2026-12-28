/// @file ScraperSettingsDialog.cpp
/// @brief Dynamic schema-driven Qt6 dialog for per-provider scraper settings.
#include "ScraperSettingsDialog.h"

#include <cstdint>
#include <string>
#include <vector>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

#include "FileManagerController.h"
#include "ScraperTypes.h"

namespace tfm::qt {

ScraperSettingsDialog::ScraperSettingsDialog(FileManagerController& controller, QWidget* parent)
    : QDialog{parent}
    , controller_{controller} {
    setWindowTitle(tr("Scraper Provider Settings"));
    resize(720, 480);

    auto* mainLayout{new QHBoxLayout{this}};

    providerList_ = new QListWidget{this};
    providerList_->setMaximumWidth(200);
    providerList_->addItems(controller_.allScraperIds());
    mainLayout->addWidget(providerList_);

    auto* rightCol{new QVBoxLayout{}};
    auto* scroll{new QScrollArea{this}};
    scroll->setWidgetResizable(true);
    formContainer_ = new QWidget{scroll};
    formLayout_ = new QFormLayout{formContainer_};
    scroll->setWidget(formContainer_);
    rightCol->addWidget(scroll, 1);

    auto* btnRow{new QHBoxLayout{}};
    auto* resetBtn{new QPushButton{tr("Reset to Defaults"), this}};
    auto* saveBtn{new QPushButton{tr("Save"), this}};
    auto* closeBtn{new QPushButton{tr("Close"), this}};
    btnRow->addWidget(resetBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(saveBtn);
    btnRow->addWidget(closeBtn);
    rightCol->addLayout(btnRow);

    mainLayout->addLayout(rightCol, 1);

    connect(providerList_, &QListWidget::currentRowChanged,
            this, &ScraperSettingsDialog::onProviderChanged);
    connect(saveBtn, &QPushButton::clicked, this, &ScraperSettingsDialog::onSaveClicked);
    connect(resetBtn, &QPushButton::clicked, this, &ScraperSettingsDialog::onResetClicked);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    if (providerList_->count() > 0) {
        providerList_->setCurrentRow(0);
    }
}

void ScraperSettingsDialog::clearFormWidgets() {
    textEdits_.clear();
    boolEdits_.clear();
    intEdits_.clear();
    selectEdits_.clear();
    listEdits_.clear();
    apiKeyEdit_ = nullptr;
    baseUrlEdit_ = nullptr;
    timeoutSpin_ = nullptr;

    while (formLayout_->rowCount() > 0) {
        formLayout_->removeRow(0);
    }
}

void ScraperSettingsDialog::onProviderChanged(int row) {
    if ((row < 0) || (row >= providerList_->count())) {
        clearFormWidgets();
        activeProviderId_.clear();
        activeSchema_.clear();
        return;
    }
    rebuildForm(providerList_->item(row)->text());
}

void ScraperSettingsDialog::rebuildForm(const QString& providerId) {
    clearFormWidgets();
    activeProviderId_ = providerId;
    activeSchema_ = controller_.scraperConfigSchema(providerId);

    tfm::scraper::ScraperConfig cfg{};
    (void)controller_.loadScraperConfig(providerId, cfg);

    apiKeyEdit_ = new QLineEdit{formContainer_};
    apiKeyEdit_->setEchoMode(QLineEdit::Password);
    apiKeyEdit_->setText(QString::fromUtf8(cfg.apiKey.raw().data(),
                                           static_cast<qsizetype>(cfg.apiKey.raw().size())));
    formLayout_->addRow(tr("API Key"), apiKeyEdit_);

    baseUrlEdit_ = new QLineEdit{formContainer_};
    baseUrlEdit_->setText(QString::fromStdString(cfg.baseUrl));
    formLayout_->addRow(tr("Base URL Override"), baseUrlEdit_);

    timeoutSpin_ = new QSpinBox{formContainer_};
    timeoutSpin_->setRange(500, 120000);
    timeoutSpin_->setSuffix(tr(" ms"));
    timeoutSpin_->setValue(static_cast<int>(cfg.timeoutMs));
    formLayout_->addRow(tr("HTTP Timeout"), timeoutSpin_);

    for (const auto& def : activeSchema_) {
        if (!def.visible) {
            continue;
        }
        const QString label{QString::fromStdString(def.label.empty() ? def.key : def.label)};
        const QString tip{QString::fromStdString(def.description)};

        switch (def.type) {
            case tfm::scraper::ScraperOptionType::SectionLabel: {
                auto* hdr{new QLabel{QStringLiteral("<b>%1</b>").arg(label), formContainer_}};
                formLayout_->addRow(hdr);
                break;
            }
            case tfm::scraper::ScraperOptionType::Text:
            case tfm::scraper::ScraperOptionType::Secret: {
                auto* edit{new QLineEdit{formContainer_}};
                edit->setToolTip(tip);
                if (def.type == tfm::scraper::ScraperOptionType::Secret) {
                    edit->setEchoMode(QLineEdit::Password);
                }
                const auto val{cfg.getString(def.key, def.defaultValue.textValue)};
                edit->setText(QString::fromUtf8(val.data(), static_cast<qsizetype>(val.size())));
                textEdits_[def.key] = edit;
                formLayout_->addRow(label, edit);
                break;
            }
            case tfm::scraper::ScraperOptionType::Bool: {
                auto* cb{new QCheckBox{formContainer_}};
                cb->setToolTip(tip);
                cb->setChecked(cfg.getBool(def.key, def.defaultValue.boolValue));
                boolEdits_[def.key] = cb;
                formLayout_->addRow(label, cb);
                break;
            }
            case tfm::scraper::ScraperOptionType::Int: {
                auto* spin{new QSpinBox{formContainer_}};
                spin->setToolTip(tip);
                if (def.minInt < def.maxInt) {
                    spin->setRange(static_cast<int>(def.minInt), static_cast<int>(def.maxInt));
                } else {
                    spin->setRange(-1000000, 1000000);
                }
                spin->setValue(static_cast<int>(cfg.getInt(def.key, def.defaultValue.intValue)));
                intEdits_[def.key] = spin;
                formLayout_->addRow(label, spin);
                break;
            }
            case tfm::scraper::ScraperOptionType::Select: {
                auto* combo{new QComboBox{formContainer_}};
                combo->setToolTip(tip);
                for (const std::string& choice : def.choices) {
                    combo->addItem(QString::fromStdString(choice));
                }
                const auto val{cfg.getString(def.key, def.defaultValue.textValue)};
                const int idx{combo->findText(
                    QString::fromUtf8(val.data(), static_cast<qsizetype>(val.size())))};
                if (idx >= 0) {
                    combo->setCurrentIndex(idx);
                }
                selectEdits_[def.key] = combo;
                formLayout_->addRow(label, combo);
                break;
            }
            case tfm::scraper::ScraperOptionType::MultiSelect: {
                auto* list{new QListWidget{formContainer_}};
                list->setToolTip(tip);
                list->setMaximumHeight(96);
                const auto* current{cfg.getList(def.key)};
                for (const std::string& choice : def.choices) {
                    auto* item{new QListWidgetItem{QString::fromStdString(choice), list}};
                    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                    bool checked{false};
                    if (current != nullptr) {
                        for (const std::string& sel : *current) {
                            if (sel == choice) {
                                checked = true;
                                break;
                            }
                        }
                    }
                    item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
                }
                listEdits_[def.key] = list;
                formLayout_->addRow(label, list);
                break;
            }
        }
    }
}

void ScraperSettingsDialog::onSaveClicked() {
    if (activeProviderId_.isEmpty()) {
        return;
    }

    tfm::scraper::ScraperConfig cfg{};
    cfg.providerId = activeProviderId_.toStdString();
    if (apiKeyEdit_ != nullptr) {
        cfg.apiKey = tfm::scraper::ApiKey{apiKeyEdit_->text().toStdString()};
    }
    if (baseUrlEdit_ != nullptr) {
        cfg.baseUrl = baseUrlEdit_->text().trimmed().toStdString();
    }
    if (timeoutSpin_ != nullptr) {
        cfg.timeoutMs = static_cast<std::uint32_t>(timeoutSpin_->value());
    }

    for (const auto& def : activeSchema_) {
        if (!def.visible) {
            continue;
        }
        switch (def.type) {
            case tfm::scraper::ScraperOptionType::Text:
                if (const auto it{textEdits_.find(def.key)}; it != textEdits_.end()) {
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeText(it->second->text().toStdString());
                }
                break;
            case tfm::scraper::ScraperOptionType::Secret:
                if (const auto it{textEdits_.find(def.key)}; it != textEdits_.end()) {
                    cfg.options[def.key] = tfm::scraper::ScraperOptionValue::makeSecret(
                        it->second->text().toStdString());
                }
                break;
            case tfm::scraper::ScraperOptionType::Bool:
                if (const auto it{boolEdits_.find(def.key)}; it != boolEdits_.end()) {
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeBool(it->second->isChecked());
                }
                break;
            case tfm::scraper::ScraperOptionType::Int:
                if (const auto it{intEdits_.find(def.key)}; it != intEdits_.end()) {
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeInt(it->second->value());
                }
                break;
            case tfm::scraper::ScraperOptionType::Select:
                if (const auto it{selectEdits_.find(def.key)}; it != selectEdits_.end()) {
                    cfg.options[def.key] = tfm::scraper::ScraperOptionValue::makeSelect(
                        it->second->currentText().toStdString());
                }
                break;
            case tfm::scraper::ScraperOptionType::MultiSelect:
                if (const auto it{listEdits_.find(def.key)}; it != listEdits_.end()) {
                    std::vector<std::string> selected{};
                    for (int i{0}; i < it->second->count(); ++i) {
                        const auto* item{it->second->item(i)};
                        if (item->checkState() == Qt::Checked) {
                            selected.push_back(item->text().toStdString());
                        }
                    }
                    cfg.options[def.key] =
                        tfm::scraper::ScraperOptionValue::makeList(std::move(selected));
                }
                break;
            case tfm::scraper::ScraperOptionType::SectionLabel:
                break;
        }
    }

    if (!controller_.saveScraperConfig(activeProviderId_, cfg)) {
        QMessageBox::warning(this, tr("Save Failed"),
                             tr("Could not save settings for %1.").arg(activeProviderId_));
    }
}

void ScraperSettingsDialog::onResetClicked() {
    if (activeProviderId_.isEmpty()) {
        return;
    }
    if (!controller_.resetScraperConfig(activeProviderId_)) {
        QMessageBox::warning(this, tr("Reset Failed"),
                             tr("Could not reset settings for %1.").arg(activeProviderId_));
        return;
    }
    rebuildForm(activeProviderId_);
}

} // namespace tfm::qt
