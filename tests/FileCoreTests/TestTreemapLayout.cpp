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

} // namespace
