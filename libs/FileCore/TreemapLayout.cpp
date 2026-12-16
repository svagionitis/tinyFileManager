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

[[nodiscard]] bool rectAspectRatio(const RectF& bounds, double& outAr) noexcept {
    if (!std::isfinite(bounds.w) || !std::isfinite(bounds.h) ||
        bounds.w <= 1e-12 || bounds.h <= 1e-12) {
        return false;
    }
    const double ar{std::max(bounds.w / bounds.h, bounds.h / bounds.w)};
    if (!std::isfinite(ar)) {
        return false;
    }
    outAr = ar;
    return true;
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

[[nodiscard]] double stripAspectSum(const WeightedItem* items,
                                    std::size_t start,
                                    std::size_t count,
                                    double side) noexcept {
    if (items == nullptr || count == 0U || side <= 1e-9) {
        return 1e30;
    }
    double sum{0.0};
    for (std::size_t i{0U}; i < count; ++i) {
        sum += items[start + i].area;
    }
    if (sum <= 1e-12) {
        return 1e30;
    }
    const double thickness{sum / side};
    if (thickness <= 1e-9) {
        return 1e30;
    }
    double totalAspect{0.0};
    for (std::size_t i{0U}; i < count; ++i) {
        const double len{items[start + i].area / thickness};
        if (len <= 1e-9) {
            return 1e30;
        }
        totalAspect += std::max(len / thickness, thickness / len);
    }
    return totalAspect;
}

[[nodiscard]] std::size_t greedyStripLen(const WeightedItem* items,
                                         std::size_t total,
                                         std::size_t start,
                                         double side) noexcept {
    if (items == nullptr || start >= total) {
        return 0U;
    }
    std::size_t len{1U};
    double bestAvg{stripAspectSum(items, start, 1U, side)};
    while ((start + len) < total) {
        const std::size_t candLen{len + 1U};
        const double candSum{stripAspectSum(items, start, candLen, side)};
        const double candAvg{candSum / static_cast<double>(candLen)};
        if (candAvg > bestAvg) {
            break;
        }
        len = candLen;
        bestAvg = candAvg;
    }
    return len;
}

[[nodiscard]] double evalTwoStrips(const WeightedItem* items,
                                   std::size_t total,
                                   std::size_t start,
                                   std::size_t len1,
                                   double side) noexcept {
    if (items == nullptr || len1 == 0U || (start + len1) > total) {
        return 1e30;
    }
    const double sum1{stripAspectSum(items, start, len1, side)};
    if (sum1 >= 1e29) {
        return 1e30;
    }
    const std::size_t nextStart{start + len1};
    if (nextStart >= total) {
        return sum1 / static_cast<double>(len1);
    }
    const std::size_t len2{greedyStripLen(items, total, nextStart, side)};
    if (len2 == 0U) {
        return sum1 / static_cast<double>(len1);
    }
    const double sum2{stripAspectSum(items, nextStart, len2, side)};
    if (sum2 >= 1e29) {
        return 1e30;
    }
    return (sum1 + sum2) / static_cast<double>(len1 + len2);
}

void layoutRowRange(const WeightedItem* items,
                    std::size_t start,
                    std::size_t count,
                    RectF& rem,
                    bool horizontalStrip,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    if (items == nullptr || count == 0U) {
        return;
    }
    double sum{0.0};
    for (std::size_t i{0U}; i < count; ++i) {
        sum += items[start + i].area;
    }
    if (sum <= 1e-12) {
        return;
    }

    if (horizontalStrip) {
        // Lay items left-to-right across rem.w, consuming height = sum / rem.w.
        const double stripH{std::min(rem.h, sum / rem.w)};
        double cursorX{rem.x};
        for (std::size_t i{0U}; i < count; ++i) {
            const WeightedItem& item{items[start + i]};
            const double w{(i + 1U == count)
                               ? std::max(0.0, (rem.x + rem.w) - cursorX)
                               : (item.area / std::max(stripH, 1e-9))};
            outPlaced.emplace_back(item.nodeIdx, RectF{cursorX, rem.y, w, stripH});
            cursorX += w;
        }
        rem.y += stripH;
        rem.h = std::max(0.0, rem.h - stripH);
    } else {
        // Lay items top-to-bottom along rem.h, consuming width = sum / rem.h.
        const double stripW{std::min(rem.w, sum / rem.h)};
        double cursorY{rem.y};
        for (std::size_t i{0U}; i < count; ++i) {
            const WeightedItem& item{items[start + i]};
            const double h{(i + 1U == count)
                               ? std::max(0.0, (rem.y + rem.h) - cursorY)
                               : (item.area / std::max(stripW, 1e-9))};
            outPlaced.emplace_back(item.nodeIdx, RectF{rem.x, cursorY, stripW, h});
            cursorY += h;
        }
        rem.x += stripW;
        rem.w = std::max(0.0, rem.w - stripW);
    }
}

void layoutRowRects(const std::vector<WeightedItem>& row,
                    RectF& rem,
                    bool horizontalStrip,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    layoutRowRange(row.data(), 0U, row.size(), rem, horizontalStrip, outPlaced);
}

[[nodiscard]] bool isDescendingArea(const std::vector<WeightedItem>& items) noexcept {
    for (std::size_t i{1U}; i < items.size(); ++i) {
        if (items[i - 1U].area < items[i].area) {
            return false;
        }
    }
    return true;
}

void subdivideSquarified(std::vector<WeightedItem>& items,
                         RectF rem,
                         std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    if (items.empty() || rem.w <= 1e-9 || rem.h <= 1e-9) {
        return;
    }
    // Enforce Bruls/Huizing/van Wijk descending area precondition explicitly rather than
    // relying on DiskUsageTree::childrenOf(). O(n) fast path avoids sorting when ordered;
    // stable_sort preserves deterministic tie-breaking for equal-weight items.
    if (!isDescendingArea(items)) {
        std::stable_sort(items.begin(), items.end(),
                         [](const WeightedItem& a, const WeightedItem& b) noexcept {
                             return a.area > b.area;
                         });
    }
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
    if (items.empty() || rem.w <= 1e-9 || rem.h <= 1e-9) {
        return;
    }

    // Select one strip orientation per container to preserve sequential reading order
    // while maintaining rotational symmetry between landscape and portrait viewports.
    const bool horiz{rem.w >= rem.h};
    const double side{horiz ? rem.w : rem.h};
    const WeightedItem* const data{items.data()};
    const std::size_t total{items.size()};
    std::size_t idx{0U};

    while (idx < total && rem.w > 1e-9 && rem.h > 1e-9) {
        std::size_t n1{greedyStripLen(data, total, idx, side)};
        if (n1 == 0U) {
            break;
        }

        // Bederson/Shneiderman 1-strip lookahead: test shifting 1 item across the
        // strip1/strip2 boundary to prevent high-aspect trailing slivers.
        if ((idx + n1) < total) {
            std::size_t bestLen{n1};
            double bestScore{evalTwoStrips(data, total, idx, n1, side)};

            const double scorePlus{evalTwoStrips(data, total, idx, n1 + 1U, side)};
            if (scorePlus < bestScore) {
                bestScore = scorePlus;
                bestLen = n1 + 1U;
            }

            if (n1 > 1U) {
                const double scoreMinus{evalTwoStrips(data, total, idx, n1 - 1U, side)};
                if (scoreMinus < bestScore) {
                    bestScore = scoreMinus;
                    bestLen = n1 - 1U;
                }
            }

            n1 = bestLen;
        }

        layoutRowRange(data, idx, n1, rem, horiz, outPlaced);
        idx += n1;
    }
}

void subdivideSlice(const std::vector<WeightedItem>& items,
                    const RectF& rect,
                    bool horizontal,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    RectF rem{rect};
    layoutRowRects(items, rem, horizontal, outPlaced);
}

[[nodiscard]] std::size_t findSplitPivot(const WeightedItem* items,
                                         std::size_t start,
                                         std::size_t count) noexcept {
    if (items == nullptr || count == 0U) {
        return start;
    }
    double totalArea{0.0};
    for (std::size_t i{0U}; i < count; ++i) {
        totalArea += items[start + i].area;
    }
    std::size_t bestIdx{start};
    double bestDiff{1e30};
    double leftArea{0.0};
    for (std::size_t i{0U}; i < count; ++i) {
        const double itemArea{items[start + i].area};
        const double rightArea{totalArea - leftArea - itemArea};
        const double diff{std::abs(leftArea - rightArea)};
        if (diff < bestDiff) {
            bestDiff = diff;
            bestIdx = start + i;
        }
        leftArea += itemArea;
    }
    return bestIdx;
}

[[nodiscard]] std::size_t chooseL2Count(const WeightedItem* items,
                                        std::size_t pivotIdx,
                                        std::size_t afterCount,
                                        double remArea,
                                        double remMain,
                                        double remCross) noexcept {
    if (items == nullptr || remArea <= 1e-12 || remMain <= 1e-9 || remCross <= 1e-9) {
        return 0U;
    }
    const double pivotArea{items[pivotIdx].area};
    double bandArea{pivotArea};
    std::size_t bestK2{0U};
    double bestAspect{1e30};

    for (std::size_t k2{0U}; k2 <= afterCount; ++k2) {
        if (k2 > 0U) {
            bandArea += items[pivotIdx + k2].area;
        }
        if (bandArea <= 1e-12) {
            continue;
        }
        const double bandMain{(bandArea / remArea) * remMain};
        const double pivotCross{(pivotArea / bandArea) * remCross};
        if (bandMain <= 1e-9 || pivotCross <= 1e-9) {
            continue;
        }
        const double aspect{std::max(bandMain / pivotCross, pivotCross / bandMain)};
        if (aspect < bestAspect) {
            bestAspect = aspect;
            bestK2 = k2;
        }
    }
    return bestK2;
}

void subdividePivot(const std::vector<WeightedItem>& items,
                    const RectF& rect,
                    std::vector<std::pair<std::uint32_t, RectF>>& outPlaced) {
    if (items.empty() || rect.w <= 1e-9 || rect.h <= 1e-9) {
        return;
    }

    struct PivotFrame final {
        std::size_t start{0U};
        std::size_t count{0U};
        RectF bounds{};
    };

    const WeightedItem* const data{items.data()};
    std::vector<PivotFrame> stack{};
    stack.push_back(PivotFrame{0U, items.size(), rect});

    while (!stack.empty()) {
        const PivotFrame cur{stack.back()};
        stack.pop_back();
        if (cur.count == 0U || cur.bounds.w <= 1e-9 || cur.bounds.h <= 1e-9) {
            continue;
        }
        if (cur.count == 1U) {
            outPlaced.emplace_back(data[cur.start].nodeIdx, cur.bounds);
            continue;
        }
        if (cur.count == 2U) {
            RectF rem{cur.bounds};
            layoutRowRange(data, cur.start, 2U, rem, cur.bounds.w >= cur.bounds.h, outPlaced);
            continue;
        }

        double totalArea{0.0};
        for (std::size_t i{0U}; i < cur.count; ++i) {
            totalArea += data[cur.start + i].area;
        }
        if (totalArea <= 1e-12) {
            continue;
        }

        const std::size_t pivotIdx{findSplitPivot(data, cur.start, cur.count)};
        const std::size_t l1Count{pivotIdx - cur.start};
        const std::size_t afterCount{(cur.start + cur.count) - (pivotIdx + 1U)};

        double s1{0.0};
        for (std::size_t i{0U}; i < l1Count; ++i) {
            s1 += data[cur.start + i].area;
        }
        const double remArea{std::max(0.0, totalArea - s1)};
        const double pivotArea{data[pivotIdx].area};
        const bool horiz{cur.bounds.w >= cur.bounds.h};

        RectF r1{};
        RectF rP{};
        RectF r2{};
        RectF r3{};
        std::size_t l2Count{0U};
        std::size_t l3Count{0U};

        if (horiz) {
            const double w1{(l1Count > 0U) ? std::min(cur.bounds.w, (s1 / totalArea) * cur.bounds.w)
                                           : 0.0};
            r1 = RectF{cur.bounds.x, cur.bounds.y, w1, cur.bounds.h};
            const double remX{cur.bounds.x + w1};
            const double remW{std::max(0.0, cur.bounds.w - w1)};

            l2Count = chooseL2Count(data, pivotIdx, afterCount, remArea, remW, cur.bounds.h);
            l3Count = afterCount - l2Count;

            double s2{0.0};
            for (std::size_t i{0U}; i < l2Count; ++i) {
                s2 += data[pivotIdx + 1U + i].area;
            }
            const double bandArea{pivotArea + s2};
            const double wP2{(l3Count == 0U)
                                 ? remW
                                 : ((remArea > 1e-12)
                                        ? std::min(remW, (bandArea / remArea) * remW)
                                        : 0.0)};
            const double w3{std::max(0.0, remW - wP2)};
            const double hP{(l2Count == 0U)
                                ? cur.bounds.h
                                : ((bandArea > 1e-12)
                                       ? std::min(cur.bounds.h, (pivotArea / bandArea) * cur.bounds.h)
                                       : 0.0)};
            const double h2{std::max(0.0, cur.bounds.h - hP)};

            rP = RectF{remX, cur.bounds.y, wP2, hP};
            r2 = RectF{remX, cur.bounds.y + hP, wP2, h2};
            r3 = RectF{remX + wP2, cur.bounds.y, w3, cur.bounds.h};
        } else {
            const double h1{(l1Count > 0U) ? std::min(cur.bounds.h, (s1 / totalArea) * cur.bounds.h)
                                           : 0.0};
            r1 = RectF{cur.bounds.x, cur.bounds.y, cur.bounds.w, h1};
            const double remY{cur.bounds.y + h1};
            const double remH{std::max(0.0, cur.bounds.h - h1)};

            l2Count = chooseL2Count(data, pivotIdx, afterCount, remArea, remH, cur.bounds.w);
            l3Count = afterCount - l2Count;

            double s2{0.0};
            for (std::size_t i{0U}; i < l2Count; ++i) {
                s2 += data[pivotIdx + 1U + i].area;
            }
            const double bandArea{pivotArea + s2};
            const double hP2{(l3Count == 0U)
                                 ? remH
                                 : ((remArea > 1e-12)
                                        ? std::min(remH, (bandArea / remArea) * remH)
                                        : 0.0)};
            const double h3{std::max(0.0, remH - hP2)};
            const double wP{(l2Count == 0U)
                                ? cur.bounds.w
                                : ((bandArea > 1e-12)
                                       ? std::min(cur.bounds.w, (pivotArea / bandArea) * cur.bounds.w)
                                       : 0.0)};
            const double w2{std::max(0.0, cur.bounds.w - wP)};

            rP = RectF{cur.bounds.x, remY, wP, hP2};
            r2 = RectF{cur.bounds.x + wP, remY, w2, hP2};
            r3 = RectF{cur.bounds.x, remY + hP2, cur.bounds.w, h3};
        }

        // Push in reverse order so LIFO emits strictly L1 -> P -> L2 -> L3.
        if (l3Count > 0U) {
            stack.push_back(PivotFrame{pivotIdx + 1U + l2Count, l3Count, r3});
        }
        if (l2Count > 0U) {
            stack.push_back(PivotFrame{pivotIdx + 1U, l2Count, r2});
        }
        stack.push_back(PivotFrame{pivotIdx, 1U, rP});
        if (l1Count > 0U) {
            stack.push_back(PivotFrame{cur.start, l1Count, r1});
        }
    }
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
            opts.algorithm == LayoutAlgorithm::Strip ||
            opts.algorithm == LayoutAlgorithm::PivotBySplitSize) {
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
        } else if (opts.algorithm == LayoutAlgorithm::PivotBySplitSize) {
            subdividePivot(weighted, inner, placed);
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

void TreemapLayout::squarifyWeights(const double* weights,
                                    std::size_t count,
                                    const RectF& viewport,
                                    std::vector<WeightedRect>& outRects) {
    outRects.clear();
    if (weights == nullptr || count == 0U ||
        count >= static_cast<std::size_t>(kInvalidDiskNode) || !isValidViewport(viewport)) {
        return;
    }

    double totalWeight{0.0};
    std::size_t positiveCount{0U};
    for (std::size_t i{0U}; i < count; ++i) {
        const double w{weights[i]};
        if (std::isfinite(w) && w > 0.0) {
            totalWeight += w;
            ++positiveCount;
        }
    }
    if (positiveCount == 0U || !std::isfinite(totalWeight) || totalWeight <= 0.0) {
        return;
    }

    const double vpArea{viewport.w * viewport.h};
    std::vector<WeightedItem> items{};
    items.reserve(positiveCount);
    for (std::size_t i{0U}; i < count; ++i) {
        const double w{weights[i]};
        if (!std::isfinite(w) || w <= 0.0) {
            continue;
        }
        items.push_back(WeightedItem{static_cast<std::uint32_t>(i), (w / totalWeight) * vpArea});
    }

    std::vector<std::pair<std::uint32_t, RectF>> placed{};
    placed.reserve(items.size());
    subdivideSquarified(items, viewport, placed);

    outRects.reserve(placed.size());
    for (const auto& kv : placed) {
        outRects.push_back(WeightedRect{static_cast<std::size_t>(kv.first), kv.second});
    }
}

double TreemapLayout::meanAspectRatio(const LayoutRect* rects,
                                      std::size_t count,
                                      MetricScope scope) noexcept {
    if (rects == nullptr || count == 0U) {
        return 0.0;
    }
    double sum{0.0};
    std::size_t validCount{0U};
    for (std::size_t i{0U}; i < count; ++i) {
        const LayoutRect& r{rects[i]};
        if (scope == MetricScope::LeavesOnly && r.isDirectory) {
            continue;
        }
        double ar{0.0};
        if (!rectAspectRatio(r.bounds, ar)) {
            continue;
        }
        sum += ar;
        ++validCount;
    }
    return (validCount > 0U) ? (sum / static_cast<double>(validCount)) : 0.0;
}

double TreemapLayout::maxAspectRatio(const LayoutRect* rects,
                                     std::size_t count,
                                     MetricScope scope) noexcept {
    if (rects == nullptr || count == 0U) {
        return 0.0;
    }
    double worst{0.0};
    std::size_t validCount{0U};
    for (std::size_t i{0U}; i < count; ++i) {
        const LayoutRect& r{rects[i]};
        if (scope == MetricScope::LeavesOnly && r.isDirectory) {
            continue;
        }
        double ar{0.0};
        if (!rectAspectRatio(r.bounds, ar)) {
            continue;
        }
        if (ar > worst) {
            worst = ar;
        }
        ++validCount;
    }
    return (validCount > 0U) ? worst : 0.0;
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
        case LayoutAlgorithm::PivotBySplitSize:
            return "pivot";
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
    if (equalsIgnoreCase(text, "pivot") || equalsIgnoreCase(text, "pivot-split") ||
        equalsIgnoreCase(text, "pivot-by-split-size")) {
        outAlgo = LayoutAlgorithm::PivotBySplitSize;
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
