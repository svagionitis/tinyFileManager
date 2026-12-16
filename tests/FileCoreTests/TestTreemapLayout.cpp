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

TEST(TreemapLayoutTests, PivotBySplitSizeConservesAreaOrderAndRotationalSymmetry) {
    const std::vector<tfm::file::ScannedEntry> entries{
        makeEntry("a.mkv", 5000U, tfm::file::MediaFileKind::Video),
        makeEntry("b.mkv", 2500U, tfm::file::MediaFileKind::Video),
        makeEntry("c.mkv", 1500U, tfm::file::MediaFileKind::Video),
        makeEntry("d.flac", 1200U, tfm::file::MediaFileKind::Audio),
        makeEntry("e.flac", 900U, tfm::file::MediaFileKind::Audio),
        makeEntry("f.mp3", 600U, tfm::file::MediaFileKind::Audio),
        makeEntry("g.jpg", 400U, tfm::file::MediaFileKind::Artwork),
        makeEntry("h.srt", 250U, tfm::file::MediaFileKind::Subtitle),
        makeEntry("i.txt", 150U, tfm::file::MediaFileKind::Document)};

    const tfm::file::DiskUsageTree tree{tfm::file::DiskUsageTree::buildSingle("/root", entries)};

    const auto runLayout{[&tree](tfm::file::LayoutAlgorithm algo,
                                 const tfm::file::RectF& vp,
                                 std::vector<tfm::file::LayoutRect>& outRects) -> double {
        tfm::file::LayoutOptions opts{};
        opts.algorithm = algo;
        opts.paddingPx = 0.0;
        opts.minPixelArea = 0.0;
        opts.maxVisibleDepth = 2U;
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, outRects);

        double areaSum{0.0};
        double aspectSum{0.0};
        std::vector<const tfm::file::LayoutRect*> leaves{};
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
                leaves.push_back(&r);
            }
        }
        EXPECT_EQ(leaves.size(), 9U);
        EXPECT_NEAR(areaSum, vp.w * vp.h, 1.0);

        // Verify strict alphabetical emission order and zero pairwise overlap.
        for (std::size_t i{0U}; i < leaves.size(); ++i) {
            if (i > 0U) {
                const auto* prev{tree.nodeAt(leaves[i - 1U]->nodeIdx)};
                const auto* cur{tree.nodeAt(leaves[i]->nodeIdx)};
                EXPECT_NE(prev, nullptr);
                EXPECT_NE(cur, nullptr);
                if (prev != nullptr && cur != nullptr) {
                    EXPECT_LT(prev->name, cur->name);
                }
            }
            for (std::size_t j{i + 1U}; j < leaves.size(); ++j) {
                const tfm::file::RectF& a{leaves[i]->bounds};
                const tfm::file::RectF& b{leaves[j]->bounds};
                const double ox{std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x)};
                const double oy{std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y)};
                EXPECT_LE(std::max(0.0, ox) * std::max(0.0, oy), 1e-4);
            }
        }
        return aspectSum / static_cast<double>(leaves.size());
    }};

    std::vector<tfm::file::LayoutRect> pivotLand{};
    std::vector<tfm::file::LayoutRect> pivotPort{};
    std::vector<tfm::file::LayoutRect> sliceLand{};
    const double landMean{
        runLayout(tfm::file::LayoutAlgorithm::PivotBySplitSize,
                  tfm::file::RectF{0.0, 0.0, 600.0, 200.0}, pivotLand)};
    const double portMean{
        runLayout(tfm::file::LayoutAlgorithm::PivotBySplitSize,
                  tfm::file::RectF{0.0, 0.0, 200.0, 600.0}, pivotPort)};
    const double sliceMean{
        runLayout(tfm::file::LayoutAlgorithm::SliceAndDice,
                  tfm::file::RectF{0.0, 0.0, 600.0, 200.0}, sliceLand)};

    EXPECT_NEAR(landMean, portMean, 1e-6);
    EXPECT_LT(landMean, sliceMean);
}

TEST(TreemapLayoutTests, PivotBySplitSizeHasLowerPerturbationJitterThanSquarified) {
    // Simulate a live scan where item "f.mkv" grows slightly, crossing size rank of siblings.
    const std::vector<tfm::file::ScannedEntry> beforeEntries{
        makeEntry("a.mkv", 1050U, tfm::file::MediaFileKind::Video),
        makeEntry("b.mkv", 1040U, tfm::file::MediaFileKind::Video),
        makeEntry("c.mkv", 1030U, tfm::file::MediaFileKind::Video),
        makeEntry("d.mkv", 1020U, tfm::file::MediaFileKind::Video),
        makeEntry("e.mkv", 1010U, tfm::file::MediaFileKind::Video),
        makeEntry("f.mkv", 1000U, tfm::file::MediaFileKind::Video)};
    const std::vector<tfm::file::ScannedEntry> afterEntries{
        makeEntry("a.mkv", 1050U, tfm::file::MediaFileKind::Video),
        makeEntry("b.mkv", 1040U, tfm::file::MediaFileKind::Video),
        makeEntry("c.mkv", 1030U, tfm::file::MediaFileKind::Video),
        makeEntry("d.mkv", 1020U, tfm::file::MediaFileKind::Video),
        makeEntry("e.mkv", 1010U, tfm::file::MediaFileKind::Video),
        makeEntry("f.mkv", 1100U, tfm::file::MediaFileKind::Video)};

    const tfm::file::DiskUsageTree beforeTree{
        tfm::file::DiskUsageTree::buildSingle("/root", beforeEntries)};
    const tfm::file::DiskUsageTree afterTree{
        tfm::file::DiskUsageTree::buildSingle("/root", afterEntries)};
    const tfm::file::RectF vp{0.0, 0.0, 600.0, 400.0};

    const auto measureDrift{[&](tfm::file::LayoutAlgorithm algo) -> double {
        tfm::file::LayoutOptions opts{};
        opts.algorithm = algo;
        opts.paddingPx = 0.0;
        opts.minPixelArea = 0.0;
        opts.maxVisibleDepth = 2U;

        std::vector<tfm::file::LayoutRect> r1{};
        std::vector<tfm::file::LayoutRect> r2{};
        tfm::file::TreemapLayout::computeRects(beforeTree, 0U, vp, opts, r1);
        tfm::file::TreemapLayout::computeRects(afterTree, 0U, vp, opts, r2);

        double totalDrift{0.0};
        for (const tfm::file::LayoutRect& a : r1) {
            if (a.isDirectory) {
                continue;
            }
            const auto* na{beforeTree.nodeAt(a.nodeIdx)};
            if (na == nullptr) {
                continue;
            }
            for (const tfm::file::LayoutRect& b : r2) {
                if (b.isDirectory) {
                    continue;
                }
                const auto* nb{afterTree.nodeAt(b.nodeIdx)};
                if (nb != nullptr && na->name == nb->name) {
                    const double dx{a.bounds.x - b.bounds.x};
                    const double dy{a.bounds.y - b.bounds.y};
                    totalDrift += std::sqrt((dx * dx) + (dy * dy));
                    break;
                }
            }
        }
        return totalDrift;
    }};

    const double pivotDrift{measureDrift(tfm::file::LayoutAlgorithm::PivotBySplitSize)};
    const double squarifiedDrift{measureDrift(tfm::file::LayoutAlgorithm::Squarified)};
    EXPECT_LT(pivotDrift, squarifiedDrift);
}

TEST(TreemapLayoutTests, PivotBySplitSizeEdgeCasesAndZeroHeapParser) {
    tfm::file::LayoutOptions opts{};
    opts.algorithm = tfm::file::LayoutAlgorithm::PivotBySplitSize;
    opts.paddingPx = 0.0;
    opts.minPixelArea = 0.0;
    opts.maxVisibleDepth = 2U;

    // 1. Verify exact area conservation for counts 1, 2, 3, 4, 5, and 50.
    for (const std::size_t count : {std::size_t{1U}, std::size_t{2U}, std::size_t{3U},
                                    std::size_t{4U}, std::size_t{5U}, std::size_t{50U}}) {
        std::vector<tfm::file::ScannedEntry> entries{};
        entries.reserve(count);
        for (std::size_t i{0U}; i < count; ++i) {
            const std::string name{"f" + std::to_string(100U + i) + ".bin"};
            entries.push_back(makeEntry(name.c_str(), static_cast<std::uint64_t>((i + 1U) * 100U),
                                        tfm::file::MediaFileKind::Other));
        }
        const tfm::file::DiskUsageTree tree{
            tfm::file::DiskUsageTree::buildSingle("/root", entries)};
        const tfm::file::RectF vp{0.0, 0.0, 500.0, 300.0};
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, rects);
        ASSERT_EQ(rects.size(), count + 1U);
        double areaSum{0.0};
        for (const tfm::file::LayoutRect& r : rects) {
            EXPECT_TRUE(std::isfinite(r.bounds.x));
            EXPECT_TRUE(std::isfinite(r.bounds.y));
            EXPECT_TRUE(std::isfinite(r.bounds.w));
            EXPECT_TRUE(std::isfinite(r.bounds.h));
            if (!r.isDirectory) {
                areaSum += r.bounds.w * r.bounds.h;
            }
        }
        EXPECT_NEAR(areaSum, vp.w * vp.h, 1.0);
    }

    // 2. Extreme skew (1e9 : 1) + zero-byte sibling + degenerate viewport.
    {
        const std::vector<tfm::file::ScannedEntry> extreme{
            makeEntry("a_huge.mkv", 1000000000U, tfm::file::MediaFileKind::Video),
            makeEntry("b_zero.txt", 0U, tfm::file::MediaFileKind::Document),
            makeEntry("c_tiny.txt", 1U, tfm::file::MediaFileKind::Document),
            makeEntry("d_tiny.txt", 1U, tfm::file::MediaFileKind::Document)};
        const tfm::file::DiskUsageTree tree{
            tfm::file::DiskUsageTree::buildSingle("/root", extreme)};
        const tfm::file::RectF vp{0.0, 0.0, 800.0, 600.0};
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, rects);
        ASSERT_EQ(rects.size(), 4U); // root + 3 non-zero leaves
        double areaSum{0.0};
        for (const tfm::file::LayoutRect& r : rects) {
            if (!r.isDirectory) {
                areaSum += r.bounds.w * r.bounds.h;
            }
        }
        EXPECT_NEAR(areaSum, vp.w * vp.h, 1.0);

        tfm::file::TreemapLayout::computeRects(tree, 0U, tfm::file::RectF{0.0, 0.0, 0.0, 100.0},
                                               opts, rects);
        EXPECT_TRUE(rects.empty());
    }

    // 3. Zero-heap parsing & slug round-trip for PivotBySplitSize.
    tfm::file::LayoutAlgorithm a1{tfm::file::LayoutAlgorithm::Squarified};
    tfm::file::LayoutAlgorithm a2{tfm::file::LayoutAlgorithm::Squarified};
    tfm::file::LayoutAlgorithm a3{tfm::file::LayoutAlgorithm::Squarified};
    bool ok1{false};
    bool ok2{false};
    bool ok3{false};
    {
        tfm::test::ZeroHeapGuard guard{};
        ok1 = tfm::file::TreemapLayout::parseAlgo("pivot", a1);
        ok2 = tfm::file::TreemapLayout::parseAlgo("pivot-split", a2);
        ok3 = tfm::file::TreemapLayout::parseAlgo("pivot-by-split-size", a3);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    EXPECT_TRUE(ok1);
    EXPECT_TRUE(ok2);
    EXPECT_TRUE(ok3);
    EXPECT_EQ(a1, tfm::file::LayoutAlgorithm::PivotBySplitSize);
    EXPECT_EQ(a2, tfm::file::LayoutAlgorithm::PivotBySplitSize);
    EXPECT_EQ(a3, tfm::file::LayoutAlgorithm::PivotBySplitSize);
    EXPECT_EQ(tfm::file::TreemapLayout::algoName(tfm::file::LayoutAlgorithm::PivotBySplitSize),
              "pivot");
}

TEST(TreemapLayoutTests, SquarifiedSortGuardEnforcesOrderInvarianceStabilityAndBounds) {
    const tfm::file::RectF vp{0.0, 0.0, 600.0, 400.0};
    const double vpArea{vp.w * vp.h};

    // 1. Order-invariance: descending, ascending, and shuffled inputs yield identical geometry.
    const std::vector<double> descW{6.0, 6.0, 4.0, 3.0, 2.0, 2.0, 1.0};
    const std::vector<double> ascW{1.0, 2.0, 2.0, 3.0, 4.0, 6.0, 6.0};
    const std::vector<double> shufW{1.0, 6.0, 2.0, 6.0, 3.0, 4.0, 2.0};

    std::vector<tfm::file::WeightedRect> rDesc{};
    std::vector<tfm::file::WeightedRect> rAsc{};
    std::vector<tfm::file::WeightedRect> rShuf{};
    tfm::file::TreemapLayout::squarifyWeights(descW.data(), descW.size(), vp, rDesc);
    tfm::file::TreemapLayout::squarifyWeights(ascW.data(), ascW.size(), vp, rAsc);
    tfm::file::TreemapLayout::squarifyWeights(shufW.data(), shufW.size(), vp, rShuf);

    ASSERT_EQ(rDesc.size(), 7U);
    ASSERT_EQ(rAsc.size(), 7U);
    ASSERT_EQ(rShuf.size(), 7U);

    double areaSumAsc{0.0};
    double aspectSumAsc{0.0};
    for (std::size_t i{0U}; i < 7U; ++i) {
        EXPECT_NEAR(rAsc[i].bounds.x, rDesc[i].bounds.x, 1e-6);
        EXPECT_NEAR(rAsc[i].bounds.y, rDesc[i].bounds.y, 1e-6);
        EXPECT_NEAR(rAsc[i].bounds.w, rDesc[i].bounds.w, 1e-6);
        EXPECT_NEAR(rAsc[i].bounds.h, rDesc[i].bounds.h, 1e-6);
        EXPECT_NEAR(rShuf[i].bounds.x, rDesc[i].bounds.x, 1e-6);
        EXPECT_NEAR(rShuf[i].bounds.y, rDesc[i].bounds.y, 1e-6);
        EXPECT_NEAR(rShuf[i].bounds.w, rDesc[i].bounds.w, 1e-6);
        EXPECT_NEAR(rShuf[i].bounds.h, rDesc[i].bounds.h, 1e-6);
        areaSumAsc += rAsc[i].bounds.w * rAsc[i].bounds.h;
        aspectSumAsc += std::max(rAsc[i].bounds.w / rAsc[i].bounds.h,
                                 rAsc[i].bounds.h / rAsc[i].bounds.w);
    }
    EXPECT_NEAR(areaSumAsc, vpArea, 1.0);
    EXPECT_LT(aspectSumAsc / 7.0, 1.8);

    // 2. Tie-break stability: equal weights preserve relative inputIndex order.
    const std::vector<double> tiedW{1.0, 5.0, 5.0, 2.0, 5.0};
    std::vector<tfm::file::WeightedRect> rTied{};
    tfm::file::TreemapLayout::squarifyWeights(tiedW.data(), tiedW.size(), vp, rTied);
    ASSERT_EQ(rTied.size(), 5U);
    EXPECT_EQ(rTied[0U].inputIndex, 1U);
    EXPECT_EQ(rTied[1U].inputIndex, 2U);
    EXPECT_EQ(rTied[2U].inputIndex, 4U);
    EXPECT_EQ(rTied[3U].inputIndex, 3U);
    EXPECT_EQ(rTied[4U].inputIndex, 0U);

    // 3. MC/DC boundary & fault vectors: nullptr, empty, invalid viewport, non-finite/non-positive.
    std::vector<tfm::file::WeightedRect> rEdge{};
    tfm::file::TreemapLayout::squarifyWeights(nullptr, 3U, vp, rEdge);
    EXPECT_TRUE(rEdge.empty());

    tfm::file::TreemapLayout::squarifyWeights(descW.data(), 0U, vp, rEdge);
    EXPECT_TRUE(rEdge.empty());

    tfm::file::TreemapLayout::squarifyWeights(descW.data(), descW.size(),
                                              tfm::file::RectF{0.0, 0.0, 0.0, 100.0}, rEdge);
    EXPECT_TRUE(rEdge.empty());

    const double nanVal{std::numeric_limits<double>::quiet_NaN()};
    const double infVal{std::numeric_limits<double>::infinity()};
    const std::vector<double> badOnly{0.0, -5.0, nanVal, infVal};
    tfm::file::TreemapLayout::squarifyWeights(badOnly.data(), badOnly.size(), vp, rEdge);
    EXPECT_TRUE(rEdge.empty());

    const std::vector<double> mixedW{nanVal, 10.0, -2.0, 30.0, infVal, 0.0};
    tfm::file::TreemapLayout::squarifyWeights(mixedW.data(), mixedW.size(), vp, rEdge);
    ASSERT_EQ(rEdge.size(), 2U);
    EXPECT_EQ(rEdge[0U].inputIndex, 3U);
    EXPECT_EQ(rEdge[1U].inputIndex, 1U);
    const double mixedArea{(rEdge[0U].bounds.w * rEdge[0U].bounds.h) +
                           (rEdge[1U].bounds.w * rEdge[1U].bounds.h)};
    EXPECT_NEAR(mixedArea, vpArea, 1.0);
}

TEST(TreemapLayoutTests, QualityMetricsZeroHeapMcdcAndAlgorithmRegressionBounds) {
    // 1. Exact arithmetic & MetricScope filtering (LeavesOnly vs AllRects).
    std::vector<tfm::file::LayoutRect> synthetic{};
    tfm::file::LayoutRect dirRect{};
    dirRect.bounds = tfm::file::RectF{0.0, 0.0, 200.0, 20.0}; // ar = 10.0
    dirRect.isDirectory = true;
    tfm::file::LayoutRect leaf1{};
    leaf1.bounds = tfm::file::RectF{0.0, 0.0, 100.0, 50.0}; // ar = 2.0
    leaf1.isDirectory = false;
    tfm::file::LayoutRect leaf2{};
    leaf2.bounds = tfm::file::RectF{0.0, 0.0, 40.0, 160.0}; // ar = 4.0
    leaf2.isDirectory = false;
    synthetic = {dirRect, leaf1, leaf2};

    double meanLeaves{0.0};
    double maxLeaves{0.0};
    double meanAll{0.0};
    double maxAll{0.0};
    {
        tfm::test::ZeroHeapGuard guard{};
        meanLeaves = tfm::file::TreemapLayout::meanAspectRatio(
            synthetic.data(), synthetic.size(), tfm::file::MetricScope::LeavesOnly);
        maxLeaves = tfm::file::TreemapLayout::maxAspectRatio(
            synthetic.data(), synthetic.size(), tfm::file::MetricScope::LeavesOnly);
        meanAll = tfm::file::TreemapLayout::meanAspectRatio(
            synthetic.data(), synthetic.size(), tfm::file::MetricScope::AllRects);
        maxAll = tfm::file::TreemapLayout::maxAspectRatio(
            synthetic.data(), synthetic.size(), tfm::file::MetricScope::AllRects);
        EXPECT_EQ(guard.allocCount(), 0U);
    }
    EXPECT_NEAR(meanLeaves, 3.0, 1e-9);
    EXPECT_NEAR(maxLeaves, 4.0, 1e-9);
    EXPECT_NEAR(meanAll, 16.0 / 3.0, 1e-9);
    EXPECT_NEAR(maxAll, 10.0, 1e-9);

    // 2. MC/DC boundary & fault vectors: nullptr, empty, dir-only, degenerate & non-finite rects.
    EXPECT_DOUBLE_EQ(tfm::file::TreemapLayout::meanAspectRatio(nullptr, 3U), 0.0);
    EXPECT_DOUBLE_EQ(tfm::file::TreemapLayout::maxAspectRatio(nullptr, 3U), 0.0);
    EXPECT_DOUBLE_EQ(tfm::file::TreemapLayout::meanAspectRatio(synthetic.data(), 0U), 0.0);
    EXPECT_DOUBLE_EQ(tfm::file::TreemapLayout::maxAspectRatio(synthetic.data(), 0U), 0.0);

    const std::vector<tfm::file::LayoutRect> dirOnly{dirRect};
    EXPECT_DOUBLE_EQ(tfm::file::TreemapLayout::meanAspectRatio(
                         dirOnly.data(), dirOnly.size(), tfm::file::MetricScope::LeavesOnly),
                     0.0);
    EXPECT_DOUBLE_EQ(tfm::file::TreemapLayout::maxAspectRatio(
                         dirOnly.data(), dirOnly.size(), tfm::file::MetricScope::LeavesOnly),
                     0.0);

    const double nanVal{std::numeric_limits<double>::quiet_NaN()};
    const double infVal{std::numeric_limits<double>::infinity()};
    tfm::file::LayoutRect badZero{};
    badZero.bounds = tfm::file::RectF{0.0, 0.0, 0.0, 50.0};
    tfm::file::LayoutRect badNeg{};
    badNeg.bounds = tfm::file::RectF{0.0, 0.0, 50.0, -10.0};
    tfm::file::LayoutRect badNan{};
    badNan.bounds = tfm::file::RectF{0.0, 0.0, nanVal, 50.0};
    tfm::file::LayoutRect badInf{};
    badInf.bounds = tfm::file::RectF{0.0, 0.0, 50.0, infVal};
    const std::vector<tfm::file::LayoutRect> badAndGood{badZero, badNeg, badNan, badInf, leaf1};
    EXPECT_NEAR(tfm::file::TreemapLayout::meanAspectRatio(badAndGood.data(), badAndGood.size()),
                2.0, 1e-9);
    EXPECT_NEAR(tfm::file::TreemapLayout::maxAspectRatio(badAndGood.data(), badAndGood.size()),
                2.0, 1e-9);

    // 3. Locked aspect-ratio regression bounds on canonical 7-item 600x400 benchmark.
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

    auto measureAlgo = [&](tfm::file::LayoutAlgorithm algo, double& outMean, double& outMax) {
        tfm::file::LayoutOptions opts{};
        opts.algorithm = algo;
        opts.paddingPx = 0.0;
        opts.minPixelArea = 0.0;
        opts.maxVisibleDepth = 2U;
        std::vector<tfm::file::LayoutRect> rects{};
        tfm::file::TreemapLayout::computeRects(tree, 0U, vp, opts, rects);
        outMean = tfm::file::TreemapLayout::meanAspectRatio(rects.data(), rects.size());
        outMax = tfm::file::TreemapLayout::maxAspectRatio(rects.data(), rects.size());
    };

    double sqMean{0.0};
    double sqMax{0.0};
    double stMean{0.0};
    double stMax{0.0};
    double pvMean{0.0};
    double pvMax{0.0};
    double slMean{0.0};
    double slMax{0.0};
    measureAlgo(tfm::file::LayoutAlgorithm::Squarified, sqMean, sqMax);
    measureAlgo(tfm::file::LayoutAlgorithm::Strip, stMean, stMax);
    measureAlgo(tfm::file::LayoutAlgorithm::PivotBySplitSize, pvMean, pvMax);
    measureAlgo(tfm::file::LayoutAlgorithm::SliceAndDice, slMean, slMax);

    EXPECT_GE(sqMean, 1.0);
    EXPECT_LE(sqMean, 1.75);
    EXPECT_LE(sqMax, 3.0);

    EXPECT_GE(stMean, 1.0);
    EXPECT_LE(stMean, 2.2);
    EXPECT_LE(stMax, 3.5);

    EXPECT_GE(pvMean, 1.0);
    EXPECT_LE(pvMean, 2.5);
    EXPECT_LE(pvMax, 4.5);

    EXPECT_LT(sqMean, slMean);
    EXPECT_GT(slMax, 1.0);
}

} // namespace
