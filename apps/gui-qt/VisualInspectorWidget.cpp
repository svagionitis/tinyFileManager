/// @file VisualInspectorWidget.cpp
/// @brief Implementation of Qt6 VisualInspectorWidget for Rich Visual Inspector Panel.
#include "VisualInspectorWidget.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <QDesktopServices>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#include "ThemePalette.h"

namespace tfm::gui {

namespace {

[[nodiscard]] QFont adjustFontSize(const QFont& base, int delta, int minSize) {
    QFont adjusted{base};
    if (adjusted.pixelSize() > 0) {
        adjusted.setPixelSize(std::max(minSize, adjusted.pixelSize() + delta));
    } else if (adjusted.pointSize() > 0) {
        adjusted.setPointSize(std::max(minSize, adjusted.pointSize() + delta));
    }
    return adjusted;
}

[[nodiscard]] QString toQStr(const std::string& text) {
    return QString::fromUtf8(text.c_str(), static_cast<qsizetype>(text.size()));
}

[[nodiscard]] QPixmap loadBoundedPixmap(const std::string& path, int maxW, int maxH) {
    if (path.empty()) {
        return {};
    }
    const QFileInfo info{toQStr(path)};
    if (!info.exists() || !info.isFile() ||
        (info.size() <= 0) || (info.size() > VisualInspectorWidget::kMaxImageBytes)) {
        return {};
    }
    const QPixmap raw{info.absoluteFilePath()};
    if (raw.isNull()) {
        return {};
    }
    return raw.scaled(maxW, maxH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

[[nodiscard]] bool isExistingLocalFile(const QString& path) {
    if (path.isEmpty() || path.contains(QChar{0})) {
        return false;
    }
    const QFileInfo info{path};
    return info.exists() && info.isFile();
}

[[nodiscard]] bool isExistingLocalDir(const QString& path) {
    if (path.isEmpty() || path.contains(QChar{0})) {
        return false;
    }
    const QFileInfo info{path};
    return info.exists() && info.isDir();
}

} // namespace

VisualInspectorWidget::VisualInspectorWidget(QWidget* parent)
    : QWidget{parent} {
    auto rootOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* root{rootOwner.release()};
    root->setContentsMargins(kInspectorMargin, kInspectorMargin,
                             kInspectorMargin, kInspectorMargin);
    root->setSpacing(kInspectorSpacing);

    auto fanartOwner{std::make_unique<QLabel>(this)};
    fanartLabel_ = fanartOwner.release();
    fanartLabel_->setAlignment(Qt::AlignCenter);
    fanartLabel_->setMaximumHeight(110);
    fanartLabel_->setVisible(false);
    root->addWidget(fanartLabel_);

    auto headerRow{std::make_unique<QHBoxLayout>()};
    auto posterOwner{std::make_unique<QLabel>(QStringLiteral("No Poster"), this)};
    posterLabel_ = posterOwner.release();
    posterLabel_->setFixedSize(96, 144);
    posterLabel_->setAlignment(Qt::AlignCenter);
    posterLabel_->setFrameShape(QFrame::StyledPanel);
    posterLabel_->setWordWrap(true);
    headerRow->addWidget(posterLabel_);

    auto metaCol{std::make_unique<QVBoxLayout>()};
    auto headOwner{std::make_unique<QLabel>(this)};
    headingLabel_ = headOwner.release();
    headingLabel_->setWordWrap(true);
    QFont headFont{adjustFontSize(headingLabel_->font(), 1, 1)};
    headFont.setBold(true);
    headingLabel_->setFont(headFont);
    metaCol->addWidget(headingLabel_);

    auto subOwner{std::make_unique<QLabel>(this)};
    subheadingLabel_ = subOwner.release();
    subheadingLabel_->setWordWrap(true);
    metaCol->addWidget(subheadingLabel_);

    auto btnRow{std::make_unique<QHBoxLayout>()};
    auto playOwner{std::make_unique<QPushButton>(QStringLiteral("Play Media"), this)};
    playButton_ = playOwner.release();
    playButton_->setEnabled(false);
    btnRow->addWidget(playButton_);

    auto openOwner{std::make_unique<QPushButton>(QStringLiteral("Open Folder"), this)};
    openFolderButton_ = openOwner.release();
    openFolderButton_->setEnabled(false);
    btnRow->addWidget(openFolderButton_);
    metaCol->addLayout(btnRow.release());

    auto linksOwner{std::make_unique<QLabel>(this)};
    linksLabel_ = linksOwner.release();
    linksLabel_->setOpenExternalLinks(true);
    linksLabel_->setTextFormat(Qt::RichText);
    linksLabel_->setWordWrap(true);
    linksLabel_->setVisible(false);
    metaCol->addWidget(linksLabel_);
    metaCol->addStretch(1);

    headerRow->addLayout(metaCol.release(), 1);
    root->addLayout(headerRow.release());

    auto scrollOwner{std::make_unique<QScrollArea>(this)};
    castScroll_ = scrollOwner.release();
    castScroll_->setWidgetResizable(true);
    castScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    castScroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    castScroll_->setFixedHeight(112);
    castScroll_->setVisible(false);

    auto containerOwner{std::make_unique<QWidget>(castScroll_)};
    castContainer_ = containerOwner.release();
    auto castLayoutOwner{std::make_unique<QHBoxLayout>(castContainer_)};
    castLayout_ = castLayoutOwner.release();
    castLayout_->setContentsMargins(2, 2, 2, 2);
    castLayout_->setSpacing(6);
    castScroll_->setWidget(castContainer_);
    root->addWidget(castScroll_);

    auto detailsOwner{std::make_unique<QPlainTextEdit>(this)};
    detailsEdit_ = detailsOwner.release();
    detailsEdit_->setReadOnly(true);
    root->addWidget(detailsEdit_, 1);

    connect(playButton_, &QPushButton::clicked, this, [this]() {
        if (isExistingLocalFile(primaryMediaPath_)) {
            (void)QDesktopServices::openUrl(QUrl::fromLocalFile(primaryMediaPath_));
        }
    });
    connect(openFolderButton_, &QPushButton::clicked, this, [this]() {
        if (isExistingLocalDir(mediaFolderPath_)) {
            (void)QDesktopServices::openUrl(QUrl::fromLocalFile(mediaFolderPath_));
        }
    });
}

void VisualInspectorWidget::updateArtworkLabel(QLabel* label,
                                               const std::string& path,
                                               int maxW,
                                               int maxH,
                                               const QString& placeholder) {
    const QPixmap pix{loadBoundedPixmap(path, maxW, maxH)};
    if (!pix.isNull()) {
        label->setPixmap(pix);
        label->setText({});
        return;
    }
    label->setPixmap(QPixmap{});
    label->setText(placeholder);
}

void VisualInspectorWidget::rebuildCastStrip(const std::vector<tfm::media::CastCard>& cast) {
    while (QLayoutItem* rawItem = castLayout_->takeAt(0)) {
        const std::unique_ptr<QLayoutItem> item{rawItem};
        if (QWidget* w = item->widget()) {
            const std::unique_ptr<QWidget> ownedWidget{w};
        }
    }
    castCardCount_ = 0;

    if (cast.empty()) {
        castScroll_->setVisible(false);
        return;
    }

    for (const tfm::media::CastCard& member : cast) {
        auto cardOwner{std::make_unique<QWidget>(castContainer_)};
        QWidget* card{cardOwner.release()};
        card->setFixedWidth(68);
        card->setToolTip(toQStr(member.role.empty() ? member.name : (member.name + " - " + member.role)));

        auto colOwner{std::make_unique<QVBoxLayout>(card)};
        QVBoxLayout* col{colOwner.release()};
        col->setContentsMargins(0, 0, 0, 0);
        col->setSpacing(2);

        auto picOwner{std::make_unique<QLabel>(card)};
        QLabel* pic{picOwner.release()};
        pic->setFixedSize(56, 78);
        pic->setAlignment(Qt::AlignCenter);
        pic->setFrameShape(QFrame::StyledPanel);
        const QString initial{
            member.name.empty()
                ? QStringLiteral("?")
                : toQStr(member.name.substr(0U, 1U)).toUpper()};
        updateArtworkLabel(pic, member.thumbPath, 56, 78, initial);
        col->addWidget(pic, 0, Qt::AlignHCenter);

        auto nameOwner{std::make_unique<QLabel>(toQStr(member.name), card)};
        QLabel* nameLbl{nameOwner.release()};
        nameLbl->setAlignment(Qt::AlignCenter);
        nameLbl->setFont(adjustFontSize(nameLbl->font(), -1, 7));
        col->addWidget(nameLbl);

        castLayout_->addWidget(card);
        ++castCardCount_;
    }
    castLayout_->addStretch(1);
    castScroll_->setVisible(true);
}

void VisualInspectorWidget::setInspectorData(const tfm::media::InspectorViewData& viewData) {
    headingLabel_->setText(toQStr(viewData.heading));
    subheadingLabel_->setText(toQStr(viewData.subheading));
    detailsEdit_->setPlainText(toQStr(viewData.detailsText));

    updateArtworkLabel(posterLabel_, viewData.posterPath, 96, 144, QStringLiteral("No Poster"));
    const QPixmap fanartPix{loadBoundedPixmap(viewData.fanartPath, 380, 110)};
    if (!fanartPix.isNull()) {
        fanartLabel_->setPixmap(fanartPix);
        fanartLabel_->setVisible(true);
    } else {
        fanartLabel_->setPixmap(QPixmap{});
        fanartLabel_->setVisible(false);
    }

    primaryMediaPath_ = toQStr(viewData.primaryMediaPath);
    mediaFolderPath_ = toQStr(viewData.mediaFolderPath);
    playButton_->setEnabled(isExistingLocalFile(primaryMediaPath_));
    openFolderButton_->setEnabled(isExistingLocalDir(mediaFolderPath_));

    QStringList anchors{};
    for (const tfm::media::ExternalLink& link : viewData.externalLinks) {
        const QString escUrl{toQStr(link.url).toHtmlEscaped()};
        const QString escLabel{toQStr(link.label).toHtmlEscaped()};
        anchors.push_back(QStringLiteral("<a href=\"%1\">%2</a>").arg(escUrl, escLabel));
    }
    if (anchors.isEmpty()) {
        linksLabel_->clear();
        linksLabel_->setVisible(false);
    } else {
        linksLabel_->setText(anchors.join(QStringLiteral(" | ")));
        linksLabel_->setVisible(true);
    }

    rebuildCastStrip(viewData.castCards);
}

void VisualInspectorWidget::clear() {
    setInspectorData({});
}

} // namespace tfm::gui
