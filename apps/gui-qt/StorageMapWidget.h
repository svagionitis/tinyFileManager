/// @file StorageMapWidget.h
/// @brief Tier 3 Qt6 interactive Treemap (Cushion/Flat), Sunburst, and Icicle storage map widget.
#pragma once

#include <cstdint>

#include <vector>

#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QSize>
#include <QSpinBox>
#include <QWidget>

#include "FileManagerController.h"
#include "TreemapLayout.h"

namespace tfm::gui {

/// @class StorageMapWidget
/// @brief Interactive disk-usage visualizer communicating strictly with FileManagerController.
class StorageMapWidget final : public QWidget {
    Q_OBJECT

public:
    /// @brief Construct a StorageMapWidget bound to a Tier 2 FileManagerController.
    /// @param[in] controller Non-owning reference to Tier 2 controller.
    /// @param[in] parent Optional Qt parent widget.
    explicit StorageMapWidget(tfm::qt::FileManagerController& controller,
                              QWidget* parent = nullptr);

    /// @brief Select active hierarchical visualization algorithm.
    /// @param[in] algo Squarified, SliceAndDice, Strip, Icicle, or Sunburst.
    void setAlgorithm(tfm::file::LayoutAlgorithm algo);

    /// @brief Toggle van Wijk cushion shading vs flat cell fills.
    /// @param[in] mode CushionMode::Enabled or CushionMode::Flat.
    void setCushionMode(tfm::file::CushionMode mode);

    /// @brief Set maximum visible nesting depth [1..16].
    /// @param[in] depth Maximum rendered hierarchy levels.
    void setMaxDepth(std::uint16_t depth);

    /// @brief Return currently active LayoutAlgorithm.
    [[nodiscard]] tfm::file::LayoutAlgorithm algorithm() const noexcept { return algo_; }

    /// @brief Return count of full backing-pixmap renders since construction.
    [[nodiscard]] std::uint64_t cacheRenderCount() const noexcept { return cacheRenderCount_; }

    /// @brief Return logical size of the current backing pixmap cache.
    [[nodiscard]] QSize backingCacheSize() const noexcept { return backingLogicalSize_; }

    /// @brief Recompute layout geometry and invalidate cached rendering buffer.
    void rebuildLayout();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void updateBreadcrumbs();
    void renderCushionCache(int width, int height);
    void renderBackingCache(const QRect& area, qreal dpr);
    void paintHoverOverlay(QPainter& painter, const QRect& area);
    [[nodiscard]] QRect canvasRect() const noexcept;
    [[nodiscard]] std::uint32_t hitTestPoint(const QPointF& pos) const noexcept;

    tfm::qt::FileManagerController& controller_;
    tfm::file::LayoutAlgorithm algo_{tfm::file::LayoutAlgorithm::Squarified};
    tfm::file::CushionMode cushionMode_{tfm::file::CushionMode::Enabled};
    std::uint16_t maxDepth_{5U};
    std::uint32_t hoveredNode_{tfm::file::kInvalidDiskNode};

    QWidget* toolbarWidget_{nullptr};
    QComboBox* algoCombo_{nullptr};
    QComboBox* cushionCombo_{nullptr};
    QSpinBox* depthSpin_{nullptr};
    QLabel* crumbLabel_{nullptr};

    std::vector<tfm::file::LayoutRect> rects_{};
    std::vector<tfm::file::LayoutArc> arcs_{};
    QImage cushionCache_{};
    QPixmap backingCache_{};
    QSize backingLogicalSize_{};
    QSize lastWidgetSize_{};
    qreal cacheDpr_{1.0};
    std::uint64_t cacheRenderCount_{0U};
    bool cacheDirty_{true};
};

} // namespace tfm::gui
