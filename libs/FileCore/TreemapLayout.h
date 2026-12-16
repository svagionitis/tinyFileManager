/// @file TreemapLayout.h
/// @brief Zero-Qt Squarified/Slice/Strip/Icicle Treemap, Sunburst, and Cushion shading engine.
#pragma once

#include <cstddef>
#include <cstdint>

#include <string_view>
#include <vector>

#include "DiskUsageTree.h"
#include "FileValueObjects.h"

namespace tfm::file {

/// @enum LayoutAlgorithm
/// @brief Selectable hierarchical disk-usage visualization algorithm.
enum class LayoutAlgorithm : std::uint8_t {
    Squarified = 0U, ///< Bruls/Huizing/van Wijk squarified treemap (low aspect ratios).
    SliceAndDice,    ///< Classic Shneiderman 1991 alternating slice-and-dice treemap.
    Strip,           ///< Bederson/Shneiderman 2002 ordered strip treemap.
    Icicle,          ///< Horizontal depth-band partition (icicle plot).
    Sunburst,        ///< Concentric radial ring chart (Baobab/Filelight style).
    PivotBySplitSize ///< Shneiderman/Wattenberg 2001 ordered area-balanced pivot treemap.
};

/// @enum CushionMode
/// @brief Controls van Wijk quadratic cushion shading vs flat cell fills.
enum class CushionMode : std::uint8_t {
    Enabled = 0U, ///< 3D cushion ridge shading per hierarchy depth.
    Flat          ///< Flat colored cells with borders.
};

/// @enum MetricScope
/// @brief Selects which LayoutRect entries are included in aspect-ratio quality metrics.
enum class MetricScope : std::uint8_t {
    LeavesOnly = 0U, ///< Evaluate non-directory leaf rectangles only (HCIL default).
    AllRects         ///< Evaluate both directory containers and leaf rectangles.
};

/// @struct RectF
/// @brief Axis-aligned 2D rectangle in double-precision pixel coordinates.
struct RectF final {
    double x{0.0};
    double y{0.0};
    double w{0.0};
    double h{0.0};
};

/// @struct CushionRidge
/// @brief Van Wijk quadratic ridge coefficients z(x,y) = aX*x^2 + bX*x + aY*y^2 + bY*y.
struct CushionRidge final {
    double aX{0.0};
    double bX{0.0};
    double aY{0.0};
    double bY{0.0};
};

/// @struct LayoutRect
/// @brief Single positioned rectangle emitted by TreemapLayout::computeRects().
struct LayoutRect final {
    std::uint32_t nodeIdx{kInvalidDiskNode};
    RectF bounds{};
    CushionRidge cushion{};
    std::uint16_t depth{0U};
    MediaFileKind kind{MediaFileKind::Other};
    bool isDirectory{false};
};

/// @struct LayoutArc
/// @brief Single polar ring wedge emitted by TreemapLayout::computeSunburst().
struct LayoutArc final {
    std::uint32_t nodeIdx{kInvalidDiskNode};
    double innerRadius{0.0};   ///< Normalized inner radius in [0.0, 1.0].
    double outerRadius{0.0};   ///< Normalized outer radius in [0.0, 1.0].
    double startAngleDeg{0.0}; ///< Start angle in [0.0, 360.0).
    double sweepAngleDeg{0.0}; ///< Angular span in (0.0, 360.0].
    std::uint16_t depth{0U};
    MediaFileKind kind{MediaFileKind::Other};
    bool isDirectory{false};
};

/// @struct WeightedRect
/// @brief Positioned rectangle produced by TreemapLayout::squarifyWeights().
struct WeightedRect final {
    std::size_t inputIndex{0U}; ///< Zero-based index in the caller's weights array.
    RectF bounds{};             ///< Positioned 2D rectangle in viewport coordinates.
};

/// @struct LayoutOptions
/// @brief Bounded configuration parameters for TreemapLayout computations.
struct LayoutOptions final {
    static constexpr std::uint16_t kMinDepth{1U};
    static constexpr std::uint16_t kMaxDepth{16U};

    LayoutAlgorithm algorithm{LayoutAlgorithm::Squarified};
    std::uint16_t maxVisibleDepth{6U};
    double minPixelArea{4.0};
    double paddingPx{1.0};
    double cushionHeight{0.5};
    double cushionScale{0.75};
    double sunburstInnerRatio{0.18};
    double minArcSweepDeg{0.5};
};

/// @class TreemapLayout
/// @brief Pure C++17 iterative layout engine for rectangular and radial disk-usage maps.
class TreemapLayout final {
public:
    /// @brief Compute positioned rectangles for Squarified, SliceAndDice, Strip, or Icicle.
    /// @param[in] tree Populated DiskUsageTree.
    /// @param[in] rootIdx Subtree root node index (0 for full tree).
    /// @param[in] viewport Target 2D viewport bounds (w > 0, h > 0).
    /// @param[in] opts Layout algorithm, depth limit, padding, and cushion parameters.
    /// @param[out] outRects Cleared and populated with positioned LayoutRect entries.
    static void computeRects(const DiskUsageTree& tree,
                             std::uint32_t rootIdx,
                             const RectF& viewport,
                             const LayoutOptions& opts,
                             std::vector<LayoutRect>& outRects);

    /// @brief Compute concentric polar arcs for a Sunburst radial ring chart.
    /// @param[in] tree Populated DiskUsageTree.
    /// @param[in] rootIdx Subtree root node index (0 for full tree).
    /// @param[in] opts Depth limit, inner hub ratio, and minimum arc sweep.
    /// @param[out] outArcs Cleared and populated with positioned LayoutArc entries.
    static void computeSunburst(const DiskUsageTree& tree,
                                std::uint32_t rootIdx,
                                const LayoutOptions& opts,
                                std::vector<LayoutArc>& outArcs);

    /// @brief Subdivide a viewport into squarified rectangles for arbitrary weights.
    /// @details Explicitly enforces descending area order via an O(n) check and stable_sort
    ///          so callers need not pre-sort weights. Non-finite and non-positive weights are skipped.
    /// @param[in] weights Pointer to input weight array.
    /// @param[in] count Number of entries in weights.
    /// @param[in] viewport Target 2D viewport bounds (w > 0, h > 0).
    /// @param[out] outRects Cleared and populated with positioned WeightedRect entries.
    static void squarifyWeights(const double* weights,
                                std::size_t count,
                                const RectF& viewport,
                                std::vector<WeightedRect>& outRects);

    /// @brief Find the deepest rectangle containing point (px, py).
    /// @param[in] rects Pointer to LayoutRect array.
    /// @param[in] count Number of elements in rects.
    /// @param[in] px X coordinate in viewport space.
    /// @param[in] py Y coordinate in viewport space.
    /// @return Matching DiskNode arena index, or kInvalidDiskNode if none.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint32_t hitTestRect(const LayoutRect* rects,
                                                   std::size_t count,
                                                   double px,
                                                   double py) noexcept;

    /// @brief Find the polar arc containing normalized point (normRadius, angleDeg).
    /// @param[in] arcs Pointer to LayoutArc array.
    /// @param[in] count Number of elements in arcs.
    /// @param[in] normRadius Distance from center normalized to [0.0, 1.0].
    /// @param[in] angleDeg Angle in degrees [0.0, 360.0).
    /// @return Matching DiskNode arena index, or kInvalidDiskNode if none.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::uint32_t hitTestArc(const LayoutArc* arcs,
                                                  std::size_t count,
                                                  double normRadius,
                                                  double angleDeg) noexcept;

    /// @brief Evaluate van Wijk directional lighting intensity at pixel (px, py).
    /// @param[in] ridge Accumulated CushionRidge surface coefficients.
    /// @param[in] px Pixel X coordinate.
    /// @param[in] py Pixel Y coordinate.
    /// @return Shading multiplier in [0.15f, 1.0f].
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static float cushionShade(const CushionRidge& ridge,
                                            double px,
                                            double py) noexcept;

    /// @brief Compute mean aspect ratio max(w/h, h/w) across valid LayoutRect entries.
    /// @param[in] rects Pointer to LayoutRect array.
    /// @param[in] count Number of elements in rects.
    /// @param[in] scope Include non-directory leaves only or all rectangles.
    /// @return Mean aspect ratio (>= 1.0), or 0.0 when no valid rectangles match.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static double meanAspectRatio(const LayoutRect* rects,
                                                std::size_t count,
                                                MetricScope scope = MetricScope::LeavesOnly) noexcept;

    /// @brief Compute maximum (worst-case) aspect ratio max(w/h, h/w) across valid LayoutRect entries.
    /// @param[in] rects Pointer to LayoutRect array.
    /// @param[in] count Number of elements in rects.
    /// @param[in] scope Include non-directory leaves only or all rectangles.
    /// @return Maximum aspect ratio (>= 1.0), or 0.0 when no valid rectangles match.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static double maxAspectRatio(const LayoutRect* rects,
                                               std::size_t count,
                                               MetricScope scope = MetricScope::LeavesOnly) noexcept;

    /// @brief Convert LayoutAlgorithm enum to its canonical CLI/config ASCII slug.
    /// @param[in] algo Algorithm enumerator.
    /// @return Static ASCII view ("squarified", "slice", "strip", "pivot", "icicle", "sunburst").
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static std::string_view algoName(LayoutAlgorithm algo) noexcept;

    /// @brief Parse an ASCII algorithm slug case-insensitively.
    /// @param[in] text Input slug.
    /// @param[out] outAlgo Populated on success.
    /// @return True if text matched a known LayoutAlgorithm; false otherwise.
    /// @note Exception Safety: noexcept; performs zero dynamic heap allocations.
    [[nodiscard]] static bool parseAlgo(std::string_view text, LayoutAlgorithm& outAlgo) noexcept;
};

} // namespace tfm::file
