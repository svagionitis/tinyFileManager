/// @file TreemapLayout.cpp
/// @brief Implementation of iterative Squarified/Slice/Strip/Icicle/Sunburst layouts and cushion math.
#include "TreemapLayout.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"
#include "DiskUsageTree.h"

namespace tfm::file {

namespace {

[[nodiscard]] std::uint16_t clampDepth(std::uint16_t depth) noexcept {
    if (depth < LayoutOptions::kMinDepth) {
        return LayoutOptions::kMinDepth;
    }
    if (depth > LayoutOptions::kMaxDepth) {
        return LayoutOptions::kMaxDepth;
    }
    return depth;
}

[[nodiscard]] bool isValidViewport(const RectF& vp) noexcept {
    return std::isfinite(vp.x) && std::isfinite(vp.y) && std::isfinite(vp.w) &&
           std::isfinite(vp.h) && vp.w > 0.0 && vp.h > 0.0;
}

void addRidgeAxis(double x0, double x1, double h, double& a, double& b) noexcept {
    const double span{x1 - x0};
    if (span <= 1e-6 || h <= 0.0) {
        return;
    }
    const double invSpan{1.0 / span};
    a += -4.0 * h * invSpan * invSpan;
    b += 4.0 * h * (x0 + x1) * invSpan * invSpan;
}

[[nodiscard]] CushionRidge accumulateCushion(const CushionRidge& parent,
                                             const RectF& rect,
                                             double height) noexcept {
    CushionRidge next{parent};
    addRidgeAxis(rect.x, rect.x + rect.w, height, next.aX, next.bX);
    addRidgeAxis(rect.y, rect.y + rect.h, height, next.aY, next.bY);
    return next;
}

[[nodiscard]] RectF insetRect(const RectF& r, double pad) noexcept {
    if (pad <= 0.0) {
        return r;
    }
    const double maxPadX{r.w * 0.25};
    const double maxPadY{r.h * 0.25};
    const double px{std::min(pad, maxPadX)};
    const double py{std::min(pad, maxPadY)};
    return RectF{r.x + px, r.y + py, r.w - (2.0 * px), r.h - (2.0 * py)};
}

struct WeightedItem final {
    std::uint32_t nodeIdx{kInvalidDiskNode};
    double area{0.0};
};

[[nodiscard]] double worstAspect(const std::vector<WeightedItem>& row, double side) noexcept {
    if (row.empty() || side <= 1e-9) {
        return 1e30;
    }
    double sum{0.0};
    double minA{row[0U].area};
    double maxA{row[0U].area};
    for (const WeightedItem& it : row) {
        sum += it.area;
        minA = std::min(minA, it.area);
        maxA = std::max(maxA, it.area);
    }
    if (sum <= 1e-12 || minA <= 1e-12) {
        return 1e30;
    }
    const double s2{side * side};
    const double sum2{sum * sum};
    const double r1{(s2 * maxA) / sum2};
    const double r2{sum2 / (s2 * minA)};
    return std::max(r1, r2);
}

[[nodiscard]] double avgAspect(const std::vector<WeightedItem>& row, double side) noexcept {
    if (row.empty() || side <= 1e-9) {
        return 1e30;
    }
    double sum{0.0};
    for (const WeightedItem& it : row) {
        sum += it.area;
    }
    if (sum <= 1e-12) {
        return 1e30;
    }
    const double thickness{sum / side};
    if (thickness <= 1e-9) {
        return 1e30;
    }
    double totalAspect{0.0};
    for (const WeightedItem& it : row) {
        const double len{it.area / thickness};
        if (len <= 1e-9) {
            return 1e30;
        }
        totalAspect += std::max(len / thickness, thickness / len);
    }
    return totalAspect / static_cast<double>(row.size());
}

void layoutRowRects(const std::vector<WeightedItem>& row,
                    RectF& rem,
                    bool horizontalStrip,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    double sum{0.0};
    for (const WeightedItem& it : row) {
        sum += it.area;
    }
    if (sum <= 1e-12) {
        return;
    }

    if (horizontalStrip) {
        // Lay items left-to-right across rem.w, consuming height = sum / rem.w.
        const double stripH{std::min(rem.h, sum / rem.w)};
        double cursorX{rem.x};
        for (std::size_t i{0U}; i < row.size(); ++i) {
            const double w{(i + 1U == row.size())
                               ? std::max(0.0, (rem.x + rem.w) - cursorX)
                               : (row[i].area / std::max(stripH, 1e-9))};
            outPlaced.emplace_back(row[i].nodeIdx, RectF{cursorX, rem.y, w, stripH});
            cursorX += w;
        }
        rem.y += stripH;
        rem.h = std::max(0.0, rem.h - stripH);
    } else {
        // Lay items top-to-bottom along rem.h, consuming width = sum / rem.h.
        const double stripW{std::min(rem.w, sum / rem.h)};
        double cursorY{rem.y};
        for (std::size_t i{0U}; i < row.size(); ++i) {
            const double h{(i + 1U == row.size())
                               ? std::max(0.0, (rem.y + rem.h) - cursorY)
                               : (row[i].area / std::max(stripW, 1e-9))};
            outPlaced.emplace_back(row[i].nodeIdx, RectF{rem.x, cursorY, stripW, h});
            cursorY += h;
        }
        rem.x += stripW;
        rem.w = std::max(0.0, rem.w - stripW);
    }
}

void subdivideSquarified(const std::vector<WeightedItem>& items,
                         RectF rem,
                         std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    std::vector<WeightedItem> row{};
    for (const WeightedItem& item : items) {
        if (rem.w <= 1e-9 || rem.h <= 1e-9) {
            break;
        }
        const bool horiz{rem.h >= rem.w};
        const double side{horiz ? rem.w : rem.h};
        if (row.empty()) {
            row.push_back(item);
            continue;
        }
        const double curWorst{worstAspect(row, side)};
        row.push_back(item);
        const double nextWorst{worstAspect(row, side)};
        if (nextWorst <= curWorst) {
            continue;
        }
        row.pop_back();
        layoutRowRects(row, rem, horiz, outPlaced);
        row.clear();
        row.push_back(item);
    }
    if (!row.empty() && rem.w > 1e-9 && rem.h > 1e-9) {
        const bool horiz{rem.h >= rem.w};
        layoutRowRects(row, rem, horiz, outPlaced);
    }
}

void subdivideStrip(const std::vector<WeightedItem>& items,
                    RectF rem,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    std::vector<WeightedItem> row{};
    for (const WeightedItem& item : items) {
        if (rem.w <= 1e-9 || rem.h <= 1e-9) {
            break;
        }
        if (row.empty()) {
            row.push_back(item);
            continue;
        }
        const double curAvg{avgAspect(row, rem.w)};
        row.push_back(item);
        const double nextAvg{avgAspect(row, rem.w)};
        if (nextAvg <= curAvg) {
            continue;
        }
        row.pop_back();
        layoutRowRects(row, rem, true, outPlaced);
        row.clear();
        row.push_back(item);
    }
    if (!row.empty() && rem.w > 1e-9 && rem.h > 1e-9) {
        layoutRowRects(row, rem, true, outPlaced);
    }
}

void subdivideSlice(const std::vector<WeightedItem>& items,
                    const RectF& rect,
                    bool horizontal,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    RectF rem{rect};
    layoutRowRects(items, rem, horizontal, outPlaced);
}

} // namespace

void TreemapLayout::computeRects(const DiskUsageTree& tree,
                                 std::uint32_t rootIdx,
                                 const RectF& viewport,
                                 const LayoutOptions& opts,
                                 std::vector<LayoutRect>& outRects) {
    outRects.clear();
    const DiskNode* const root{tree.nodeAt(rootIdx)};
    if (root == nullptr || root->totalBytes == 0U || !isValidViewport(viewport)) {
        return;
    }

    const std::uint16_t maxDepth{clampDepth(opts.maxVisibleDepth)};
    const double minArea{std::max(0.0, opts.minPixelArea)};
    const double h0{std::clamp(opts.cushionHeight, 0.0, 1.0)};
    const double fDecay{std::clamp(opts.cushionScale, 0.2, 0.95)};

    if (opts.algorithm == LayoutAlgorithm::Icicle) {
        const double bandH{viewport.h / static_cast<double>(maxDepth + 1U)};
        struct IcicleFrame final {
            std::uint32_t nodeIdx{kInvalidDiskNode};
            double x{0.0};
            double w{0.0};
            std::uint16_t relDepth{0U};
        };
        std::vector<IcicleFrame> stack{};
        stack.push_back(IcicleFrame{rootIdx, viewport.x, viewport.w, 0U});

        while (!stack.empty()) {
            const IcicleFrame cur{stack.back()};
            stack.pop_back();
            const DiskNode* const node{tree.nodeAt(cur.nodeIdx)};
            if (node == nullptr || node->totalBytes == 0U) {
                continue;
            }
            const RectF r{cur.x, viewport.y + (static_cast<double>(cur.relDepth) * bandH), cur.w, bandH};
            if ((r.w * r.h) < minArea) {
                continue;
            }
            LayoutRect lr{};
            lr.nodeIdx = cur.nodeIdx;
            lr.bounds = r;
            lr.cushion = accumulateCushion(CushionRidge{}, r, h0);
            lr.depth = cur.relDepth;
            lr.kind = node->kind;
            lr.isDirectory = node->isDirectory;
            outRects.push_back(lr);

            if (!node->isDirectory || cur.relDepth >= maxDepth) {
                continue;
            }
            const std::vector<std::uint32_t> children{tree.childrenOf(cur.nodeIdx)};
            double cursorX{cur.x};
            std::vector<IcicleFrame> nextFrames{};
            nextFrames.reserve(children.size());
            for (std::uint32_t chIdx : children) {
                const DiskNode* const ch{tree.nodeAt(chIdx)};
                if (ch == nullptr || ch->totalBytes == 0U) {
                    continue;
                }
                const double frac{
                    static_cast<double>(ch->totalBytes) / static_cast<double>(node->totalBytes)};
                const double chW{cur.w * frac};
                nextFrames.push_back(IcicleFrame{
                    chIdx, cursorX, chW, static_cast<std::uint16_t>(cur.relDepth + 1U)});
                cursorX += chW;
            }
            for (auto it{nextFrames.rbegin()}; it != nextFrames.rend(); ++it) {
                stack.push_back(*it);
            }
        }
        return;
    }

    // Iterative work stack for Squarified, SliceAndDice, and Strip treemaps.
    struct WorkItem final {
        std::uint32_t nodeIdx{kInvalidDiskNode};
        RectF rect{};
        CushionRidge ridge{};
        double ridgeH{0.5};
        std::uint16_t relDepth{0U};
    };

    std::vector<WorkItem> stack{};
    stack.push_back(WorkItem{rootIdx, viewport, CushionRidge{}, h0, 0U});

    while (!stack.empty()) {
        const WorkItem cur{stack.back()};
        stack.pop_back();
        const DiskNode* const node{tree.nodeAt(cur.nodeIdx)};
        if (node == nullptr || node->totalBytes == 0U) {
            continue;
        }
        if ((cur.rect.w * cur.rect.h) < minArea) {
            continue;
        }

        const CushionRidge curRidge{accumulateCushion(cur.ridge, cur.rect, cur.ridgeH)};
        LayoutRect emitted{};
        emitted.nodeIdx = cur.nodeIdx;
        emitted.bounds = cur.rect;
        emitted.cushion = curRidge;
        emitted.depth = cur.relDepth;
        emitted.kind = node->kind;
        emitted.isDirectory = node->isDirectory;
        outRects.push_back(emitted);

        if (!node->isDirectory || cur.relDepth >= maxDepth) {
            continue;
        }

        const RectF inner{(cur.relDepth == 0U) ? cur.rect : insetRect(cur.rect, opts.paddingPx)};
        const double innerArea{inner.w * inner.h};
        if (innerArea <= 1e-9) {
            continue;
        }

        std::vector<std::uint32_t> children{tree.childrenOf(cur.nodeIdx)};
        if (opts.algorithm == LayoutAlgorithm::SliceAndDice ||
            opts.algorithm == LayoutAlgorithm::Strip) {
            // Order-preserving HCIL algorithms sort siblings alphabetically by name.
            std::sort(children.begin(), children.end(), [&tree](std::uint32_t a, std::uint32_t b) {
                const DiskNode* const na{tree.nodeAt(a)};
                const DiskNode* const nb{tree.nodeAt(b)};
                return (na != nullptr && nb != nullptr) ? (na->name < nb->name) : (a < b);
            });
        }

        std::uint64_t childBytesSum{0U};
        for (std::uint32_t chIdx : children) {
            const DiskNode* const ch{tree.nodeAt(chIdx)};
            if (ch != nullptr) {
                childBytesSum += ch->totalBytes;
            }
        }
        if (childBytesSum == 0U) {
            continue;
        }

        std::vector<WeightedItem> weighted{};
        weighted.reserve(children.size());
        for (std::uint32_t chIdx : children) {
            const DiskNode* const ch{tree.nodeAt(chIdx)};
            if (ch == nullptr || ch->totalBytes == 0U) {
                continue;
            }
            const double frac{
                static_cast<double>(ch->totalBytes) / static_cast<double>(childBytesSum)};
            weighted.push_back(WeightedItem{chIdx, frac * innerArea});
        }

        std::vector<std::pair<std::uint32_t, RectF>> placed{};
        placed.reserve(weighted.size());
        if (opts.algorithm == LayoutAlgorithm::SliceAndDice) {
            subdivideSlice(weighted, inner, (cur.relDepth % 2U) == 0U, placed);
        } else if (opts.algorithm == LayoutAlgorithm::Strip) {
            subdivideStrip(weighted, inner, placed);
        } else {
            subdivideSquarified(weighted, inner, placed);
        }

        const double nextH{cur.ridgeH * fDecay};
        const std::uint16_t nextDepth{static_cast<std::uint16_t>(cur.relDepth + 1U)};
        for (auto it{placed.rbegin()}; it != placed.rend(); ++it) {
            stack.push_back(WorkItem{it->first, it->second, curRidge, nextH, nextDepth});
        }
    }
}

void TreemapLayout::computeSunburst(const DiskUsageTree& tree,
                                    std::uint32_t rootIdx,
                                    const LayoutOptions& opts,
                                    std::vector<LayoutArc>& outArcs) {
    outArcs.clear();
    const DiskNode* const root{tree.nodeAt(rootIdx)};
    if (root == nullptr || root->totalBytes == 0U) {
        return;
    }

    const std::uint16_t maxDepth{clampDepth(opts.maxVisibleDepth)};
    const double innerHub{std::clamp(opts.sunburstInnerRatio, 0.05, 0.50)};
    const double ringWidth{(1.0 - innerHub) / static_cast<double>(maxDepth)};
    const double minSweep{std::max(0.0, opts.minArcSweepDeg)};

    struct ArcFrame final {
        std::uint32_t nodeIdx{kInvalidDiskNode};
        double startDeg{0.0};
        double sweepDeg{360.0};
        std::uint16_t relDepth{0U};
    };

    std::vector<ArcFrame> stack{};
    stack.push_back(ArcFrame{rootIdx, 0.0, 360.0, 0U});

    while (!stack.empty()) {
        const ArcFrame cur{stack.back()};
        stack.pop_back();
        const DiskNode* const node{tree.nodeAt(cur.nodeIdx)};
        if (node == nullptr || node->totalBytes == 0U) {
            continue;
        }
        if (cur.relDepth > 0U) {
            if (cur.sweepDeg < minSweep) {
                continue;
            }
            LayoutArc arc{};
            arc.nodeIdx = cur.nodeIdx;
            arc.innerRadius = innerHub + (static_cast<double>(cur.relDepth - 1U) * ringWidth);
            arc.outerRadius = innerHub + (static_cast<double>(cur.relDepth) * ringWidth);
            arc.startAngleDeg = cur.startDeg;
            arc.sweepAngleDeg = cur.sweepDeg;
            arc.depth = cur.relDepth;
            arc.kind = node->kind;
            arc.isDirectory = node->isDirectory;
            outArcs.push_back(arc);
        }

        if (!node->isDirectory || cur.relDepth >= maxDepth) {
            continue;
        }
        const std::vector<std::uint32_t> children{tree.childrenOf(cur.nodeIdx)};
        std::uint64_t childBytesSum{0U};
        for (std::uint32_t chIdx : children) {
            const DiskNode* const ch{tree.nodeAt(chIdx)};
            if (ch != nullptr) {
                childBytesSum += ch->totalBytes;
            }
        }
        if (childBytesSum == 0U) {
            continue;
        }

        double cursorDeg{cur.startDeg};
        std::vector<ArcFrame> nextFrames{};
        nextFrames.reserve(children.size());
        for (std::uint32_t chIdx : children) {
            const DiskNode* const ch{tree.nodeAt(chIdx)};
            if (ch == nullptr || ch->totalBytes == 0U) {
                continue;
            }
            const double frac{
                static_cast<double>(ch->totalBytes) / static_cast<double>(childBytesSum)};
            const double sweep{cur.sweepDeg * frac};
            nextFrames.push_back(ArcFrame{
                chIdx, cursorDeg, sweep, static_cast<std::uint16_t>(cur.relDepth + 1U)});
            cursorDeg += sweep;
        }
        for (auto it{nextFrames.rbegin()}; it != nextFrames.rend(); ++it) {
            stack.push_back(*it);
        }
    }
}

std::uint32_t TreemapLayout::hitTestRect(const LayoutRect* rects,
                                         std::size_t count,
                                         double px,
                                         double py) noexcept {
    if (rects == nullptr || count == 0U || !std::isfinite(px) || !std::isfinite(py)) {
        return kInvalidDiskNode;
    }
    std::uint32_t bestNode{kInvalidDiskNode};
    std::uint16_t bestDepth{0U};
    bool found{false};
    for (std::size_t i{0U}; i < count; ++i) {
        const RectF& r{rects[i].bounds};
        if (px >= r.x && px <= (r.x + r.w) && py >= r.y && py <= (r.y + r.h)) {
            if (!found || rects[i].depth >= bestDepth) {
                bestNode = rects[i].nodeIdx;
                bestDepth = rects[i].depth;
                found = true;
            }
        }
    }
    return bestNode;
}

std::uint32_t TreemapLayout::hitTestArc(const LayoutArc* arcs,
                                        std::size_t count,
                                        double normRadius,
                                        double angleDeg) noexcept {
    if (arcs == nullptr || count == 0U || !std::isfinite(normRadius) || !std::isfinite(angleDeg) ||
        normRadius < 0.0 || normRadius > 1.0) {
        return kInvalidDiskNode;
    }
    double normAngle{std::fmod(angleDeg, 360.0)};
    if (normAngle < 0.0) {
        normAngle += 360.0;
    }
    for (std::size_t i{0U}; i < count; ++i) {
        const LayoutArc& a{arcs[i]};
        if (normRadius >= a.innerRadius && normRadius <= a.outerRadius &&
            normAngle >= a.startAngleDeg && normAngle <= (a.startAngleDeg + a.sweepAngleDeg)) {
            return a.nodeIdx;
        }
    }
    return kInvalidDiskNode;
}

float TreemapLayout::cushionShade(const CushionRidge& ridge, double px, double py) noexcept {
    if (!std::isfinite(px) || !std::isfinite(py)) {
        return 0.75F;
    }
    // Surface normal n = (-dz/dx, -dz/dy, 1.0); light direction l = (0.09759, -0.19518, 0.9759).
    const double nx{-((2.0 * ridge.aX * px) + ridge.bX)};
    const double ny{-((2.0 * ridge.aY * py) + ridge.bY)};
    const double nz{1.0};
    const double invLen{1.0 / std::sqrt((nx * nx) + (ny * ny) + (nz * nz))};
    const double dot{((nx * 0.09759) + (ny * -0.19518) + (nz * 0.9759)) * invLen};
    const double intensity{0.25 + (0.75 * std::max(0.0, dot))};
    if (intensity < 0.15) {
        return 0.15F;
    }
    if (intensity > 1.0) {
        return 1.0F;
    }
    return static_cast<float>(intensity);
}

std::string_view TreemapLayout::algoName(LayoutAlgorithm algo) noexcept {
    switch (algo) {
        case LayoutAlgorithm::Squarified:
            return "squarified";
        case LayoutAlgorithm::SliceAndDice:
            return "slice";
        case LayoutAlgorithm::Strip:
            return "strip";
        case LayoutAlgorithm::Icicle:
            return "icicle";
        case LayoutAlgorithm::Sunburst:
            return "sunburst";
    }
    return "squarified";
}

bool TreemapLayout::parseAlgo(std::string_view text, LayoutAlgorithm& outAlgo) noexcept {
    if (equalsIgnoreCase(text, "squarified")) {
        outAlgo = LayoutAlgorithm::Squarified;
        return true;
    }
    if (equalsIgnoreCase(text, "slice") || equalsIgnoreCase(text, "slice-and-dice")) {
        outAlgo = LayoutAlgorithm::SliceAndDice;
        return true;
    }
    if (equalsIgnoreCase(text, "strip")) {
        outAlgo = LayoutAlgorithm::Strip;
        return true;
    }
    if (equalsIgnoreCase(text, "icicle")) {
        outAlgo = LayoutAlgorithm::Icicle;
        return true;
    }
    if (equalsIgnoreCase(text, "sunburst")) {
        outAlgo = LayoutAlgorithm::Sunburst;
        return true;
    }
    return false;
}

} // namespace tfm::file
