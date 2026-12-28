/// @file StorageMapWidget.cpp
/// @brief Implementation of Tier 3 Qt6 StorageMapWidget (Cushion Treemap, Sunburst, Icicle).
#include "StorageMapWidget.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <QColor>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPushButton>
#include <QStringList>
#include <QToolTip>
#include <QVBoxLayout>

#include "DiskUsageTree.h"
#include "DisplayFormat.h"
#include "FileValueObjects.h"
#include "TreemapLayout.h"

namespace tfm::gui {

namespace {

constexpr double kPi{3.14159265358979323846};

[[nodiscard]] QColor colorForKind(tfm::file::MediaFileKind kind) noexcept {
    switch (kind) {
        case tfm::file::MediaFileKind::Video:
            return QColor{66, 133, 244};
        case tfm::file::MediaFileKind::Audio:
            return QColor{52, 168, 83};
        case tfm::file::MediaFileKind::Artwork:
            return QColor{251, 188, 5};
        case tfm::file::MediaFileKind::Subtitle:
            return QColor{171, 71, 188};
        case tfm::file::MediaFileKind::Document:
            return QColor{38, 166, 154};
        case tfm::file::MediaFileKind::Archive:
            return QColor{234, 67, 53};
        default:
            return QColor{120, 144, 156};
    }
}

} // namespace

StorageMapWidget::StorageMapWidget(tfm::qt::FileManagerController& controller, QWidget* parent)
    : QWidget{parent}, controller_{controller} {
    setMouseTracking(true);

    auto rootLayoutOwner{std::make_unique<QVBoxLayout>(this)};
    QVBoxLayout* rootLayout{rootLayoutOwner.release()};
    rootLayout->setContentsMargins(4, 4, 4, 4);

    auto barWidgetOwner{std::make_unique<QWidget>(this)};
    toolbarWidget_ = barWidgetOwner.release();
    auto barLayoutOwner{std::make_unique<QHBoxLayout>(toolbarWidget_)};
    QHBoxLayout* bar{barLayoutOwner.release()};
    bar->setContentsMargins(0, 0, 0, 0);

    auto algoOwner{std::make_unique<QComboBox>(toolbarWidget_)};
    algoCombo_ = algoOwner.release();
    algoCombo_->addItem(QStringLiteral("Squarified Treemap"),
                        static_cast<int>(tfm::file::LayoutAlgorithm::Squarified));
    algoCombo_->addItem(QStringLiteral("Strip Treemap"),
                        static_cast<int>(tfm::file::LayoutAlgorithm::Strip));
    algoCombo_->addItem(QStringLiteral("Pivot Treemap (Ordered)"),
                        static_cast<int>(tfm::file::LayoutAlgorithm::PivotBySplitSize));
    algoCombo_->addItem(QStringLiteral("Slice-and-Dice Treemap"),
                        static_cast<int>(tfm::file::LayoutAlgorithm::SliceAndDice));
    algoCombo_->addItem(QStringLiteral("Sunburst (Radial)"),
                        static_cast<int>(tfm::file::LayoutAlgorithm::Sunburst));
    algoCombo_->addItem(QStringLiteral("Icicle Plot"),
                        static_cast<int>(tfm::file::LayoutAlgorithm::Icicle));
    bar->addWidget(algoCombo_);

    auto cushionOwner{std::make_unique<QComboBox>(toolbarWidget_)};
    cushionCombo_ = cushionOwner.release();
    cushionCombo_->addItem(QStringLiteral("Cushion Shading"),
                           static_cast<int>(tfm::file::CushionMode::Enabled));
    cushionCombo_->addItem(QStringLiteral("Flat"),
                           static_cast<int>(tfm::file::CushionMode::Flat));
    bar->addWidget(cushionCombo_);

    auto depthOwner{std::make_unique<QSpinBox>(toolbarWidget_)};
    depthSpin_ = depthOwner.release();
    depthSpin_->setRange(1, 12);
    depthSpin_->setValue(static_cast<int>(maxDepth_));
    depthSpin_->setPrefix(QStringLiteral("Depth: "));
    bar->addWidget(depthSpin_);

    auto upBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Up"), toolbarWidget_)};
    QPushButton* upBtn{upBtnOwner.release()};
    bar->addWidget(upBtn);

    auto resetBtnOwner{std::make_unique<QPushButton>(QStringLiteral("Root"), toolbarWidget_)};
    QPushButton* resetBtn{resetBtnOwner.release()};
    bar->addWidget(resetBtn);

    auto crumbOwner{std::make_unique<QLabel>(QStringLiteral("Scan a folder to view storage map"),
                                             toolbarWidget_)};
    crumbLabel_ = crumbOwner.release();
    bar->addWidget(crumbLabel_, 1);

    rootLayout->addWidget(toolbarWidget_, 0, Qt::AlignTop);
    rootLayout->addStretch(1);

    connect(algoCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) {
            setAlgorithm(static_cast<tfm::file::LayoutAlgorithm>(
                algoCombo_->itemData(idx).toInt()));
        }
    });
    connect(cushionCombo_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx >= 0) {
            setCushionMode(static_cast<tfm::file::CushionMode>(
                cushionCombo_->itemData(idx).toInt()));
        }
    });
    connect(depthSpin_, &QSpinBox::valueChanged, this, [this](int val) {
        setMaxDepth(static_cast<std::uint16_t>(val));
    });
    connect(upBtn, &QPushButton::clicked, &controller_,
            &tfm::qt::FileManagerController::zoomDiskUsageUp);
    connect(resetBtn, &QPushButton::clicked, &controller_,
            &tfm::qt::FileManagerController::resetDiskUsageZoom);
    connect(&controller_, &tfm::qt::FileManagerController::diskUsageUpdated,
            this, &StorageMapWidget::rebuildLayout);
}

void StorageMapWidget::setAlgorithm(tfm::file::LayoutAlgorithm algo) {
    algo_ = algo;
    const int idx{algoCombo_->findData(static_cast<int>(algo))};
    if (idx >= 0 && algoCombo_->currentIndex() != idx) {
        algoCombo_->setCurrentIndex(idx);
    }
    rebuildLayout();
}

void StorageMapWidget::setCushionMode(tfm::file::CushionMode mode) {
    cushionMode_ = mode;
    cacheDirty_ = true;
    update();
}

void StorageMapWidget::setMaxDepth(std::uint16_t depth) {
    maxDepth_ = depth;
    rebuildLayout();
}

QRect StorageMapWidget::canvasRect() const noexcept {
    const int top{(toolbarWidget_ != nullptr) ? (toolbarWidget_->geometry().bottom() + 6) : 36};
    const int w{std::max(1, width() - 8)};
    const int h{std::max(1, height() - top - 4)};
    return QRect{4, top, w, h};
}

void StorageMapWidget::updateBreadcrumbs() {
    const tfm::file::DiskUsageTree& tree{controller_.diskUsageTree()};
    const std::uint32_t rootIdx{controller_.diskUsageRoot()};
    const tfm::file::DiskNode* const root{tree.nodeAt(rootIdx)};
    if (root == nullptr) {
        crumbLabel_->setText(QStringLiteral("No scan data"));
        return;
    }
    const auto crumbs{tree.breadcrumbPath(rootIdx)};
    QStringList parts{};
    for (std::uint32_t id : crumbs) {
        const tfm::file::DiskNode* const n{tree.nodeAt(id)};
        if (n != nullptr) {
            parts.append(QString::fromUtf8(n->name.c_str()));
        }
    }
    crumbLabel_->setText(
        QStringLiteral("%1  (%2)")
            .arg(parts.join(QStringLiteral(" > ")))
            .arg(QString::fromStdString(tfm::file::formatFileSize(root->totalBytes))));
}

void StorageMapWidget::rebuildLayout() {
    updateBreadcrumbs();
    const QRect area{canvasRect()};
    const tfm::file::DiskUsageTree& tree{controller_.diskUsageTree()};
    const std::uint32_t rootIdx{controller_.diskUsageRoot()};

    tfm::file::LayoutOptions opts{};
    opts.algorithm = algo_;
    opts.maxVisibleDepth = maxDepth_;
    opts.paddingPx = (algo_ == tfm::file::LayoutAlgorithm::Icicle) ? 0.0 : 1.0;

    rects_.clear();
    arcs_.clear();
    if (algo_ == tfm::file::LayoutAlgorithm::Sunburst) {
        tfm::file::TreemapLayout::computeSunburst(tree, rootIdx, opts, arcs_);
    } else {
        const tfm::file::RectF vp{
            static_cast<double>(area.x()), static_cast<double>(area.y()),
            static_cast<double>(area.width()), static_cast<double>(area.height())};
        tfm::file::TreemapLayout::computeRects(tree, rootIdx, vp, opts, rects_);
    }
    hoveredNode_ = tfm::file::kInvalidDiskNode;
    cacheDirty_ = true;
    update();
}

void StorageMapWidget::renderCushionCache(int width, int height) {
    if (width <= 0 || height <= 0) {
        cushionCache_ = QImage{};
        return;
    }
    cushionCache_ = QImage{width, height, QImage::Format_RGB32};
    cushionCache_.fill(QColor{30, 32, 36});
    const QRect area{canvasRect()};

    for (const tfm::file::LayoutRect& r : rects_) {
        if (r.isDirectory && r.depth == 0U) {
            continue;
        }
        const QColor base{colorForKind(r.kind)};
        const int x0{std::max(0, static_cast<int>(std::floor(r.bounds.x)) - area.x())};
        const int y0{std::max(0, static_cast<int>(std::floor(r.bounds.y)) - area.y())};
        const int x1{std::min(width, static_cast<int>(std::ceil(r.bounds.x + r.bounds.w)) - area.x())};
        const int y1{std::min(height, static_cast<int>(std::ceil(r.bounds.y + r.bounds.h)) - area.y())};

        for (int py{y0}; py < y1; ++py) {
            QRgb* const scan{reinterpret_cast<QRgb*>(cushionCache_.scanLine(py))};
            const double worldY{static_cast<double>(py + area.y()) + 0.5};
            for (int px{x0}; px < x1; ++px) {
                const double worldX{static_cast<double>(px + area.x()) + 0.5};
                const float shade{tfm::file::TreemapLayout::cushionShade(r.cushion, worldX, worldY)};
                const int cr{std::clamp(static_cast<int>(static_cast<float>(base.red()) * shade), 0, 255)};
                const int cg{std::clamp(static_cast<int>(static_cast<float>(base.green()) * shade), 0, 255)};
                const int cb{std::clamp(static_cast<int>(static_cast<float>(base.blue()) * shade), 0, 255)};
                scan[px] = qRgb(cr, cg, cb);
            }
        }
    }
    cacheDirty_ = false;
}

void StorageMapWidget::renderBackingCache(const QRect& area, qreal dpr) {
    if (area.width() <= 0 || area.height() <= 0) {
        backingCache_ = QPixmap{};
        backingLogicalSize_ = QSize{};
        cacheDirty_ = false;
        return;
    }

    const qreal safeDpr{(std::isfinite(dpr) && dpr >= 1.0) ? dpr : 1.0};
    const int physW{std::max(1, static_cast<int>(std::lround(static_cast<double>(area.width()) * safeDpr)))};
    const int physH{std::max(1, static_cast<int>(std::lround(static_cast<double>(area.height()) * safeDpr)))};
    backingCache_ = QPixmap{physW, physH};
    backingCache_.setDevicePixelRatio(safeDpr);
    backingCache_.fill(QColor{26, 28, 32});
    backingLogicalSize_ = area.size();
    cacheDpr_ = safeDpr;

    QPainter painter{&backingCache_};
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(-area.x(), -area.y());

    const tfm::file::DiskUsageTree& tree{controller_.diskUsageTree()};
    if (algo_ == tfm::file::LayoutAlgorithm::Sunburst) {
        const double cx{area.x() + (area.width() * 0.5)};
        const double cy{area.y() + (area.height() * 0.5)};
        const double maxR{std::min(area.width(), area.height()) * 0.48};

        for (const tfm::file::LayoutArc& a : arcs_) {
            const double rIn{a.innerRadius * maxR};
            const double rOut{a.outerRadius * maxR};
            const QRectF outerBox{cx - rOut, cy - rOut, 2.0 * rOut, 2.0 * rOut};
            const QRectF innerBox{cx - rIn, cy - rIn, 2.0 * rIn, 2.0 * rIn};
            const double startRad{(a.startAngleDeg * kPi) / 180.0};

            QPainterPath path{};
            path.moveTo(cx + (rOut * std::cos(startRad)), cy - (rOut * std::sin(startRad)));
            path.arcTo(outerBox, a.startAngleDeg, a.sweepAngleDeg);
            path.arcTo(innerBox, a.startAngleDeg + a.sweepAngleDeg, -a.sweepAngleDeg);
            path.closeSubpath();

            painter.fillPath(path, colorForKind(a.kind));
            painter.setPen(QPen{QColor{24, 26, 30}, 1.0});
            painter.drawPath(path);
        }

        const tfm::file::DiskNode* const root{tree.nodeAt(controller_.diskUsageRoot())};
        if (root != nullptr) {
            painter.setPen(QColor{230, 234, 240});
            painter.drawText(area, Qt::AlignCenter,
                             QString::fromStdString(tfm::file::formatFileSize(root->totalBytes)));
        }
    } else {
        if (cushionMode_ == tfm::file::CushionMode::Enabled) {
            renderCushionCache(area.width(), area.height());
            painter.drawImage(area.topLeft(), cushionCache_);
        } else {
            for (const tfm::file::LayoutRect& r : rects_) {
                const QRectF qRect{r.bounds.x, r.bounds.y, r.bounds.w, r.bounds.h};
                painter.fillRect(qRect, colorForKind(r.kind));
                painter.setPen(QPen{QColor{24, 26, 30}, 1.0});
                painter.drawRect(qRect);
            }
        }
        // Bake cell labels once into backing pixmap so hover repaints avoid text layout.
        for (const tfm::file::LayoutRect& r : rects_) {
            if (!r.isDirectory && r.bounds.w >= 64.0 && r.bounds.h >= 20.0) {
                const tfm::file::DiskNode* const nd{tree.nodeAt(r.nodeIdx)};
                if (nd != nullptr) {
                    const QRectF qRect{r.bounds.x, r.bounds.y, r.bounds.w, r.bounds.h};
                    painter.setPen(QColor{250, 250, 250});
                    painter.drawText(qRect.adjusted(3.0, 2.0, -3.0, -2.0),
                                     Qt::AlignLeft | Qt::AlignTop,
                                     QString::fromUtf8(nd->name.c_str()));
                }
            }
        }
    }

    cacheDirty_ = false;
    ++cacheRenderCount_;
}

void StorageMapWidget::paintHoverOverlay(QPainter& painter, const QRect& area) {
    if (hoveredNode_ == tfm::file::kInvalidDiskNode) {
        return;
    }
    if (algo_ == tfm::file::LayoutAlgorithm::Sunburst) {
        const double cx{area.x() + (area.width() * 0.5)};
        const double cy{area.y() + (area.height() * 0.5)};
        const double maxR{std::min(area.width(), area.height()) * 0.48};
        for (const tfm::file::LayoutArc& a : arcs_) {
            if (a.nodeIdx != hoveredNode_) {
                continue;
            }
            const double rIn{a.innerRadius * maxR};
            const double rOut{a.outerRadius * maxR};
            const QRectF outerBox{cx - rOut, cy - rOut, 2.0 * rOut, 2.0 * rOut};
            const QRectF innerBox{cx - rIn, cy - rIn, 2.0 * rIn, 2.0 * rIn};
            const double startRad{(a.startAngleDeg * kPi) / 180.0};

            QPainterPath path{};
            path.moveTo(cx + (rOut * std::cos(startRad)), cy - (rOut * std::sin(startRad)));
            path.arcTo(outerBox, a.startAngleDeg, a.sweepAngleDeg);
            path.arcTo(innerBox, a.startAngleDeg + a.sweepAngleDeg, -a.sweepAngleDeg);
            path.closeSubpath();

            painter.fillPath(path, colorForKind(a.kind).lighter(130));
            painter.setPen(QPen{QColor{255, 255, 255}, 1.5});
            painter.drawPath(path);
            return;
        }
        return;
    }
    for (const tfm::file::LayoutRect& r : rects_) {
        if (r.nodeIdx == hoveredNode_) {
            const QRectF qRect{r.bounds.x, r.bounds.y, r.bounds.w, r.bounds.h};
            painter.setPen(QPen{QColor{255, 255, 255}, 2.0});
            painter.drawRect(qRect);
            return;
        }
    }
}

void StorageMapWidget::paintEvent(QPaintEvent*) {
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRect area{canvasRect()};
    painter.fillRect(area, QColor{26, 28, 32});

    const tfm::file::DiskUsageTree& tree{controller_.diskUsageTree()};
    if (tree.empty()) {
        backingCache_ = QPixmap{};
        backingLogicalSize_ = QSize{};
        painter.setPen(QColor{180, 185, 195});
        painter.drawText(area, Qt::AlignCenter,
                         QStringLiteral("Scan a directory to visualize disk usage"));
        return;
    }

    const qreal rawDpr{devicePixelRatioF()};
    const qreal dpr{(std::isfinite(rawDpr) && rawDpr >= 1.0) ? rawDpr : 1.0};
    const bool sizeChanged{backingLogicalSize_ != area.size()};
    const bool dprChanged{std::abs(cacheDpr_ - dpr) > 1e-3};
    if (cacheDirty_ || backingCache_.isNull() || sizeChanged || dprChanged) {
        renderBackingCache(area, dpr);
    }
    if (!backingCache_.isNull()) {
        painter.drawPixmap(area.topLeft(), backingCache_);
    }
    paintHoverOverlay(painter, area);
}

void StorageMapWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if ((event != nullptr) && (event->size() != lastWidgetSize_)) {
        lastWidgetSize_ = event->size();
        rebuildLayout();
    }
}

std::uint32_t StorageMapWidget::hitTestPoint(const QPointF& pos) const noexcept {
    if (algo_ == tfm::file::LayoutAlgorithm::Sunburst) {
        const QRect area{canvasRect()};
        const double cx{area.x() + (area.width() * 0.5)};
        const double cy{area.y() + (area.height() * 0.5)};
        const double maxR{std::min(area.width(), area.height()) * 0.48};
        if (maxR <= 1e-6) {
            return tfm::file::kInvalidDiskNode;
        }
        const double dx{pos.x() - cx};
        const double dy{cy - pos.y()};
        const double normR{std::sqrt((dx * dx) + (dy * dy)) / maxR};
        double deg{(std::atan2(dy, dx) * 180.0) / kPi};
        if (deg < 0.0) {
            deg += 360.0;
        }
        return tfm::file::TreemapLayout::hitTestArc(arcs_.data(), arcs_.size(), normR, deg);
    }
    return tfm::file::TreemapLayout::hitTestRect(rects_.data(), rects_.size(), pos.x(), pos.y());
}

void StorageMapWidget::mouseMoveEvent(QMouseEvent* event) {
    const std::uint32_t hit{hitTestPoint(event->position())};
    if (hit != hoveredNode_) {
        hoveredNode_ = hit;
        update();
        const tfm::file::DiskNode* const nd{controller_.diskUsageTree().nodeAt(hit)};
        const tfm::file::DiskNode* const root{
            controller_.diskUsageTree().nodeAt(controller_.diskUsageRoot())};
        if (nd != nullptr && root != nullptr) {
            const double pct{(root->totalBytes > 0U)
                                 ? (static_cast<double>(nd->totalBytes) * 100.0) /
                                       static_cast<double>(root->totalBytes)
                                 : 0.0};
            const QString tip{
                QStringLiteral("%1\n%2 (%3%) | %4 file(s)")
                    .arg(QString::fromUtf8(nd->fullPath.empty() ? nd->name.c_str()
                                                                : nd->fullPath.c_str()))
                    .arg(QString::fromStdString(tfm::file::formatFileSize(nd->totalBytes)))
                    .arg(pct, 0, 'f', 1)
                    .arg(nd->fileCount)};
            QToolTip::showText(event->globalPosition().toPoint(), tip, this);
        } else {
            QToolTip::hideText();
        }
    }
}

void StorageMapWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        controller_.zoomDiskUsageUp();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const std::uint32_t hit{hitTestPoint(event->position())};
        const tfm::file::DiskNode* const nd{controller_.diskUsageTree().nodeAt(hit)};
        if (nd != nullptr) {
            if (nd->isDirectory) {
                controller_.zoomDiskUsage(hit);
            } else if (nd->parentIdx != tfm::file::kInvalidDiskNode &&
                       nd->parentIdx != controller_.diskUsageRoot()) {
                controller_.zoomDiskUsage(nd->parentIdx);
            }
        }
    }
}

} // namespace tfm::gui
