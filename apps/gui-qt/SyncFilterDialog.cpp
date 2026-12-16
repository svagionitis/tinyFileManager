/// @file SyncFilterDialog.cpp
/// @brief Implementation of FreeFileSync-style SyncFilterDialog.
#include "SyncFilterDialog.h"

#include <cstdint>

#include <memory>
#include <string>
#include <vector>

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

namespace tfm::gui {

namespace {

constexpr std::uint64_t kBytesPerKib{1024U};
constexpr std::uint64_t kBytesPerMib{kBytesPerKib * kBytesPerKib};

std::vector<std::string> splitNonEmptyLines(const QString& text) {
    std::vector<std::string> out{};
    const QStringList lines{text.split(QChar{'\n'})};
    for (const QString& raw : lines) {
        const QString trimmed{raw.trimmed()};
        if (!trimmed.isEmpty()) {
            out.push_back(trimmed.toUtf8().toStdString());
        }
    }
    return out;
}

} // namespace

SyncFilterDialog::SyncFilterDialog(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QDialog{parent}, controller_{controller} {
    setWindowTitle(QStringLiteral("Sync Filters (Include / Exclude / Size / Time-Span)"));
    resize(560, 440);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto incLbl{std::make_unique<QLabel>(QStringLiteral("Include globs (one per line, empty = all):"), this)};
    root->addWidget(incLbl.release());
    auto incOwner{std::make_unique<QPlainTextEdit>(this)};
    includeEdit_ = incOwner.release();
    includeEdit_->setPlaceholderText(QStringLiteral("*\n*.mkv\n*.nfo"));
    root->addWidget(includeEdit_, 1);

    auto excLbl{std::make_unique<QLabel>(QStringLiteral("Exclude globs (override include, one per line):"), this)};
    root->addWidget(excLbl.release());
    auto excOwner{std::make_unique<QPlainTextEdit>(this)};
    excludeEdit_ = excOwner.release();
    excludeEdit_->setPlaceholderText(QStringLiteral("*.tmp\n.git/\nThumbs.db"));
    root->addWidget(excludeEdit_, 1);

    auto sizeRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* sizeRow{sizeRowOwner.release()};
    auto minKbOwner{std::make_unique<QSpinBox>(this)};
    minKbSpin_ = minKbOwner.release();
    minKbSpin_->setRange(0, 1000000000);
    minKbSpin_->setPrefix(QStringLiteral("Min KiB: "));
    minKbSpin_->setSpecialValueText(QStringLiteral("Min KiB: Any"));
    sizeRow->addWidget(minKbSpin_);

    auto maxKbOwner{std::make_unique<QSpinBox>(this)};
    maxKbSpin_ = maxKbOwner.release();
    maxKbSpin_->setRange(0, 1000000000);
    maxKbSpin_->setPrefix(QStringLiteral("Max KiB: "));
    maxKbSpin_->setSpecialValueText(QStringLiteral("Max KiB: Any"));
    sizeRow->addWidget(maxKbSpin_);
    root->addLayout(sizeRow);

    auto ageRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* ageRow{ageRowOwner.release()};
    auto unitOwner{std::make_unique<QComboBox>(this)};
    spanUnitCombo_ = unitOwner.release();
    spanUnitCombo_->addItems({QStringLiteral("Time-Span: Any"),
                              QStringLiteral("Last Hours"),
                              QStringLiteral("Last Days"),
                              QStringLiteral("Last Weeks"),
                              QStringLiteral("Last Months"),
                              QStringLiteral("Last Years")});
    ageRow->addWidget(spanUnitCombo_);

    auto valOwner{std::make_unique<QSpinBox>(this)};
    spanValSpin_ = valOwner.release();
    spanValSpin_->setRange(0, 36500);
    ageRow->addWidget(spanValSpin_);
    root->addLayout(ageRow);

    auto bwRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* bwRow{bwRowOwner.release()};
    auto bwSpinOwner{std::make_unique<QSpinBox>(this)};
    bandwidthMbpsSpin_ = bwSpinOwner.release();
    bandwidthMbpsSpin_->setRange(0, 10000);
    bandwidthMbpsSpin_->setPrefix(QStringLiteral("Limit MB/s: "));
    bandwidthMbpsSpin_->setSpecialValueText(QStringLiteral("Limit MB/s: Unlimited"));
    bandwidthMbpsSpin_->setValue(
        static_cast<int>(controller_.syncBandwidthBps() / (1024ULL * 1024ULL)));
    bwRow->addWidget(bandwidthMbpsSpin_);

    auto resChkOwner{std::make_unique<QCheckBox>(QStringLiteral("Enable Resume (.tfm-part)"), this)};
    resumeCheck_ = resChkOwner.release();
    resumeCheck_->setChecked(controller_.syncEnableResume());
    bwRow->addWidget(resumeCheck_);
    root->addLayout(bwRow);

    auto safetyRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* safetyRow{safetyRowOwner.release()};
    auto lockChkOwner{std::make_unique<QCheckBox>(QStringLiteral("Directory Lockfiles (.tfm.lock)"), this)};
    lockfileCheck_ = lockChkOwner.release();
    lockfileCheck_->setChecked(controller_.syncEnableLockfiles());
    safetyRow->addWidget(lockfileCheck_);

    auto spaceChkOwner{std::make_unique<QCheckBox>(QStringLiteral("Pre-Flight Free-Space Check"), this)};
    freeSpaceCheck_ = spaceChkOwner.release();
    freeSpaceCheck_->setChecked(controller_.syncEnableFreeSpace());
    safetyRow->addWidget(freeSpaceCheck_);
    root->addLayout(safetyRow);

    auto testRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* testRow{testRowOwner.release()};
    auto testEditOwner{std::make_unique<QLineEdit>(this)};
    testPathEdit_ = testEditOwner.release();
    testPathEdit_->setPlaceholderText(QStringLiteral("Test relative path (e.g. movies/a.tmp)"));
    testRow->addWidget(testPathEdit_, 1);
    auto testResOwner{std::make_unique<QLabel>(QStringLiteral("Included"), this)};
    testResultLabel_ = testResOwner.release();
    testRow->addWidget(testResultLabel_);
    root->addLayout(testRow);

    auto buttonsOwner{std::make_unique<QDialogButtonBox>(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this)};
    QDialogButtonBox* buttons{buttonsOwner.release()};
    root->addWidget(buttons);

    loadFromFilter(controller_.syncFilter());
    connect(includeEdit_, &QPlainTextEdit::textChanged, this, &SyncFilterDialog::updateTestPreview);
    connect(excludeEdit_, &QPlainTextEdit::textChanged, this, &SyncFilterDialog::updateTestPreview);
    connect(testPathEdit_, &QLineEdit::textChanged, this, [this](const QString&) { updateTestPreview(); });
    connect(buttons, &QDialogButtonBox::accepted, this, &SyncFilterDialog::onApplyClicked);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void SyncFilterDialog::loadFromFilter(const tfm::sync::SyncFilterSet& filter) {
    QStringList inc{};
    for (const std::string& p : filter.includePatterns) {
        inc.push_back(QString::fromUtf8(p.c_str(), static_cast<qsizetype>(p.size())));
    }
    if (includeEdit_ != nullptr) {
        includeEdit_->setPlainText(inc.join(QChar{'\n'}));
    }
    QStringList exc{};
    for (const std::string& p : filter.excludePatterns) {
        exc.push_back(QString::fromUtf8(p.c_str(), static_cast<qsizetype>(p.size())));
    }
    if (excludeEdit_ != nullptr) {
        excludeEdit_->setPlainText(exc.join(QChar{'\n'}));
    }
    if (minKbSpin_ != nullptr) {
        minKbSpin_->setValue(static_cast<int>(filter.minSizeBytes / 1024U));
    }
    if (maxKbSpin_ != nullptr) {
        maxKbSpin_->setValue(static_cast<int>(filter.maxSizeBytes / 1024U));
    }
    if (spanUnitCombo_ != nullptr) {
        spanUnitCombo_->setCurrentIndex(static_cast<int>(filter.timeSpanUnit));
    }
    if (spanValSpin_ != nullptr) {
        spanValSpin_->setValue(static_cast<int>(filter.timeSpanValue));
    }
}

tfm::sync::SyncFilterSet SyncFilterDialog::buildFilterSet() const {
    tfm::sync::SyncFilterSet f{};
    if (includeEdit_ != nullptr) {
        f.includePatterns = splitNonEmptyLines(includeEdit_->toPlainText());
    }
    if (excludeEdit_ != nullptr) {
        f.excludePatterns = splitNonEmptyLines(excludeEdit_->toPlainText());
    }
    if (minKbSpin_ != nullptr && minKbSpin_->value() > 0) {
        f.minSizeBytes = static_cast<std::uint64_t>(minKbSpin_->value()) * kBytesPerKib;
    }
    if (maxKbSpin_ != nullptr && maxKbSpin_->value() > 0) {
        f.maxSizeBytes = static_cast<std::uint64_t>(maxKbSpin_->value()) * kBytesPerKib;
    }
    if (spanUnitCombo_ != nullptr && spanUnitCombo_->currentIndex() > 0) {
        f.timeSpanUnit = static_cast<tfm::sync::TimeSpanUnit>(spanUnitCombo_->currentIndex());
    }
    if (spanValSpin_ != nullptr && spanValSpin_->value() > 0) {
        f.timeSpanValue = static_cast<std::uint32_t>(spanValSpin_->value());
    }
    return f;
}

QString SyncFilterDialog::testPathStatus(const QString& relPath) const {
    const tfm::sync::SyncFilterSet f{buildFilterSet()};
    const std::string p{relPath.toUtf8().toStdString()};
    const bool ok{tfm::sync::SyncFilter::acceptsSet(p, f.minSizeBytes, 0, f, 0)};
    return ok ? QStringLiteral("Included") : QStringLiteral("Excluded");
}

void SyncFilterDialog::updateTestPreview() {
    if (testPathEdit_ == nullptr || testResultLabel_ == nullptr) {
        return;
    }
    const QString p{testPathEdit_->text().trimmed()};
    if (p.isEmpty()) {
        testResultLabel_->setText(QStringLiteral("-"));
        return;
    }
    testResultLabel_->setText(testPathStatus(p));
}

void SyncFilterDialog::onApplyClicked() {
    controller_.setSyncFilter(buildFilterSet());
    const std::uint64_t bps{
        (bandwidthMbpsSpin_ != nullptr && bandwidthMbpsSpin_->value() > 0)
            ? (static_cast<std::uint64_t>(bandwidthMbpsSpin_->value()) * kBytesPerMib)
            : std::uint64_t{0U}};
    const bool enResume{(resumeCheck_ == nullptr) || resumeCheck_->isChecked()};
    controller_.setSyncTransferOpts(bps, enResume);
    const bool enLock{(lockfileCheck_ == nullptr) || lockfileCheck_->isChecked()};
    const bool enSpace{(freeSpaceCheck_ == nullptr) || freeSpaceCheck_->isChecked()};
    controller_.setSyncSafetyOpts(enLock, enSpace);
    accept();
}

} // namespace tfm::gui
