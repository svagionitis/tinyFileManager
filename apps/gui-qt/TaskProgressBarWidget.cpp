/// @file TaskProgressBarWidget.cpp
/// @brief Implementation of clickable TaskProgressBarWidget.
#include "TaskProgressBarWidget.h"

#include <memory>

#include <QHBoxLayout>

namespace tfm::gui {

TaskProgressBarWidget::TaskProgressBarWidget(QWidget* parent) : QWidget{parent} {
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Click to view active & remaining background jobs"));

    auto layoutOwner{std::make_unique<QHBoxLayout>(this)};
    QHBoxLayout* layout{layoutOwner.release()};
    layout->setContentsMargins(4, 0, 4, 0);
    layout->setSpacing(6);

    auto lblOwner{std::make_unique<QLabel>(QStringLiteral("Jobs: Idle"), this)};
    label_ = lblOwner.release();
    layout->addWidget(label_);

    auto barOwner{std::make_unique<QProgressBar>(this)};
    bar_ = barOwner.release();
    bar_->setObjectName(QStringLiteral("taskProgressBar"));
    bar_->setFixedWidth(140);
    bar_->setFixedHeight(14);
    bar_->setRange(0, 100);
    bar_->setValue(0);
    bar_->setTextVisible(true);
    bar_->setVisible(false);
    layout->addWidget(bar_);
}

void TaskProgressBarWidget::updateStatus(int remainingCount,
                                         int aggregatePercent,
                                         const QString& headline) {
    if (remainingCount <= 0) {
        label_->setText(QStringLiteral("Jobs: Idle"));
        setToolTip(QStringLiteral("Click to view active & remaining background jobs"));
        bar_->setRange(0, 100);
        bar_->setValue(0);
        bar_->setVisible(false);
        return;
    }
    bar_->setVisible(true);

    QString displayHeadline{headline};
    constexpr qsizetype kMaxHeadlineChars{64};
    if (displayHeadline.size() > kMaxHeadlineChars) {
        displayHeadline = displayHeadline.left(24) + QStringLiteral("...") +
                          displayHeadline.right(37);
    }

    if (remainingCount == 1) {
        label_->setText(displayHeadline);
    } else {
        label_->setText(
            QStringLiteral("%1 (%2 jobs remaining)").arg(displayHeadline).arg(remainingCount));
    }
    setToolTip(headline);
    if (aggregatePercent < 0) {
        bar_->setRange(0, 0); // Indeterminate busy animation.
    } else {
        bar_->setRange(0, 100);
        bar_->setValue(aggregatePercent);
        bar_->setFormat(QStringLiteral("%p%"));
    }
}

QString TaskProgressBarWidget::labelText() const {
    return (label_ != nullptr) ? label_->text() : QString{};
}

void TaskProgressBarWidget::mousePressEvent(QMouseEvent* event) {
    if ((event != nullptr) && (event->button() == Qt::LeftButton)) {
        emit clicked();
    }
    QWidget::mousePressEvent(event);
}

} // namespace tfm::gui
