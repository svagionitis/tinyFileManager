/// @file FacetFilterBar.cpp
/// @brief Implementation of compact Qt6 FacetFilterBar widget.
#include "FacetFilterBar.h"

#include <cstdint>

#include <memory>

#include <QHBoxLayout>
#include <QString>

namespace tfm::gui {

FacetFilterBar::FacetFilterBar(QWidget* parent) : QWidget{parent} {
    auto layoutOwner{std::make_unique<QHBoxLayout>(this)};
    QHBoxLayout* layout{layoutOwner.release()};
    layout->setContentsMargins(4, 2, 4, 2);

    auto makeCheck = [this, layout](const QString& text) -> QCheckBox* {
        auto cb{std::make_unique<QCheckBox>(text, this)};
        QCheckBox* ptr{cb.release()};
        layout->addWidget(ptr);
        connect(ptr, &QCheckBox::toggled, this, [this](bool) { emitCurrent(); });
        return ptr;
    };

    missingNfoCheck_ = makeCheck(QStringLiteral("No NFO"));
    missingArtCheck_ = makeCheck(QStringLiteral("No Art"));
    missingSubsCheck_ = makeCheck(QStringLiteral("No Subs"));
    duplicatesCheck_ = makeCheck(QStringLiteral("Duplicates"));

    auto watchedOwner{std::make_unique<QComboBox>(this)};
    watchedCombo_ = watchedOwner.release();
    watchedCombo_->addItems({QStringLiteral("Watched: All"),
                             QStringLiteral("Watched"),
                             QStringLiteral("Unwatched")});
    layout->addWidget(watchedCombo_);

    auto resOwner{std::make_unique<QComboBox>(this)};
    resCombo_ = resOwner.release();
    resCombo_->addItems({QStringLiteral("Res: All"),
                         QStringLiteral("4K"),
                         QStringLiteral("1440p"),
                         QStringLiteral("1080p"),
                         QStringLiteral("720p"),
                         QStringLiteral("SD")});
    layout->addWidget(resCombo_);

    auto codecOwner{std::make_unique<QComboBox>(this)};
    codecCombo_ = codecOwner.release();
    codecCombo_->addItems({QStringLiteral("Codec: All"),
                           QStringLiteral("HEVC"),
                           QStringLiteral("AVC"),
                           QStringLiteral("AV1"),
                           QStringLiteral("VP9")});
    layout->addWidget(codecCombo_);

    auto makeYearSpin = [this, layout](const QString& prefix) -> QSpinBox* {
        auto sp{std::make_unique<QSpinBox>(this)};
        QSpinBox* ptr{sp.release()};
        ptr->setRange(0, 2150);
        ptr->setSpecialValueText(prefix + QStringLiteral(": Any"));
        ptr->setPrefix(prefix + QStringLiteral(": "));
        ptr->setValue(0);
        layout->addWidget(ptr);
        connect(ptr, QOverload<int>::of(&QSpinBox::valueChanged),
                this, [this](int) { emitCurrent(); });
        return ptr;
    };
    minYearSpin_ = makeYearSpin(QStringLiteral("From"));
    maxYearSpin_ = makeYearSpin(QStringLiteral("To"));

    auto clearOwner{std::make_unique<QPushButton>(QStringLiteral("Clear"), this)};
    clearBtn_ = clearOwner.release();
    layout->addWidget(clearBtn_);

    auto countOwner{std::make_unique<QLabel>(this)};
    countLabel_ = countOwner.release();
    layout->addWidget(countLabel_);
    layout->addStretch();

    connect(watchedCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emitCurrent(); });
    connect(resCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emitCurrent(); });
    connect(codecCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emitCurrent(); });
    connect(clearBtn_, &QPushButton::clicked, this, &FacetFilterBar::clearFilters);
}

tfm::media::MediaFilterCriteria FacetFilterBar::currentCriteria() const {
    tfm::media::MediaFilterCriteria c{};
    if (missingNfoCheck_ != nullptr && missingNfoCheck_->isChecked()) {
        c.hasNfo = tfm::media::TriFilter::OnlyNo;
    }
    if (missingArtCheck_ != nullptr && missingArtCheck_->isChecked()) {
        c.hasArtwork = tfm::media::TriFilter::OnlyNo;
    }
    if (missingSubsCheck_ != nullptr && missingSubsCheck_->isChecked()) {
        c.hasSubtitles = tfm::media::TriFilter::OnlyNo;
    }
    if (duplicatesCheck_ != nullptr && duplicatesCheck_->isChecked()) {
        c.isDuplicate = tfm::media::TriFilter::OnlyYes;
    }
    if (watchedCombo_ != nullptr) {
        if (watchedCombo_->currentIndex() == 1) {
            c.watched = tfm::media::TriFilter::OnlyYes;
        } else if (watchedCombo_->currentIndex() == 2) {
            c.watched = tfm::media::TriFilter::OnlyNo;
        }
    }
    if (resCombo_ != nullptr) {
        switch (resCombo_->currentIndex()) {
            case 1:
                c.resolution = tfm::media::ResolutionFilter::Uhd4K;
                break;
            case 2:
                c.resolution = tfm::media::ResolutionFilter::Qhd1440p;
                break;
            case 3:
                c.resolution = tfm::media::ResolutionFilter::Fhd1080p;
                break;
            case 4:
                c.resolution = tfm::media::ResolutionFilter::Hd720p;
                break;
            case 5:
                c.resolution = tfm::media::ResolutionFilter::Sd;
                break;
            default:
                break;
        }
    }
    if (codecCombo_ != nullptr && codecCombo_->currentIndex() > 0) {
        c.videoCodec = codecCombo_->currentText().toUtf8().toStdString();
    }
    if (minYearSpin_ != nullptr && minYearSpin_->value() > 0) {
        c.minYear = static_cast<std::uint16_t>(minYearSpin_->value());
    }
    if (maxYearSpin_ != nullptr && maxYearSpin_->value() > 0) {
        c.maxYear = static_cast<std::uint16_t>(maxYearSpin_->value());
    }
    return c;
}

void FacetFilterBar::clearFilters() {
    if (missingNfoCheck_ != nullptr) {
        missingNfoCheck_->setChecked(false);
    }
    if (missingArtCheck_ != nullptr) {
        missingArtCheck_->setChecked(false);
    }
    if (missingSubsCheck_ != nullptr) {
        missingSubsCheck_->setChecked(false);
    }
    if (duplicatesCheck_ != nullptr) {
        duplicatesCheck_->setChecked(false);
    }
    if (watchedCombo_ != nullptr) {
        watchedCombo_->setCurrentIndex(0);
    }
    if (resCombo_ != nullptr) {
        resCombo_->setCurrentIndex(0);
    }
    if (codecCombo_ != nullptr) {
        codecCombo_->setCurrentIndex(0);
    }
    if (minYearSpin_ != nullptr) {
        minYearSpin_->setValue(0);
    }
    if (maxYearSpin_ != nullptr) {
        maxYearSpin_->setValue(0);
    }
    emitCurrent();
}

void FacetFilterBar::updateMatchCount(int shown, int total) {
    if (countLabel_ != nullptr) {
        countLabel_->setText(QStringLiteral("Showing %1 / %2").arg(shown).arg(total));
    }
}

void FacetFilterBar::emitCurrent() {
    emit criteriaChanged(currentCriteria());
}

} // namespace tfm::gui
