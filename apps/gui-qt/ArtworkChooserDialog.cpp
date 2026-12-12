/// @file ArtworkChooserDialog.cpp
/// @brief Implementation of tabbed Qt6 Artwork & Trailer Chooser dialog.
#include "ArtworkChooserDialog.h"

#include <memory>
#include <optional>
#include <string>

#include <QHBoxLayout>
#include <QHeaderView>
#include <QSize>
#include <QVBoxLayout>

#include "ArtworkDownloader.h"
#include "MediaValueObjects.h"

namespace tfm::gui {

ArtworkChooserDialog::ArtworkChooserDialog(tfm::qt::FileManagerController& controller,
                                           const QString& targetDir,
                                           const QString& stem,
                                           QWidget* parent)
    : QDialog{parent}, controller_{controller}, targetDir_{targetDir}, stem_{stem} {
    setWindowTitle(QStringLiteral("Artwork & Trailer Chooser"));
    resize(780, 520);

    auto rootLayoutOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* rootLayout{rootLayoutOwner.release()};

    auto tabsOwner{std::make_unique<QTabWidget>(this)};
    tabs_ = tabsOwner.release();
    rootLayout->addWidget(tabs_, 1);

    // Tab 1: Artwork thumbnail icon-grid + kind filter.
    auto artPageOwner{std::make_unique<QWidget>(tabs_)};
    QWidget* artPage{artPageOwner.release()};
    auto artLayoutOwner{std::make_unique<QVBoxLayout>(artPage)};
    QVBoxLayout* artLayout{artLayoutOwner.release()};

    auto filterRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* filterRow{filterRowOwner.release()};
    auto filterLbl{std::make_unique<QLabel>(QStringLiteral("Type:"), artPage)};
    filterRow->addWidget(filterLbl.release());
    auto comboOwner{std::make_unique<QComboBox>(artPage)};
    kindFilterCombo_ = comboOwner.release();
    kindFilterCombo_->addItems({
        QStringLiteral("All"), QStringLiteral("Poster"), QStringLiteral("Fanart"),
        QStringLiteral("ClearLogo"), QStringLiteral("Banner"), QStringLiteral("DiscArt")});
    filterRow->addWidget(kindFilterCombo_);
    filterRow->addStretch();
    artLayout->addLayout(filterRow);

    auto gridOwner{std::make_unique<QListView>(artPage)};
    artworkGrid_ = gridOwner.release();
    artworkGrid_->setModel(controller_.artworkModel());
    artworkGrid_->setViewMode(QListView::IconMode);
    artworkGrid_->setIconSize(QSize{140, 200});
    artworkGrid_->setGridSize(QSize{170, 240});
    artworkGrid_->setResizeMode(QListView::Adjust);
    artworkGrid_->setWordWrap(true);
    artLayout->addWidget(artworkGrid_, 1);
    tabs_->addTab(artPage, QStringLiteral("Artwork"));

    // Tab 2: Trailers table + Save .strm action.
    auto trPageOwner{std::make_unique<QWidget>(tabs_)};
    QWidget* trPage{trPageOwner.release()};
    auto trLayoutOwner{std::make_unique<QVBoxLayout>(trPage)};
    QVBoxLayout* trLayout{trLayoutOwner.release()};

    auto trTableOwner{std::make_unique<QTableView>(trPage)};
    trailerTable_ = trTableOwner.release();
    trailerTable_->setModel(controller_.trailerModel());
    trailerTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    trailerTable_->horizontalHeader()->setStretchLastSection(true);
    trLayout->addWidget(trailerTable_, 1);

    auto saveBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Save Selected Trailer (.strm)"), trPage)};
    saveTrailerBtn_ = saveBtnOwner.release();
    trLayout->addWidget(saveTrailerBtn_);
    tabs_->addTab(trPage, QStringLiteral("Trailers"));

    // Bottom naming-template bar with live rendered filename preview.
    auto tmplRowOwner{std::make_unique<QHBoxLayout>()};
    QHBoxLayout* tmplRow{tmplRowOwner.release()};
    auto tmplLbl{std::make_unique<QLabel>(QStringLiteral("Template:"), this)};
    tmplRow->addWidget(tmplLbl.release());
    auto tmplEditOwner{std::make_unique<QLineEdit>(QStringLiteral("${stem}-${kind}.${ext}"), this)};
    templateEdit_ = tmplEditOwner.release();
    tmplRow->addWidget(templateEdit_, 1);
    rootLayout->addLayout(tmplRow);

    auto previewOwner{std::make_unique<QLabel>(this)};
    previewLabel_ = previewOwner.release();
    rootLayout->addWidget(previewLabel_);

    connect(kindFilterCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ArtworkChooserDialog::onKindFilterChanged);
    connect(templateEdit_, &QLineEdit::textChanged,
            this, [this](const QString&) { updateTemplatePreview(); });
    connect(saveTrailerBtn_, &QPushButton::clicked,
            this, &ArtworkChooserDialog::onSaveTrailerClicked);

    updateTemplatePreview();
}

QString ArtworkChooserDialog::renderedPreview() const {
    return (previewLabel_ != nullptr) ? previewLabel_->text() : QString{};
}

void ArtworkChooserDialog::setTemplateText(const QString& tmpl) {
    if (templateEdit_ != nullptr) {
        templateEdit_->setText(tmpl);
    }
    updateTemplatePreview();
}

void ArtworkChooserDialog::updateTemplatePreview() {
    if (templateEdit_ == nullptr || previewLabel_ == nullptr) {
        return;
    }
    std::string rendered{};
    const tfm::scraper::ArtworkError err{tfm::scraper::ArtworkDownloader::renderName(
        templateEdit_->text().toUtf8().toStdString(),
        stem_.toUtf8().toStdString(),
        tfm::media::ArtworkKind::Poster,
        "en", "jpg", 0U, rendered)};
    if (err != tfm::scraper::ArtworkError::Ok) {
        previewLabel_->setText(QStringLiteral("Invalid template"));
    } else {
        previewLabel_->setText(
            QStringLiteral("Preview: ") +
            QString::fromUtf8(rendered.c_str(), static_cast<qsizetype>(rendered.size())));
    }
}

void ArtworkChooserDialog::onKindFilterChanged(int index) {
    std::optional<tfm::media::ArtworkKind> filter{};
    switch (index) {
        case 1:
            filter = tfm::media::ArtworkKind::Poster;
            break;
        case 2:
            filter = tfm::media::ArtworkKind::Fanart;
            break;
        case 3:
            filter = tfm::media::ArtworkKind::ClearLogo;
            break;
        case 4:
            filter = tfm::media::ArtworkKind::Banner;
            break;
        case 5:
            filter = tfm::media::ArtworkKind::DiscArt;
            break;
        default:
            break;
    }
    controller_.artworkModel()->setKindFilter(filter);
}

void ArtworkChooserDialog::onSaveTrailerClicked() {
    if (trailerTable_ == nullptr) {
        return;
    }
    const QModelIndex idx{trailerTable_->currentIndex()};
    if (!idx.isValid()) {
        return;
    }
    const tfm::scraper::TrailerResult* tr{controller_.trailerModel()->trailerAt(idx.row())};
    if (tr == nullptr) {
        return;
    }
    (void)controller_.saveTrailerStrm(targetDir_, stem_, *tr);
}

} // namespace tfm::gui
