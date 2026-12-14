/// @file BulkEditDialog.cpp
/// @brief Implementation of modal Qt6 BulkEditDialog.
#include "BulkEditDialog.h"

#include <memory>

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

#include "MediaValueObjects.h"

namespace tfm::gui {

namespace {

void populateListModes(QComboBox* combo) {
    combo->addItem(QStringLiteral("No Change"), static_cast<int>(tfm::media::ListEditMode::NoChange));
    combo->addItem(QStringLiteral("Add"), static_cast<int>(tfm::media::ListEditMode::Add));
    combo->addItem(QStringLiteral("Remove"), static_cast<int>(tfm::media::ListEditMode::Remove));
    combo->addItem(QStringLiteral("Replace"), static_cast<int>(tfm::media::ListEditMode::Replace));
}

} // namespace

BulkEditDialog::BulkEditDialog(const QString& entityLabel,
                               int selectedCount,
                               bool allowBatchJobs,
                               QWidget* parent)
    : QDialog{parent} {
    setWindowTitle(QStringLiteral("Bulk Edit & Batch Actions"));
    resize(520, 360);

    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};

    auto hdrOwner{std::make_unique<QLabel>(
        QStringLiteral("Editing %1 selected %2").arg(selectedCount).arg(entityLabel), this)};
    root->addWidget(hdrOwner.release());

    auto formOwner{std::make_unique<QFormLayout>()};
    QFormLayout* form{formOwner.release()};

    // Genres row
    auto gRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* gRow{gRowOwner.release()};
    auto gComboOwner{std::make_unique<QComboBox>(this)};
    genresModeCombo_ = gComboOwner.release();
    populateListModes(genresModeCombo_);
    gRow->addWidget(genresModeCombo_);
    auto gEditOwner{std::make_unique<QLineEdit>(this)};
    genresEdit_ = gEditOwner.release();
    genresEdit_->setPlaceholderText(QStringLiteral("Sci-Fi, Drama, Thriller"));
    gRow->addWidget(genresEdit_, 1);
    form->addRow(QStringLiteral("Genres:"), gRow);

    // Tags row
    auto tRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* tRow{tRowOwner.release()};
    auto tComboOwner{std::make_unique<QComboBox>(this)};
    tagsModeCombo_ = tComboOwner.release();
    populateListModes(tagsModeCombo_);
    tRow->addWidget(tagsModeCombo_);
    auto tEditOwner{std::make_unique<QLineEdit>(this)};
    tagsEdit_ = tEditOwner.release();
    tagsEdit_->setPlaceholderText(QStringLiteral("4K, favorite, watch-later"));
    tRow->addWidget(tagsEdit_, 1);
    form->addRow(QStringLiteral("Tags:"), tRow);

    // Watched row
    auto wRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* wRow{wRowOwner.release()};
    auto wComboOwner{std::make_unique<QComboBox>(this)};
    watchedCombo_ = wComboOwner.release();
    watchedCombo_->addItem(QStringLiteral("No Change"),
                           static_cast<int>(tfm::media::WatchedEdit::NoChange));
    watchedCombo_->addItem(QStringLiteral("Mark Watched"),
                           static_cast<int>(tfm::media::WatchedEdit::MarkWatched));
    watchedCombo_->addItem(QStringLiteral("Mark Unwatched"),
                           static_cast<int>(tfm::media::WatchedEdit::MarkUnwatched));
    wRow->addWidget(watchedCombo_);
    auto casOwner{std::make_unique<QCheckBox>(QStringLiteral("Cascade to episodes"), this)};
    cascadeEpisodesCheck_ = casOwner.release();
    cascadeEpisodesCheck_->setChecked(true);
    wRow->addWidget(cascadeEpisodesCheck_);
    form->addRow(QStringLiteral("Watched:"), wRow);

    // Rating row
    auto rRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* rRow{rRowOwner.release()};
    auto rComboOwner{std::make_unique<QComboBox>(this)};
    ratingModeCombo_ = rComboOwner.release();
    ratingModeCombo_->addItem(QStringLiteral("No Change"),
                              static_cast<int>(tfm::media::RatingEdit::NoChange));
    ratingModeCombo_->addItem(QStringLiteral("Set Rating"),
                              static_cast<int>(tfm::media::RatingEdit::Set));
    ratingModeCombo_->addItem(QStringLiteral("Clear Ratings"),
                              static_cast<int>(tfm::media::RatingEdit::Clear));
    rRow->addWidget(ratingModeCombo_);
    auto rSpinOwner{std::make_unique<QDoubleSpinBox>(this)};
    ratingSpin_ = rSpinOwner.release();
    ratingSpin_->setRange(0.0, 10.0);
    ratingSpin_->setSingleStep(0.5);
    ratingSpin_->setValue(8.0);
    rRow->addWidget(ratingSpin_);
    auto rSrcOwner{std::make_unique<QLineEdit>(QStringLiteral("user"), this)};
    ratingSourceEdit_ = rSrcOwner.release();
    ratingSourceEdit_->setMaximumWidth(90);
    rRow->addWidget(ratingSourceEdit_);
    form->addRow(QStringLiteral("Rating:"), rRow);

    root->addLayout(form);

    // Batch queue actions
    auto nfoChkOwner{std::make_unique<QCheckBox>(
        QStringLiteral("Enqueue batch .nfo sidecar rewrite"), this)};
    writeNfoCheck_ = nfoChkOwner.release();
    writeNfoCheck_->setEnabled(allowBatchJobs);
    root->addWidget(writeNfoCheck_);

    auto renRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* renRow{renRowOwner.release()};
    auto renChkOwner{std::make_unique<QCheckBox>(QStringLiteral("Enqueue batch rename:"), this)};
    renameCheck_ = renChkOwner.release();
    renameCheck_->setEnabled(allowBatchJobs);
    renRow->addWidget(renameCheck_);
    auto renEditOwner{std::make_unique<QLineEdit>(QStringLiteral("${title} (${year})"), this)};
    renameTemplateEdit_ = renEditOwner.release();
    renameTemplateEdit_->setEnabled(allowBatchJobs);
    renRow->addWidget(renameTemplateEdit_, 1);
    root->addLayout(renRow);

    auto buttonsOwner{std::make_unique<QDialogButtonBox>(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this)};
    QDialogButtonBox* buttons{buttonsOwner.release()};
    root->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

tfm::media::BulkEditPatch BulkEditDialog::buildPatch() const {
    tfm::media::BulkEditPatch patch{};
    if (genresModeCombo_ != nullptr && genresEdit_ != nullptr) {
        patch.genresMode =
            static_cast<tfm::media::ListEditMode>(genresModeCombo_->currentData().toInt());
        patch.genres =
            tfm::media::BulkMetadataEditor::parseTokenList(genresEdit_->text().toUtf8().toStdString());
    }
    if (tagsModeCombo_ != nullptr && tagsEdit_ != nullptr) {
        patch.tagsMode =
            static_cast<tfm::media::ListEditMode>(tagsModeCombo_->currentData().toInt());
        patch.tags =
            tfm::media::BulkMetadataEditor::parseTokenList(tagsEdit_->text().toUtf8().toStdString());
    }
    if (watchedCombo_ != nullptr) {
        patch.watchedEdit =
            static_cast<tfm::media::WatchedEdit>(watchedCombo_->currentData().toInt());
    }
    if (cascadeEpisodesCheck_ != nullptr) {
        patch.cascadeWatchedToEpisodes = cascadeEpisodesCheck_->isChecked();
    }
    if (ratingModeCombo_ != nullptr) {
        patch.ratingEdit =
            static_cast<tfm::media::RatingEdit>(ratingModeCombo_->currentData().toInt());
    }
    if (ratingSpin_ != nullptr && patch.ratingEdit == tfm::media::RatingEdit::Set) {
        patch.ratingScore =
            tfm::media::RatingScore::create(static_cast<float>(ratingSpin_->value()));
    }
    if (ratingSourceEdit_ != nullptr) {
        patch.ratingSource = ratingSourceEdit_->text().trimmed().toUtf8().toStdString();
    }
    return patch;
}

bool BulkEditDialog::writeNfoRequested() const noexcept {
    return (writeNfoCheck_ != nullptr) && writeNfoCheck_->isEnabled() && writeNfoCheck_->isChecked();
}

bool BulkEditDialog::renameRequested() const noexcept {
    return (renameCheck_ != nullptr) && renameCheck_->isEnabled() && renameCheck_->isChecked();
}

QString BulkEditDialog::renameTemplate() const {
    return (renameTemplateEdit_ != nullptr) ? renameTemplateEdit_->text().trimmed() : QString{};
}

} // namespace tfm::gui
