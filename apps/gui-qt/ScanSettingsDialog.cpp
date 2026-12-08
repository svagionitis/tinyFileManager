/// @file ScanSettingsDialog.cpp
/// @brief Implementation of ScanSettingsDialog for client-side scan tuning.
#include "ScanSettingsDialog.h"

#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include "FileTypes.h"

namespace tfm::gui {

namespace {

QSpinBox* makeOpsSpin(QWidget* parent) {
    auto owner{std::make_unique<QSpinBox>(parent)};
    QSpinBox* spin{owner.release()};
    spin->setRange(static_cast<int>(tfm::file::ScanSettings::kMinParallelOps),
                   static_cast<int>(tfm::file::ScanSettings::kMaxParallelOps));
    return spin;
}

} // namespace

ScanSettingsDialog::ScanSettingsDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Scan & Comparison Settings"));
    resize(560, 540);
    setupUi();
    loadFromSettings(controller_.scanSettings());
}

void ScanSettingsDialog::setupUi() {
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    // Performance / Concurrency group.
    auto perfGroupOwner{std::make_unique<QGroupBox>(QStringLiteral("Parallel Traversal"), this)};
    QGroupBox* perfGroup{perfGroupOwner.release()};
    auto perfFormOwner{std::make_unique<QFormLayout>(perfGroup)};
    QFormLayout* perfForm{perfFormOwner.release()};

    auto modeOwner{std::make_unique<QComboBox>(perfGroup)};
    modeCombo_ = modeOwner.release();
    modeCombo_->addItem(QStringLiteral("Auto by Storage Type"));
    modeCombo_->addItem(QStringLiteral("Fixed Thread Count"));
    perfForm->addRow(QStringLiteral("Concurrency Mode:"), modeCombo_);

    fixedOpsSpin_ = makeOpsSpin(perfGroup);
    ssdOpsSpin_ = makeOpsSpin(perfGroup);
    hddOpsSpin_ = makeOpsSpin(perfGroup);
    netOpsSpin_ = makeOpsSpin(perfGroup);
    unkOpsSpin_ = makeOpsSpin(perfGroup);

    perfForm->addRow(QStringLiteral("Fixed Threads:"), fixedOpsSpin_);
    perfForm->addRow(QStringLiteral("Local SSD Default:"), ssdOpsSpin_);
    perfForm->addRow(QStringLiteral("Local HDD Default:"), hddOpsSpin_);
    perfForm->addRow(QStringLiteral("Network / SMB Default:"), netOpsSpin_);
    perfForm->addRow(QStringLiteral("Unknown Storage Default:"), unkOpsSpin_);

    auto tblOwner{std::make_unique<QTableWidget>(0, 3, perfGroup)};
    deviceTable_ = tblOwner.release();
    deviceTable_->setHorizontalHeaderLabels(
        {QStringLiteral("Device Root"), QStringLiteral("Detected Type"), QStringLiteral("Parallel Ops")});
    deviceTable_->horizontalHeader()->setStretchLastSection(true);
    deviceTable_->setMaximumHeight(120);
    perfForm->addRow(QStringLiteral("Per-Device Overrides:"), deviceTable_);
    root->addWidget(perfGroup);

    // Comparison & Traversal group.
    auto cmpGroupOwner{std::make_unique<QGroupBox>(QStringLiteral("Comparison & Filters"), this)};
    QGroupBox* cmpGroup{cmpGroupOwner.release()};
    auto cmpFormOwner{std::make_unique<QFormLayout>(cmpGroup)};
    QFormLayout* cmpForm{cmpFormOwner.release()};

    auto cmpOwner{std::make_unique<QComboBox>(cmpGroup)};
    compareCombo_ = cmpOwner.release();
    compareCombo_->addItem(QStringLiteral("File Time and Size"));
    compareCombo_->addItem(QStringLiteral("File Size Only"));
    compareCombo_->addItem(QStringLiteral("File Content (SHA-256)"));
    cmpForm->addRow(QStringLiteral("Compare Variant:"), compareCombo_);

    auto tolOwner{std::make_unique<QSpinBox>(cmpGroup)};
    toleranceSpin_ = tolOwner.release();
    toleranceSpin_->setRange(0, static_cast<int>(tfm::file::ScanSettings::kMaxMtimeToleranceMs));
    toleranceSpin_->setSingleStep(500);
    toleranceSpin_->setSuffix(QStringLiteral(" ms"));
    cmpForm->addRow(QStringLiteral("Timestamp Tolerance:"), toleranceSpin_);

    auto symOwner{std::make_unique<QComboBox>(cmpGroup)};
    symlinkCombo_ = symOwner.release();
    symlinkCombo_->addItem(QStringLiteral("Skip Symlinks"));
    symlinkCombo_->addItem(QStringLiteral("Follow Direct"));
    cmpForm->addRow(QStringLiteral("Symlink Policy:"), symlinkCombo_);

    auto depthOwner{std::make_unique<QSpinBox>(cmpGroup)};
    maxDepthSpin_ = depthOwner.release();
    maxDepthSpin_->setRange(0, static_cast<int>(tfm::file::ScanSettings::kMaxDepthLimit));
    cmpForm->addRow(QStringLiteral("Max Depth:"), maxDepthSpin_);

    auto hiddenOwner{std::make_unique<QCheckBox>(QStringLiteral("Include hidden dot-files"), cmpGroup)};
    hiddenCheck_ = hiddenOwner.release();
    cmpForm->addRow(QStringLiteral("Hidden Files:"), hiddenCheck_);

    auto ignOwner{std::make_unique<QPlainTextEdit>(cmpGroup)};
    ignoreEdit_ = ignOwner.release();
    ignoreEdit_->setPlaceholderText(QStringLiteral("One glob per line (e.g. *.tmp)"));
    ignoreEdit_->setMaximumHeight(64);
    cmpForm->addRow(QStringLiteral("Ignore Globs:"), ignoreEdit_);
    root->addWidget(cmpGroup);

    // Action buttons.
    auto btnRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* btnRow{btnRowOwner.release()};
    auto resetOwner{std::make_unique<QPushButton>(QStringLiteral("Reset Defaults"), this)};
    QPushButton* resetBtn{resetOwner.release()};
    auto cancelOwner{std::make_unique<QPushButton>(QStringLiteral("Cancel"), this)};
    QPushButton* cancelBtn{cancelOwner.release()};
    auto okOwner{std::make_unique<QPushButton>(QStringLiteral("Apply"), this)};
    QPushButton* okBtn{okOwner.release()};
    okBtn->setDefault(true);

    btnRow->addWidget(resetBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    root->addLayout(btnRow);

    connect(resetBtn, &QPushButton::clicked, this, &ScanSettingsDialog::resetDefaults);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(okBtn, &QPushButton::clicked, this, &ScanSettingsDialog::applyAndAccept);
}

void ScanSettingsDialog::populateDeviceTable(const tfm::file::ScanSettings& settings) {
    deviceTable_->setRowCount(0);
    const std::vector<tfm::file::DeviceRootInfo> devices{controller_.detectedDevices()};
    for (const tfm::file::DeviceRootInfo& dev : devices) {
        const int row{deviceTable_->rowCount()};
        deviceTable_->insertRow(row);

        auto idItemOwner{std::make_unique<QTableWidgetItem>(QString::fromUtf8(dev.deviceId.c_str()))};
        QTableWidgetItem* idItem{idItemOwner.release()};
        idItem->setFlags(idItem->flags() & ~Qt::ItemIsEditable);
        deviceTable_->setItem(row, 0, idItem);

        const std::string_view kindSv{tfm::file::storageKindName(dev.storageKind)};
        auto kindItemOwner{std::make_unique<QTableWidgetItem>(
            QString::fromUtf8(kindSv.data(), static_cast<int>(kindSv.size())))};
        QTableWidgetItem* kindItem{kindItemOwner.release()};
        kindItem->setFlags(kindItem->flags() & ~Qt::ItemIsEditable);
        deviceTable_->setItem(row, 1, kindItem);

        QSpinBox* spin{makeOpsSpin(deviceTable_)};
        spin->setValue(static_cast<int>(settings.resolveOpsForDevice(dev)));
        deviceTable_->setCellWidget(row, 2, spin);
    }
}

void ScanSettingsDialog::loadFromSettings(const tfm::file::ScanSettings& settings) {
    modeCombo_->setCurrentIndex(
        (settings.concurrencyMode == tfm::file::ConcurrencyMode::Fixed) ? 1 : 0);
    fixedOpsSpin_->setValue(static_cast<int>(settings.fixedParallelOps));
    ssdOpsSpin_->setValue(static_cast<int>(settings.ssdParallelOps));
    hddOpsSpin_->setValue(static_cast<int>(settings.hddParallelOps));
    netOpsSpin_->setValue(static_cast<int>(settings.networkParallelOps));
    unkOpsSpin_->setValue(static_cast<int>(settings.unknownParallelOps));

    int cmpIdx{0};
    if (settings.compareVariant == tfm::file::CompareVariant::FileSize) {
        cmpIdx = 1;
    } else if (settings.compareVariant == tfm::file::CompareVariant::FileContent) {
        cmpIdx = 2;
    }
    compareCombo_->setCurrentIndex(cmpIdx);
    toleranceSpin_->setValue(static_cast<int>(settings.mtimeToleranceMs));
    symlinkCombo_->setCurrentIndex(
        (settings.symlinkPolicy == tfm::file::SymlinkPolicy::FollowDirect) ? 1 : 0);
    maxDepthSpin_->setValue(static_cast<int>(settings.maxDepth));
    hiddenCheck_->setChecked(settings.includeHidden);

    QStringList lines{};
    for (const std::string& g : settings.ignoreGlobs) {
        lines.append(QString::fromUtf8(g.c_str()));
    }
    ignoreEdit_->setPlainText(lines.join(QStringLiteral("\n")));

    populateDeviceTable(settings);
}

tfm::file::ScanSettings ScanSettingsDialog::currentSettings() const {
    tfm::file::ScanSettings out{};
    out.concurrencyMode = (modeCombo_->currentIndex() == 1)
        ? tfm::file::ConcurrencyMode::Fixed
        : tfm::file::ConcurrencyMode::AutoByDevice;
    out.fixedParallelOps = static_cast<std::uint32_t>(fixedOpsSpin_->value());
    out.ssdParallelOps = static_cast<std::uint32_t>(ssdOpsSpin_->value());
    out.hddParallelOps = static_cast<std::uint32_t>(hddOpsSpin_->value());
    out.networkParallelOps = static_cast<std::uint32_t>(netOpsSpin_->value());
    out.unknownParallelOps = static_cast<std::uint32_t>(unkOpsSpin_->value());

    if (compareCombo_->currentIndex() == 1) {
        out.compareVariant = tfm::file::CompareVariant::FileSize;
    } else if (compareCombo_->currentIndex() == 2) {
        out.compareVariant = tfm::file::CompareVariant::FileContent;
    } else {
        out.compareVariant = tfm::file::CompareVariant::FileTimeAndSize;
    }

    out.mtimeToleranceMs = static_cast<std::int64_t>(toleranceSpin_->value());
    out.symlinkPolicy = (symlinkCombo_->currentIndex() == 1)
        ? tfm::file::SymlinkPolicy::FollowDirect
        : tfm::file::SymlinkPolicy::Skip;
    out.maxDepth = static_cast<std::size_t>(maxDepthSpin_->value());
    out.includeHidden = hiddenCheck_->isChecked();

    const QStringList lines{ignoreEdit_->toPlainText().split('\n', Qt::SkipEmptyParts)};
    for (const QString& line : lines) {
        const QString trimmed{line.trimmed()};
        if (!trimmed.isEmpty()) {
            out.ignoreGlobs.emplace_back(trimmed.toUtf8().constData());
        }
    }

    for (int row{0}; row < deviceTable_->rowCount(); ++row) {
        const QTableWidgetItem* idItem{deviceTable_->item(row, 0)};
        const auto* spin{qobject_cast<const QSpinBox*>(deviceTable_->cellWidget(row, 2))};
        if (idItem != nullptr && spin != nullptr) {
            const std::string devId{idItem->text().toUtf8().constData()};
            (void)out.setDeviceOverride(devId, static_cast<std::uint32_t>(spin->value()));
        }
    }
    return out;
}

void ScanSettingsDialog::applyAndAccept() {
    controller_.updateScanSettings(currentSettings());
    accept();
}

void ScanSettingsDialog::resetDefaults() {
    loadFromSettings(tfm::file::ScanSettings{});
}

} // namespace tfm::gui
