/// @file TestTreemapLayout.cpp
/// @brief Unit, mathematical-invariant, zero-heap, and MC/DC tests for DiskUsageTree & TreemapLayout.

#include <cmath>
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "DiskUsageTree.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "TreemapLayout.h"
#include "ZeroHeapGuard.h"

namespace {

tfm::file::ScannedEntry makeEntry(const char* rel,
                                  std::uint64_t sizeBytes,
                                  tfm::file::MediaFileKind kind) {
    return tfm::file::ScannedEntry{*tfm::file::RelativePath::create(rel),
                                   tfm::file::FileStat{sizeBytes, 1700000000000, false},
                                   kind};
}

TEST(TreemapLayoutTests, DiskUsageTreeAggregatesNestedSizesAndCapsDepth) {
    std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("Movies/Dune.mkv", 4000U, tfm::file::MediaFileKind::Video),
        makeEntry("Movies/Matrix.mkv", 2000U, tfm::file::MediaFileKind::Video),
        makeEntry("Music/Song.flac", 1000U, tfm::file::MediaFileKind::Audio),
        makeEntry("Empty.txt", 0U, tfm::file::MediaFileKind::Document)};

    // Add a path deeper than kMaxTreeDepth (70 levels) to verify iterative folding without crash.
    std::string deepPath{};
    for (int i{0}; i < 70; ++i) {
        deepPath += "d" + std::to_string(i) + "/";
    }
    deepPath += "leaf.bin";
    entries.push_back(makeEntry(deepPath.c_str(), 500U, tfm::file::MediaFileKind::Other));

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/lib", entries)};
    ASSERT_FALSE(tree.empty());

    const tfm::file::DiskNode* root{tree.nodeAt(0U)};
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(root->totalBytes, 7500U);
    EXPECT_EQ(root->fileCount, 5U);
    EXPECT_EQ(root->kind, tfm::file::MediaFileKind::Video);

    const auto topChildren{tree.childrenOf(0U)};
    ASSERT_GE(topChildren.size(), 3U);
    EXPECT_EQ(tree.nodeAt(topChildren[0U])->name, "Movies");
    EXPECT_EQ(tree.nodeAt(topChildren[0U])->totalBytes, 6000U);
    EXPECT_EQ(tree.nodeAt(topChildren[1U])->name, "Music");
    EXPECT_EQ(tree.nodeAt(topChildren[1U])->totalBytes, 1000U);

    // Verify breadcrumb path returns [root, Movies, Dune.mkv].
    const auto movieKids{tree.childrenOf(topChildren[0U])};
    ASSERT_EQ(movieKids.size(), 2U);
    const auto crumbs{tree.breadcrumbPath(movieKids[0U])};
    ASSERT_EQ(crumbs.size(), 3U);
    EXPECT_EQ(crumbs[0U], 0U);
    EXPECT_EQ(crumbs[1U], topChildren[0U]);
    EXPECT_EQ(crumbs[2U], movieKids[0U]);
}

TEST(TreemapLayoutTests, SquarifiedSliceStripAndIcicleConserveAreaAndBounds) {
    const std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("a.mkv", 6000U, tfm::file::MediaFileKind::Video),
        makeEntry("b.mkv", 6000U, tfm::file::MediaFileKind::Video),
        makeEntry("c.mkv", 4000U, tfm::file::MediaFileKind::Video),
        makeEntry("d.flac", 3000U, tfm::file::MediaFileKind::Audio),
        makeEntry("e.flac", 2000U, tfm::file::MediaFileKind::Audio),
        makeEntry("f.mp3", 2000U, tfm::file::MediaFileKind::Audio),
        makeEntry("g.txt", 1000U, tfm::file::MediaFileKind::Document)};

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", entries)};
    const tfm::file::RectF vp{0.0, 0.0, 600.0, 400.0};
    const double vpArea{vp.w * vp.h};

    double squarifiedMeanAspect{0.0};
    double sliceMeanAspect{0.0};

    for (const tfm::file::LayoutAlgorithm algo : {tfm::file::LayoutAlgorithm::Squarified,
                                                  tfm::file::LayoutAlgorithm::SliceAndDice,
                                                  tfm::file::LayoutAlgorithm::Strip,
                                                  tfm::file::LayoutAlgorithm::Icicle}) {
        tfm::file::LayoutOptions opts{};
        opts.algorithm = algo;
        opts.paddingPx = 0.0;
        opts.minPixelArea = 0.0;
        opts.maxVisibleDepth = 2U;

        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, rects);
        ASSERT_EQ(rects.size(), 8U); // root + 7 leaves

        double leafAreaSum{0.0};
        double aspectSum{0.0};
        std::size_t leafCount{0U};
        for (const tfm::file::LayoutRect& r : rects) {
            EXPECT_GE(r.bounds.x, vp.x - 1e-6);
            EXPECT_GE(r.bounds.y, vp.y - 1e-6);
            EXPECT_LE(r.bounds.x + r.bounds.w, vp.x + vp.w + 1e-6);
            EXPECT_LE(r.bounds.y + r.bounds.h, vp.y + vp.h + 1e-6);
            EXPECT_GT(r.bounds.w, 0.0);
            EXPECT_GT(r.bounds.h, 0.0);
            if (!r.isDirectory) {
                leafAreaSum += r.bounds.w * r.bounds.h;
                aspectSum += std::max(r.bounds.w / r.bounds.h, r.bounds.h / r.bounds.w);
                ++leafCount;
            }
        }
        EXPECT_EQ(leafCount, 7U);
        if (algo != tfm::file::LayoutAlgorithm::Icicle) {
            EXPECT_NEAR(leafAreaSum, vpArea, 1.0);
        }
        if (algo == tfm::file::LayoutAlgorithm::Squarified) {
            squarifiedMeanAspect = aspectSum / static_cast<double>(leafCount);
        } else if (algo == tfm::file::LayoutAlgorithm::SliceAndDice) {
            sliceMeanAspect = aspectSum / static_cast<double>(leafCount);
        }
    }

    // Squarified must achieve substantially better aspect ratios than Slice-and-Dice.
    EXPECT_LT(squarifiedMeanAspect, sliceMeanAspect);
}

TEST(TreemapLayoutTests, SunburstArcsCover360DegreesAndRespectDepthRings) {
    const std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("Movies/A.mkv", 3000U, tfm::file::MediaFileKind::Video),
        makeEntry("Movies/B.mkv", 1000U, tfm::file::MediaFileKind::Video),
        makeEntry("Music/C.flac", 4000U, tfm::file::MediaFileKind::Audio)};

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", entries)};
    tfm::file::LayoutOptions opts{};
    opts.algorithm = tfm::file::LayoutAlgorithm::Sunburst;
    opts.maxVisibleDepth = 3U;
    opts.minArcSweepDeg = 0.0;

    std::vector<tfm::file::LayoutArc> arcs{};
    tfm::file::TreemapLayout::computeSunburst(tree, 0U, opts, arcs);
    ASSERT_EQ(arcs.size(), 5U); // Movies, Music + 3 files

    double depth1Sweep{0.0};
    double depth2Sweep{0.0};
    for (const tfm::file::LayoutArc& a : arcs) {
        EXPECT_GT(a.outerRadius, a.innerRadius);
        EXPECT_LE(a.outerRadius, 1.0 + 1e-9);
        if (a.depth == 1U) {
            depth1Sweep += a.sweepAngleDeg;
        } else if (a.depth == 2U) {
            depth2Sweep += a.sweepAngleDeg;
        }
    }
    EXPECT_NEAR(depth1Sweep, 360.0, 1e-6);
    EXPECT_NEAR(depth2Sweep, 360.0, 1e-6);
}

TEST(TreemapLayoutTests, HitTestCushionShadeAndParserAreZeroHeapAndMcdc) {
    const std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("Dir/Big.mkv", 3000U, tfm::file::MediaFileKind::Video),
        makeEntry("Small.mp3", 1000U, tfm::file::MediaFileKind::Audio)};

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", entries)};
    tfm::file::LayoutOptions opts{};
    opts.paddingPx = 0.0;

    std::vector<tfm::file::LayoutRect> rects{};
    tfm::file::TreemapLayout::computeRects(tree, 0U, tfm::file::RectF{0.0, 0.0, 400.0, 200.0}, opts, rects);
    std::vector<tfm::file::LayoutArc> arcs{};
    tfm::file::TreemapLayout::computeSunburst(tree, 0U, opts, arcs);

    ASSERT_FALSE(rects.empty());
    ASSERT_FALSE(arcs.empty());

    std::uint32_t hitRectNode{tfm::file::kInvalidDiskNode};
    std::uint32_t missRectNode{0U};
    std::uint32_t hitArcNode{tfm::file::kInvalidDiskNode};
    float shade{0.0F};
    tfm::file::LayoutAlgorithm parsedAlgo{tfm::file::LayoutAlgorithm::Squarified};
    bool parsedOk{false};
    bool parsedBad{true};

    {
        tfm::test::ZeroHeapGuard guard{};
        const tfm::file::LayoutRect& leaf{rects.back()};
        hitRectNode = tfm::file::TreemapLayout::hitTestRect(
            rects.data(), rects.size(),
            leaf.bounds.x + (leaf.bounds.w * 0.5),
            leaf.bounds.y + (leaf.bounds.h * 0.5));
        missRectNode = tfm::file::TreemapLayout::hitTestRect(
            rects.data(), rects.size(), std::numeric_limits<double>::quiet_NaN(), 10.0);
        hitArcNode = tfm::file::TreemapLayout::hitTestArc(
            arcs.data(), arcs.size(),
            (arcs[0U].innerRadius + arcs[0U].outerRadius) * 0.5,
            arcs[0U].startAngleDeg + (arcs[0U].sweepAngleDeg * 0.5));
        shade = tfm::file::TreemapLayout::cushionShade(
            leaf.cushion, leaf.bounds.x + 1.0, leaf.bounds.y + 1.0);
        parsedOk = tfm::file::TreemapLayout::parseAlgo("sunburst", parsedAlgo);
        parsedBad = tfm::file::TreemapLayout::parseAlgo("unknown", parsedAlgo);
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    EXPECT_EQ(hitRectNode, rects.back().nodeIdx);
    EXPECT_EQ(missRectNode, tfm::file::kInvalidDiskNode);
    EXPECT_EQ(hitArcNode, arcs[0U].nodeIdx);
    EXPECT_GE(shade, 0.15F);
    EXPECT_LE(shade, 1.0F);
    EXPECT_TRUE(parsedOk);
    EXPECT_FALSE(parsedBad);
    EXPECT_EQ(tfm::file::TreemapLayout::algoName(tfm::file::LayoutAlgorithm::Sunburst), "sunburst");
}

TEST(TreemapLayoutTests, StripAdaptiveOrientationMaintainsRotationalSymmetry) {
    const std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("a.mkv", 8000U, tfm::file::MediaFileKind::Video),
        makeEntry("b.mkv", 1000U, tfm::file::MediaFileKind::Video),
        makeEntry("c.mkv", 1000U, tfm::file::MediaFileKind::Video),
        makeEntry("d.flac", 500U, tfm::file::MediaFileKind::Audio),
        makeEntry("e.flac", 500U, tfm::file::MediaFileKind::Audio),
        makeEntry("f.txt", 250U, tfm::file::MediaFileKind::Document),
        makeEntry("g.txt", 250U, tfm::file::MediaFileKind::Document)};

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", entries)};
    tfm::file::LayoutOptions opts{};
    opts.algorithm = tfm::file::LayoutAlgorithm::Strip;
    opts.paddingPx = 0.0;
    opts.minPixelArea = 0.0;
    opts.maxVisibleDepth = 2U;

    const auto measure{[&tree, &opts](const tfm::file::RectF& vp,
                                      std::vector<tfm::file::LayoutRect>& outRects) -> double {
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, outRects);
        double areaSum{0.0};
        double aspectSum{0.0};
        std::size_t leaves{0U};
        for (const tfm::file::LayoutRect& r : outRects) {
            EXPECT_GE(r.bounds.x, vp.x - 1e-6);
            EXPECT_GE(r.bounds.y, vp.y - 1e-6);
            EXPECT_LE(r.bounds.x + r.bounds.w, vp.x + vp.w + 1e-6);
            EXPECT_LE(r.bounds.y + r.bounds.h, vp.y + vp.h + 1e-6);
            EXPECT_GT(r.bounds.w, 0.0);
            EXPECT_GT(r.bounds.h, 0.0);
            if (!r.isDirectory) {
                areaSum += r.bounds.w * r.bounds.h;
                aspectSum += std::max(r.bounds.w / r.bounds.h, r.bounds.h / r.bounds.w);
                ++leaves;
            }
        }
        EXPECT_EQ(leaves, 7U);
        EXPECT_NEAR(areaSum, vp.w * vp.h, 1.0);
        return (leaves > 0U) ? (aspectSum / static_cast<double>(leaves)) : 1e30;
    }};

    std::vector<tfm::file::LayoutRect> landscapeRects{};
    std::vector<tfm::file::LayoutRect> portraitRects{};
    const double landscapeMean{measure(tfm::file::RectF{0.0, 0.0, 600.0, 200.0}, landscapeRects)};
    const double portraitMean{measure(tfm::file::RectF{0.0, 0.0, 200.0, 600.0}, portraitRects)};

    // Adaptive orientation must be rotationally symmetric between W x H and H x W.
    EXPECT_NEAR(landscapeMean, portraitMean, 1e-6);

    // Verify alphabetical order is preserved along strip progression in both orientations.
    std::vector<const tfm::file::LayoutRect*> landscapeLeaves{};
    std::vector<const tfm::file::LayoutRect*> portraitLeaves{};
    for (const tfm::file::LayoutRect& r : landscapeRects) {
        if (!r.isDirectory) {
            landscapeLeaves.push_back(&r);
        }
    }
    for (const tfm::file::LayoutRect& r : portraitRects) {
        if (!r.isDirectory) {
            portraitLeaves.push_back(&r);
        }
    }
    ASSERT_EQ(landscapeLeaves.size(), 7U);
    ASSERT_EQ(portraitLeaves.size(), 7U);
    for (std::size_t i{1U}; i < landscapeLeaves.size(); ++i) {
        const auto* prevL{tree.nodeAt(landscapeLeaves[i - 1U]->nodeIdx)};
        const auto* curL{tree.nodeAt(landscapeLeaves[i]->nodeIdx)};
        ASSERT_NE(prevL, nullptr);
        ASSERT_NE(curL, nullptr);
        EXPECT_LT(prevL->name, curL->name);
        EXPECT_GE(landscapeLeaves[i]->bounds.y, landscapeLeaves[i - 1U]->bounds.y - 1e-6);

        const auto* prevP{tree.nodeAt(portraitLeaves[i - 1U]->nodeIdx)};
        const auto* curP{tree.nodeAt(portraitLeaves[i]->nodeIdx)};
        ASSERT_NE(prevP, nullptr);
        ASSERT_NE(curP, nullptr);
        EXPECT_LT(prevP->name, curP->name);
        EXPECT_GE(portraitLeaves[i]->bounds.x, portraitLeaves[i - 1U]->bounds.x - 1e-6);
    }
}

TEST(TreemapLayoutTests, StripLookaheadAvoidsTrailingSliverOnSkewedTree) {
    // Without 1-strip lookahead, greedy packs [a, b] in strip 1 and traps c in a ~9.8px sliver
    // (mean aspect ratio ~21.37). Lookahead shifts b into strip 2 with c (mean aspect ratio ~4.35).
    const std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("a.mkv", 1000U, tfm::file::MediaFileKind::Video),
        makeEntry("b.mkv", 1000U, tfm::file::MediaFileKind::Video),
        makeEntry("c.txt", 50U, tfm::file::MediaFileKind::Document)};

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", entries)};
    tfm::file::LayoutOptions opts{};
    opts.algorithm = tfm::file::LayoutAlgorithm::Strip;
    opts.paddingPx = 0.0;
    opts.minPixelArea = 0.0;
    opts.maxVisibleDepth = 2U;

    const tfm::file::RectF vp{0.0, 0.0, 600.0, 400.0};
    std::vector<tfm::file::LayoutRect> rects{};
    tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, rects);
    ASSERT_EQ(rects.size(), 4U); // root + 3 leaves

    double areaSum{0.0};
    double aspectSum{0.0};
    std::size_t leaves{0U};
    for (const tfm::file::LayoutRect& r : rects) {
        if (!r.isDirectory) {
            areaSum += r.bounds.w * r.bounds.h;
            aspectSum += std::max(r.bounds.w / r.bounds.h, r.bounds.h / r.bounds.w);
            ++leaves;
        }
    }
    ASSERT_EQ(leaves, 3U);
    EXPECT_NEAR(areaSum, vp.w * vp.h, 1.0);
    const double meanAspect{aspectSum / static_cast<double>(leaves)};
    EXPECT_LT(meanAspect, 6.0);
}

TEST(TreemapLayoutTests, StripHandlesEdgeCasesAndDegenerateInputs) {
    tfm::file::LayoutOptions opts{};
    opts.algorithm = tfm::file::LayoutAlgorithm::Strip;
    opts.paddingPx = 0.0;
    opts.minPixelArea = 0.0;
    opts.maxVisibleDepth = 2U;

    // 1. Single leaf fills the entire viewport.
    {
        const std::vector<tfm::file::ScannedEntry> one{
            makeEntry("solo.mkv", 4096U, tfm::file::MediaFileKind::Video)};
        const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", one)};
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, tfm::file::RectF{10.0, 20.0, 300.0, 150.0},
                                               opts, rects);
        ASSERT_EQ(rects.size(), 2U);
        EXPECT_NEAR(rects[1U].bounds.x, 10.0, 1e-6);
        EXPECT_NEAR(rects[1U].bounds.y, 20.0, 1e-6);
        EXPECT_NEAR(rects[1U].bounds.w, 300.0, 1e-6);
        EXPECT_NEAR(rects[1U].bounds.h, 150.0, 1e-6);
    }

    // 2. Square viewport (w == h boundary) + zero-byte sibling filtering.
    {
        const std::vector<tfm::file::ScannedEntry> squareEntries{
            makeEntry("a.bin", 100U, tfm::file::MediaFileKind::Other),
            makeEntry("b.bin", 0U, tfm::file::MediaFileKind::Other),
            makeEntry("c.bin", 100U, tfm::file::MediaFileKind::Other)};
        const tfm::file::DiskUsageTree tree{
            tfm::file::DiskUsageTree::buildSingle("/root", squareEntries)};
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, tfm::file::RectF{0.0, 0.0, 200.0, 200.0},
                                               opts, rects);
        ASSERT_EQ(rects.size(), 3U); // root + 2 non-zero leaves
        EXPECT_NEAR((rects[1U].bounds.w * rects[1U].bounds.h) +
                        (rects[2U].bounds.w * rects[2U].bounds.h),
                    40000.0, 1e-3);
    }

    // 3. Extreme weight skew (1e9 : 1) produces finite, in-bounds rectangles with conserved area.
    {
        const std::vector<tfm::file::ScannedEntry> extreme{
            makeEntry("huge.mkv", 1000000000U, tfm::file::MediaFileKind::Video),
            makeEntry("tiny.txt", 1U, tfm::file::MediaFileKind::Document)};
        const tfm::file::DiskUsageTree tree{
            tfm::file::DiskUsageTree::buildSingle("/root", extreme)};
        const tfm::file::RectF vp{0.0, 0.0, 800.0, 600.0};
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, rects);
        ASSERT_EQ(rects.size(), 3U);
        double areaSum{0.0};
        for (const tfm::file::LayoutRect& r : rects) {
            EXPECT_TRUE(std::isfinite(r.bounds.x));
            EXPECT_TRUE(std::isfinite(r.bounds.y));
            EXPECT_TRUE(std::isfinite(r.bounds.w));
            EXPECT_TRUE(std::isfinite(r.bounds.h));
            EXPECT_GE(r.bounds.w, 0.0);
            EXPECT_GE(r.bounds.h, 0.0);
            if (!r.isDirectory) {
                areaSum += r.bounds.w * r.bounds.h;
            }
        }
        EXPECT_NEAR(areaSum, vp.w * vp.h, 1.0);
    }

    // 4. Degenerate viewports emit zero rectangles.
    {
        const std::vector<tfm::file::ScannedEntry> one{
            makeEntry("solo.mkv", 100U, tfm::file::MediaFileKind::Video)};
        const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", one)};
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, tfm::file::RectF{0.0, 0.0, 0.0, 100.0},
                                               opts, rects);
        EXPECT_TRUE(rects.empty());
        tfm::file::TreemapLayout::computeRects(
            tree, 0U, tfm::file::RectF{0.0, 0.0, 100.0, std::numeric_limits<double>::quiet_NaN()},
            opts, rects);
        EXPECT_TRUE(rects.empty());
    }
}

} // namespace
