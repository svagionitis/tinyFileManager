/// @file FacetFilterBar.cpp
/// @brief Implementation of compact Qt6 FacetFilterBar widget.
#include "FacetFilterBar.h"

#include <cstdint>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <QHBoxLayout>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariant>

#include "ThemePalette.h"

namespace tfm::gui {
namespace {

constexpr int kSetModeAll{0};
constexpr int kSetModeAny{1};
constexpr int kSetModeNone{2};

void repopulateTextCombo(QComboBox* combo,
                         const QString& allLabel,
                         const std::vector<std::string>& items) {
    if (combo == nullptr) {
        return;
    }
    const QString prev{(combo->currentIndex() > 0) ? combo->currentText() : QString{}};
    combo->clear();
    combo->addItem(allLabel);
    for (const std::string& s : items) {
        combo->addItem(QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size())));
    }
    if (!prev.isEmpty()) {
        int idx{combo->findText(prev, Qt::MatchFixedString)};
        if (idx <= 0) {
            combo->addItem(prev);
            idx = combo->count() - 1;
        }
        combo->setCurrentIndex(idx);
    } else {
        combo->setCurrentIndex(0);
    }
}

void selectOrInsertText(QComboBox* combo, const std::string& val) {
    if (combo == nullptr) {
        return;
    }
    if (val.empty()) {
        combo->setCurrentIndex(0);
        return;
    }
    const QString target{QString::fromUtf8(val.c_str(), static_cast<qsizetype>(val.size()))};
    int idx{combo->findText(target, Qt::MatchFixedString)};
    if (idx <= 0) {
        combo->addItem(target);
        idx = combo->count() - 1;
    }
    combo->setCurrentIndex(idx);
}

} // namespace

FacetFilterBar::FacetFilterBar(QWidget* parent) : QWidget{parent} {
    auto timerOwner{std::make_unique<QTimer>(this)};
    emitTimer_ = timerOwner.release();
    emitTimer_->setSingleShot(true);
    emitTimer_->setInterval(kFilterDebounceMs);
    connect(emitTimer_, &QTimer::timeout, this, [this]() {
        if (!updating_) {
            emit criteriaChanged(currentCriteria());
        }
    });

    auto outerOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* outer{outerOwner.release()};
    outer->setContentsMargins(4, 2, 4, 2);
    outer->setSpacing(2);

    auto row1Owner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* layout{row1Owner.release()};
    layout->setContentsMargins(0, 0, 0, 0);
    outer->addLayout(layout);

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
    missingTrailerCheck_ = makeCheck(QStringLiteral("No Trailer"));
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

    auto moreOwner{std::make_unique<QPushButton>(QStringLiteral("More"), this)};
    moreBtn_ = moreOwner.release();
    moreBtn_->setCheckable(true);
    moreBtn_->setChecked(false);
    layout->addWidget(moreBtn_);

    auto clearOwner{std::make_unique<QPushButton>(QStringLiteral("Clear"), this)};
    clearBtn_ = clearOwner.release();
    layout->addWidget(clearBtn_);

    auto presetOwner{std::make_unique<QComboBox>(this)};
    presetCombo_ = presetOwner.release();
    presetCombo_->addItem(QStringLiteral("Presets..."));
    layout->addWidget(presetCombo_);

    auto savePresetOwner{std::make_unique<QPushButton>(QStringLiteral("Save..."), this)};
    savePresetBtn_ = savePresetOwner.release();
    layout->addWidget(savePresetBtn_);

    auto delPresetOwner{std::make_unique<QPushButton>(QStringLiteral("Del"), this)};
    delPresetBtn_ = delPresetOwner.release();
    layout->addWidget(delPresetBtn_);

    auto countOwner{std::make_unique<QLabel>(this)};
    countLabel_ = countOwner.release();
    layout->addWidget(countLabel_);
    layout->addStretch();

    // Row 2: Extended facets (Genre, Tag, Certification, Studio, Media Source, Data Source, Movie Set).
    auto extWrapOwner{std::make_unique<QWidget>(this)};
    extendedRow_ = extWrapOwner.release();
    auto row2Owner{std::make_unique<QHBoxLayout>(extendedRow_)};
    QHBoxLayout* row2{row2Owner.release()};
    row2->setContentsMargins(0, 0, 0, 0);

    auto makeExtCombo = [this, row2](const QString& allLabel) -> QComboBox* {
        auto cb{std::make_unique<QComboBox>(extendedRow_)};
        QComboBox* ptr{cb.release()};
        ptr->addItem(allLabel);
        row2->addWidget(ptr);
        connect(ptr, QOverload<int>::of(&QComboBox::currentIndexChanged),
                this, [this](int) { emitCurrent(); });
        return ptr;
    };

    genreCombo_ = makeExtCombo(QStringLiteral("Genre: All"));
    tagCombo_ = makeExtCombo(QStringLiteral("Tag: All"));
    certCombo_ = makeExtCombo(QStringLiteral("Cert: All"));
    studioCombo_ = makeExtCombo(QStringLiteral("Studio: All"));

    mediaSourceCombo_ = makeExtCombo(QStringLiteral("Media: All"));
    mediaSourceCombo_->setItemData(0, static_cast<int>(tfm::media::MediaSource::Unknown));
    const tfm::media::MediaSource kMediaSources[]{
        tfm::media::MediaSource::BluRay,
        tfm::media::MediaSource::UhdBluRay,
        tfm::media::MediaSource::Dvd,
        tfm::media::MediaSource::WebDl,
        tfm::media::MediaSource::WebRip,
        tfm::media::MediaSource::Hdtv,
        tfm::media::MediaSource::Vhs,
        tfm::media::MediaSource::LaserDisc,
        tfm::media::MediaSource::Cam,
        tfm::media::MediaSource::DiscStub
    };
    for (const tfm::media::MediaSource ms : kMediaSources) {
        const std::string_view slug{tfm::media::mediaSourceSlug(ms)};
        mediaSourceCombo_->addItem(
            QString::fromUtf8(slug.data(), static_cast<qsizetype>(slug.size())),
            static_cast<int>(ms));
    }

    dataSourceCombo_ = makeExtCombo(QStringLiteral("Source: All"));
    dataSourceCombo_->setItemData(0, QVariant::fromValue(static_cast<qulonglong>(0ULL)));

    movieSetCombo_ = makeExtCombo(QStringLiteral("Set: All"));
    movieSetCombo_->addItem(QStringLiteral("In Any Set"));
    movieSetCombo_->addItem(QStringLiteral("No Set"));
    row2->addStretch();

    extendedRow_->setVisible(false);
    outer->addWidget(extendedRow_);

    connect(moreBtn_, &QPushButton::toggled, this, [this](bool checked) {
        if (extendedRow_ != nullptr) {
            extendedRow_->setVisible(checked);
        }
    });

    connect(watchedCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emitCurrent(); });
    connect(resCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emitCurrent(); });
    connect(codecCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int) { emitCurrent(); });
    connect(clearBtn_, &QPushButton::clicked, this, &FacetFilterBar::clearFilters);
    connect(presetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int idx) {
                if (updating_ || idx <= 0 || presetCombo_ == nullptr) {
                    return;
                }
                emit loadPresetRequested(presetCombo_->itemText(idx));
            });
    connect(savePresetBtn_, &QPushButton::clicked, this, [this]() {
        emit savePresetRequested();
    });
    connect(delPresetBtn_, &QPushButton::clicked, this, [this]() {
        const QString name{selectedPresetName()};
        if (!name.isEmpty()) {
            emit deletePresetRequested(name);
        }
    });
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
    if (missingTrailerCheck_ != nullptr && missingTrailerCheck_->isChecked()) {
        c.hasTrailer = tfm::media::TriFilter::OnlyNo;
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
    if (genreCombo_ != nullptr && genreCombo_->currentIndex() > 0) {
        c.genre = genreCombo_->currentText().toUtf8().toStdString();
    }
    if (tagCombo_ != nullptr && tagCombo_->currentIndex() > 0) {
        c.tag = tagCombo_->currentText().toUtf8().toStdString();
    }
    if (certCombo_ != nullptr && certCombo_->currentIndex() > 0) {
        c.certification = certCombo_->currentText().toUtf8().toStdString();
    }
    if (studioCombo_ != nullptr && studioCombo_->currentIndex() > 0) {
        c.studio = studioCombo_->currentText().toUtf8().toStdString();
    }
    if (mediaSourceCombo_ != nullptr && mediaSourceCombo_->currentIndex() > 0) {
        const int raw{mediaSourceCombo_->currentData().toInt()};
        c.mediaSource = static_cast<tfm::media::MediaSource>(raw);
    }
    if (dataSourceCombo_ != nullptr && dataSourceCombo_->currentIndex() > 0) {
        c.dataSourceId = static_cast<std::uint64_t>(dataSourceCombo_->currentData().toULongLong());
    }
    if (movieSetCombo_ != nullptr) {
        const int setIdx{movieSetCombo_->currentIndex()};
        if (setIdx == kSetModeAny) {
            c.hasMovieSet = tfm::media::TriFilter::OnlyYes;
        } else if (setIdx == kSetModeNone) {
            c.hasMovieSet = tfm::media::TriFilter::OnlyNo;
        } else if (setIdx > kSetModeNone) {
            c.movieSet = movieSetCombo_->currentText().toUtf8().toStdString();
        }
    }
    return c;
}

void FacetFilterBar::clearFilters() {
    applyCriteria(tfm::media::MediaFilterCriteria{});
    if (presetCombo_ != nullptr) {
        updating_ = true;
        presetCombo_->setCurrentIndex(0);
        updating_ = false;
    }
}

void FacetFilterBar::applyCriteria(const tfm::media::MediaFilterCriteria& criteria) {
    updating_ = true;
    if (missingNfoCheck_ != nullptr) {
        missingNfoCheck_->setChecked(criteria.hasNfo == tfm::media::TriFilter::OnlyNo);
    }
    if (missingArtCheck_ != nullptr) {
        missingArtCheck_->setChecked(criteria.hasArtwork == tfm::media::TriFilter::OnlyNo);
    }
    if (missingSubsCheck_ != nullptr) {
        missingSubsCheck_->setChecked(criteria.hasSubtitles == tfm::media::TriFilter::OnlyNo);
    }
    if (missingTrailerCheck_ != nullptr) {
        missingTrailerCheck_->setChecked(criteria.hasTrailer == tfm::media::TriFilter::OnlyNo);
    }
    if (duplicatesCheck_ != nullptr) {
        duplicatesCheck_->setChecked(criteria.isDuplicate == tfm::media::TriFilter::OnlyYes);
    }
    if (watchedCombo_ != nullptr) {
        int watchedIdx{0};
        if (criteria.watched == tfm::media::TriFilter::OnlyYes) {
            watchedIdx = 1;
        } else if (criteria.watched == tfm::media::TriFilter::OnlyNo) {
            watchedIdx = 2;
        }
        watchedCombo_->setCurrentIndex(watchedIdx);
    }
    if (resCombo_ != nullptr) {
        int resIdx{0};
        switch (criteria.resolution) {
            case tfm::media::ResolutionFilter::Uhd4K:
                resIdx = 1;
                break;
            case tfm::media::ResolutionFilter::Qhd1440p:
                resIdx = 2;
                break;
            case tfm::media::ResolutionFilter::Fhd1080p:
                resIdx = 3;
                break;
            case tfm::media::ResolutionFilter::Hd720p:
                resIdx = 4;
                break;
            case tfm::media::ResolutionFilter::Sd:
                resIdx = 5;
                break;
            case tfm::media::ResolutionFilter::Any:
            default:
                resIdx = 0;
                break;
        }
        resCombo_->setCurrentIndex(resIdx);
    }
    if (codecCombo_ != nullptr) {
        int codecIdx{0};
        if (!criteria.videoCodec.empty()) {
            const QString target{QString::fromUtf8(
                criteria.videoCodec.c_str(), static_cast<qsizetype>(criteria.videoCodec.size()))};
            const int found{codecCombo_->findText(target, Qt::MatchFixedString)};
            if (found > 0) {
                codecIdx = found;
            }
        }
        codecCombo_->setCurrentIndex(codecIdx);
    }
    if (minYearSpin_ != nullptr) {
        minYearSpin_->setValue(static_cast<int>(criteria.minYear));
    }
    if (maxYearSpin_ != nullptr) {
        maxYearSpin_->setValue(static_cast<int>(criteria.maxYear));
    }
    selectOrInsertText(genreCombo_, criteria.genre);
    selectOrInsertText(tagCombo_, criteria.tag);
    selectOrInsertText(certCombo_, criteria.certification);
    selectOrInsertText(studioCombo_, criteria.studio);
    if (mediaSourceCombo_ != nullptr) {
        const int found{mediaSourceCombo_->findData(static_cast<int>(criteria.mediaSource))};
        mediaSourceCombo_->setCurrentIndex((found >= 0) ? found : 0);
    }
    if (dataSourceCombo_ != nullptr) {
        if (criteria.dataSourceId == 0U) {
            dataSourceCombo_->setCurrentIndex(0);
        } else {
            const QVariant targetVar{QVariant::fromValue(static_cast<qulonglong>(criteria.dataSourceId))};
            int found{dataSourceCombo_->findData(targetVar)};
            if (found <= 0) {
                dataSourceCombo_->addItem(
                    QStringLiteral("Source #") + QString::number(criteria.dataSourceId),
                    targetVar);
                found = dataSourceCombo_->count() - 1;
            }
            dataSourceCombo_->setCurrentIndex(found);
        }
    }
    if (movieSetCombo_ != nullptr) {
        if (!criteria.movieSet.empty()) {
            const QString target{QString::fromUtf8(
                criteria.movieSet.c_str(), static_cast<qsizetype>(criteria.movieSet.size()))};
            int found{movieSetCombo_->findText(target, Qt::MatchFixedString)};
            if (found <= kSetModeNone) {
                movieSetCombo_->addItem(target);
                found = movieSetCombo_->count() - 1;
            }
            movieSetCombo_->setCurrentIndex(found);
        } else if (criteria.hasMovieSet == tfm::media::TriFilter::OnlyYes) {
            movieSetCombo_->setCurrentIndex(kSetModeAny);
        } else if (criteria.hasMovieSet == tfm::media::TriFilter::OnlyNo) {
            movieSetCombo_->setCurrentIndex(kSetModeNone);
        } else {
            movieSetCombo_->setCurrentIndex(kSetModeAll);
        }
    }
    const bool hasExtended{!criteria.genre.empty() || !criteria.tag.empty() ||
                             !criteria.certification.empty() || !criteria.studio.empty() ||
                             (criteria.mediaSource != tfm::media::MediaSource::Unknown) ||
                             (criteria.dataSourceId != 0U) ||
                             (criteria.hasMovieSet != tfm::media::TriFilter::Any) ||
                             !criteria.movieSet.empty()};
    if (hasExtended) {
        setExtendedVisible(true);
    }
    updating_ = false;
    flushCriteria();
}

void FacetFilterBar::setPresetNames(const QStringList& names) {
    if (presetCombo_ == nullptr) {
        return;
    }
    const QString prev{selectedPresetName()};
    updating_ = true;
    presetCombo_->clear();
    presetCombo_->addItem(QStringLiteral("Presets..."));
    for (const QString& n : names) {
        presetCombo_->addItem(n);
    }
    const int idx{prev.isEmpty() ? 0 : presetCombo_->findText(prev, Qt::MatchFixedString)};
    presetCombo_->setCurrentIndex(idx > 0 ? idx : 0);
    updating_ = false;
}

void FacetFilterBar::selectPreset(const QString& name) {
    if (presetCombo_ == nullptr) {
        return;
    }
    updating_ = true;
    const int idx{name.isEmpty() ? 0 : presetCombo_->findText(name, Qt::MatchFixedString)};
    presetCombo_->setCurrentIndex(idx > 0 ? idx : 0);
    updating_ = false;
}

QString FacetFilterBar::selectedPresetName() const {
    if (presetCombo_ == nullptr || presetCombo_->currentIndex() <= 0) {
        return QString{};
    }
    return presetCombo_->currentText();
}

void FacetFilterBar::updateMatchCount(int shown, int total) {
    if (countLabel_ != nullptr) {
        countLabel_->setText(QStringLiteral("Showing %1 / %2").arg(shown).arg(total));
    }
}

void FacetFilterBar::setFacetOptions(const tfm::media::MediaFacetOptions& opts) {
    updating_ = true;
    repopulateTextCombo(genreCombo_, QStringLiteral("Genre: All"), opts.genres);
    repopulateTextCombo(tagCombo_, QStringLiteral("Tag: All"), opts.tags);
    repopulateTextCombo(certCombo_, QStringLiteral("Cert: All"), opts.certifications);
    repopulateTextCombo(studioCombo_, QStringLiteral("Studio: All"), opts.studios);
    if (movieSetCombo_ != nullptr) {
        const int prevIdx{movieSetCombo_->currentIndex()};
        const QString prevText{(prevIdx > kSetModeNone) ? movieSetCombo_->currentText() : QString{}};
        movieSetCombo_->clear();
        movieSetCombo_->addItem(QStringLiteral("Set: All"));
        movieSetCombo_->addItem(QStringLiteral("In Any Set"));
        movieSetCombo_->addItem(QStringLiteral("No Set"));
        for (const std::string& setName : opts.movieSets) {
            movieSetCombo_->addItem(
                QString::fromUtf8(setName.c_str(), static_cast<qsizetype>(setName.size())));
        }
        if (prevIdx == kSetModeAny || prevIdx == kSetModeNone) {
            movieSetCombo_->setCurrentIndex(prevIdx);
        } else if (!prevText.isEmpty()) {
            int found{movieSetCombo_->findText(prevText, Qt::MatchFixedString)};
            if (found <= kSetModeNone) {
                movieSetCombo_->addItem(prevText);
                found = movieSetCombo_->count() - 1;
            }
            movieSetCombo_->setCurrentIndex(found);
        } else {
            movieSetCombo_->setCurrentIndex(kSetModeAll);
        }
    }
    updating_ = false;
}

void FacetFilterBar::setDataSources(const QVector<QPair<std::uint64_t, QString>>& sources) {
    if (dataSourceCombo_ == nullptr) {
        return;
    }
    updating_ = true;
    const std::uint64_t prevId{(dataSourceCombo_->currentIndex() > 0)
                                   ? static_cast<std::uint64_t>(
                                         dataSourceCombo_->currentData().toULongLong())
                                   : 0U};
    dataSourceCombo_->clear();
    dataSourceCombo_->addItem(QStringLiteral("Source: All"),
                              QVariant::fromValue(static_cast<qulonglong>(0ULL)));
    for (const auto& pair : sources) {
        dataSourceCombo_->addItem(pair.second,
                                  QVariant::fromValue(static_cast<qulonglong>(pair.first)));
    }
    if (prevId > 0U) {
        const QVariant targetVar{QVariant::fromValue(static_cast<qulonglong>(prevId))};
        int found{dataSourceCombo_->findData(targetVar)};
        if (found <= 0) {
            dataSourceCombo_->addItem(QStringLiteral("Source #") + QString::number(prevId), targetVar);
            found = dataSourceCombo_->count() - 1;
        }
        dataSourceCombo_->setCurrentIndex(found);
    } else {
        dataSourceCombo_->setCurrentIndex(0);
    }
    updating_ = false;
}

void FacetFilterBar::setExtendedVisible(bool visible) {
    if (moreBtn_ != nullptr) {
        moreBtn_->setChecked(visible);
    }
    if (extendedRow_ != nullptr) {
        extendedRow_->setVisible(visible);
    }
}

bool FacetFilterBar::isExtendedVisible() const noexcept {
    return (extendedRow_ != nullptr) && extendedRow_->isVisibleTo(this);
}

void FacetFilterBar::flushCriteria() {
    if (emitTimer_ != nullptr) {
        emitTimer_->stop();
    }
    if (updating_) {
        return;
    }
    emit criteriaChanged(currentCriteria());
}

bool FacetFilterBar::hasPendingEmit() const noexcept {
    return (emitTimer_ != nullptr) && emitTimer_->isActive();
}

void FacetFilterBar::emitCurrent() {
    if (updating_) {
        return;
    }
    if (emitTimer_ != nullptr) {
        emitTimer_->start();
        return;
    }
    emit criteriaChanged(currentCriteria());
}

} // namespace tfm::gui
