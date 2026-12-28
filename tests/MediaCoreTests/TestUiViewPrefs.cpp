/// @file TestUiViewPrefs.cpp
/// @brief Unit, boundary, and zero-heap tests for Tier 1 UiViewPrefs.

#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "FileTypes.h"
#include "MediaFilter.h"
#include "MockFileSystem.h"
#include "UiViewPrefs.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::MediaFilter;
using tfm::media::MediaFilterCriteria;
using tfm::media::ResolutionFilter;
using tfm::media::SavedFilterPreset;
using tfm::media::TableColumnLayout;
using tfm::media::TriFilter;
using tfm::media::UiViewPrefs;

TEST(UiViewPrefsTest, NormalizeClampsDeduplicatesAndKeepsVisibleColumn) {
    TableColumnLayout layout{};
    layout.tableKey = "movies";
    layout.visualOrder = {3U, 1U, 1U, 99U, 0U};
    layout.hiddenColumns = {0U, 1U, 2U, 3U, 2U, 77U};
    layout.columnWidths = {120U, 200U};
    layout.sortColumn = 10U;
    layout.sortDescending = true;

    layout.normalize(4U);

    // Visual order has all 4 unique valid columns: 3, 1, 0, then missing 2 appended.
    ASSERT_EQ(layout.visualOrder.size(), 4U);
    EXPECT_EQ(layout.visualOrder[0U], 3U);
    EXPECT_EQ(layout.visualOrder[1U], 1U);
    EXPECT_EQ(layout.visualOrder[2U], 0U);
    EXPECT_EQ(layout.visualOrder[3U], 2U);

    // All 4 were hidden, so normalize() must force column 0 visible.
    EXPECT_FALSE(layout.isHidden(0U));
    EXPECT_TRUE(layout.isHidden(1U));
    EXPECT_TRUE(layout.isHidden(2U));
    EXPECT_TRUE(layout.isHidden(3U));
    EXPECT_EQ(layout.hiddenColumns.size(), 3U);

    // Widths padded to 4, sortColumn clamped to 0.
    ASSERT_EQ(layout.columnWidths.size(), 4U);
    EXPECT_EQ(layout.columnWidths[0U], 120U);
    EXPECT_EQ(layout.columnWidths[1U], 200U);
    EXPECT_EQ(layout.columnWidths[2U], 0U);
    EXPECT_EQ(layout.columnWidths[3U], 0U);
    EXPECT_EQ(layout.sortColumn, 0U);
}

TEST(UiViewPrefsTest, NormalizeZeroColumnsClearsLayout) {
    TableColumnLayout layout{};
    layout.visualOrder = {0U, 1U};
    layout.hiddenColumns = {0U};
    layout.columnWidths = {100U, 100U};
    layout.sortColumn = 1U;

    layout.normalize(0U);

    EXPECT_TRUE(layout.visualOrder.empty());
    EXPECT_TRUE(layout.hiddenColumns.empty());
    EXPECT_TRUE(layout.columnWidths.empty());
    EXPECT_EQ(layout.sortColumn, 0U);
}

TEST(UiViewPrefsTest, IsHiddenIsZeroHeapNoexcept) {
    TableColumnLayout layout{};
    layout.hiddenColumns = {1U, 3U, 5U};

    static_assert(noexcept(layout.isHidden(3U)), "isHidden must be noexcept");

    tfm::test::ZeroHeapGuard guard{};
    EXPECT_FALSE(layout.isHidden(0U));
    EXPECT_TRUE(layout.isHidden(1U));
    EXPECT_TRUE(layout.isHidden(3U));
    EXPECT_FALSE(layout.isHidden(4U));
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(UiViewPrefsTest, FilterPresetUpsertOverwriteRemoveAndCap) {
    UiViewPrefs prefs{};
    EXPECT_FALSE(prefs.upsertPreset("", "watched:no"));

    EXPECT_TRUE(prefs.upsertPreset("Unwatched 4K", "watched:no res:4k"));
    ASSERT_NE(prefs.findPreset("unwatched 4k"), nullptr);
    EXPECT_EQ(prefs.findPreset("UNWATCHED 4K")->queryExpr, "watched:no res:4k");

    // Case-insensitive update overwrites in place.
    EXPECT_TRUE(prefs.upsertPreset("unwatched 4k", "watched:no res:1080p"));
    EXPECT_EQ(prefs.filterPresets.size(), 1U);
    EXPECT_EQ(prefs.findPreset("Unwatched 4K")->queryExpr, "watched:no res:1080p");

    // Fill up to kMaxPresets and verify overflow is rejected.
    for (std::size_t i{1U}; i < UiViewPrefs::kMaxPresets; ++i) {
        EXPECT_TRUE(prefs.upsertPreset("Preset_" + std::to_string(i), "nfo:no"));
    }
    EXPECT_EQ(prefs.filterPresets.size(), UiViewPrefs::kMaxPresets);
    EXPECT_FALSE(prefs.upsertPreset("OverflowPreset", "nfo:no"));

    EXPECT_TRUE(prefs.removePreset("UNWATCHED 4K"));
    EXPECT_EQ(prefs.findPreset("Unwatched 4K"), nullptr);
    EXPECT_FALSE(prefs.removePreset("NonExistent"));
}

TEST(UiViewPrefsTest, FormatCriteriaQueryRoundTripsThroughParseQueryExpr) {
    MediaFilterCriteria orig{};
    orig.hasNfo = TriFilter::OnlyNo;
    orig.hasArtwork = TriFilter::OnlyYes;
    orig.hasSubtitles = TriFilter::OnlyNo;
    orig.isDuplicate = TriFilter::OnlyYes;
    orig.watched = TriFilter::OnlyNo;
    orig.resolution = ResolutionFilter::Uhd4K;
    orig.videoCodec = "HEVC";
    orig.minYear = 2015U;
    orig.maxYear = 2025U;
    orig.textQuery = "Dune";

    const std::string expr{UiViewPrefs::formatCriteriaQuery(orig)};
    MediaFilterCriteria parsed{};
    MediaFilter::parseQueryExpr(expr, parsed);

    EXPECT_EQ(parsed.hasNfo, orig.hasNfo);
    EXPECT_EQ(parsed.hasArtwork, orig.hasArtwork);
    EXPECT_EQ(parsed.hasSubtitles, orig.hasSubtitles);
    EXPECT_EQ(parsed.isDuplicate, orig.isDuplicate);
    EXPECT_EQ(parsed.watched, orig.watched);
    EXPECT_EQ(parsed.resolution, orig.resolution);
    EXPECT_EQ(parsed.videoCodec, "HEVC");
    EXPECT_EQ(parsed.minYear, 2015U);
    EXPECT_EQ(parsed.maxYear, 2025U);
    EXPECT_EQ(parsed.textQuery, "Dune");

    // Extended facets including multi-word quoted values round-trip losslessly.
    MediaFilterCriteria ext{};
    ext.hasTrailer = TriFilter::OnlyNo;
    ext.hasMovieSet = TriFilter::OnlyYes;
    ext.genre = "Sci-Fi";
    ext.tag = "Must Watch";
    ext.certification = "PG-13";
    ext.studio = "Warner Bros.";
    ext.movieSet = "The Matrix Collection";
    ext.dataSourceId = 7U;
    ext.mediaSource = tfm::media::MediaSource::UhdBluRay;

    const std::string extExpr{UiViewPrefs::formatCriteriaQuery(ext)};
    MediaFilterCriteria extParsed{};
    MediaFilter::parseQueryExpr(extExpr, extParsed);

    EXPECT_EQ(extParsed.hasTrailer, TriFilter::OnlyNo);
    EXPECT_EQ(extParsed.hasMovieSet, TriFilter::OnlyYes);
    EXPECT_EQ(extParsed.genre, "Sci-Fi");
    EXPECT_EQ(extParsed.tag, "Must Watch");
    EXPECT_EQ(extParsed.certification, "PG-13");
    EXPECT_EQ(extParsed.studio, "Warner Bros.");
    EXPECT_EQ(extParsed.movieSet, "The Matrix Collection");
    EXPECT_EQ(extParsed.dataSourceId, 7U);
    EXPECT_EQ(extParsed.mediaSource, tfm::media::MediaSource::UhdBluRay);
}

TEST(UiViewPrefsTest, JsonSaveLoadRoundTripAndCorruptRejection) {
    tfm::test::MockFileSystem fs{};
    const std::string path{"/cfg/ui_prefs.json"};

    // Missing file returns Ok with clean default prefs.
    UiViewPrefs missing{};
    EXPECT_EQ(UiViewPrefs::load(fs, path, missing), tfm::file::FileError::Ok);
    EXPECT_TRUE(missing.tables.empty());
    EXPECT_TRUE(missing.filterPresets.empty());

    UiViewPrefs prefs{};
    TableColumnLayout movies{};
    movies.tableKey = "movies";
    movies.visualOrder = {2U, 0U, 1U, 3U};
    movies.hiddenColumns = {1U};
    movies.columnWidths = {240U, 80U, 120U, 160U};
    movies.sortColumn = 2U;
    movies.sortDescending = true;
    prefs.upsertTable(movies);
    EXPECT_TRUE(prefs.upsertPreset("No NFO", "nfo:no res:1080p"));

    EXPECT_EQ(UiViewPrefs::save(fs, path, prefs), tfm::file::FileError::Ok);

    UiViewPrefs reloaded{};
    EXPECT_EQ(UiViewPrefs::load(fs, path, reloaded), tfm::file::FileError::Ok);
    ASSERT_NE(reloaded.findTable("movies"), nullptr);
    EXPECT_EQ(reloaded.findTable("movies")->visualOrder, movies.visualOrder);
    EXPECT_EQ(reloaded.findTable("movies")->hiddenColumns, movies.hiddenColumns);
    EXPECT_EQ(reloaded.findTable("movies")->columnWidths, movies.columnWidths);
    EXPECT_EQ(reloaded.findTable("movies")->sortColumn, 2U);
    EXPECT_TRUE(reloaded.findTable("movies")->sortDescending);
    ASSERT_NE(reloaded.findPreset("No NFO"), nullptr);
    EXPECT_EQ(reloaded.findPreset("No NFO")->queryExpr, "nfo:no res:1080p");

    // Reset table removes it cleanly.
    EXPECT_TRUE(reloaded.resetTable("MOVIES"));
    EXPECT_EQ(reloaded.findTable("movies"), nullptr);

    // Corrupt JSON and oversized payloads are rejected cleanly.
    UiViewPrefs bad{};
    EXPECT_FALSE(UiViewPrefs::fromJson("{not valid json", bad));
    EXPECT_FALSE(UiViewPrefs::fromJson("[]", bad));
    EXPECT_FALSE(UiViewPrefs::fromJson("", bad));
    const std::string huge(UiViewPrefs::kMaxPrefsBytes + 16U, ' ');
    EXPECT_FALSE(UiViewPrefs::fromJson(huge, bad));
}

TEST(UiViewPrefsTest, WindowLayoutRoundTripLegacyCompatibilityAndBounds) {
    using tfm::media::WindowLayout;

    // Legacy JSON without "window" loads safe defaults.
    UiViewPrefs legacy{};
    ASSERT_TRUE(UiViewPrefs::fromJson(R"({"version":1,"tables":[],"filterPresets":[]})", legacy));
    EXPECT_EQ(legacy.window.width, WindowLayout::kDefaultWidth);
    EXPECT_EQ(legacy.window.height, WindowLayout::kDefaultHeight);
    EXPECT_EQ(legacy.window.navWidth, WindowLayout::kDefaultNavWidth);
    EXPECT_EQ(legacy.window.centerWidth, WindowLayout::kDefaultCenterWidth);
    EXPECT_EQ(legacy.window.inspectorWidth, WindowLayout::kDefaultInspectorWidth);
    EXPECT_FALSE(legacy.window.inspectorVisible);
    EXPECT_FALSE(legacy.window.trafficVisible);

    // Round-trip via save/load with trafficVisible forcing inspectorVisible.
    tfm::test::MockFileSystem fs{};
    const std::string path{"/cfg/ui_prefs.json"};
    UiViewPrefs prefs{};
    prefs.window.width = 1280U;
    prefs.window.height = 800U;
    prefs.window.navWidth = 185U;
    prefs.window.centerWidth = 800U;
    prefs.window.inspectorWidth = 295U;
    prefs.window.inspectorVisible = false;
    prefs.window.trafficVisible = true;
    ASSERT_EQ(UiViewPrefs::save(fs, path, prefs), tfm::file::FileError::Ok);

    UiViewPrefs reloaded{};
    ASSERT_EQ(UiViewPrefs::load(fs, path, reloaded), tfm::file::FileError::Ok);
    EXPECT_EQ(reloaded.window.width, 1280U);
    EXPECT_EQ(reloaded.window.height, 800U);
    EXPECT_EQ(reloaded.window.navWidth, 185U);
    EXPECT_EQ(reloaded.window.centerWidth, 800U);
    EXPECT_EQ(reloaded.window.inspectorWidth, 295U);
    EXPECT_TRUE(reloaded.window.trafficVisible);
    EXPECT_TRUE(reloaded.window.inspectorVisible);

    // Out-of-range and wrong-typed fields clamp or fall back safely.
    UiViewPrefs clamped{};
    ASSERT_TRUE(UiViewPrefs::fromJson(
        R"({"version":1,"window":{"width":10,"height":99999,"navWidth":50,"centerWidth":50,"inspectorWidth":10,"inspectorVisible":"bad","trafficVisible":false}})",
        clamped));
    EXPECT_EQ(clamped.window.width, WindowLayout::kMinWidth);
    EXPECT_EQ(clamped.window.height, WindowLayout::kMaxHeight);
    EXPECT_EQ(clamped.window.navWidth, WindowLayout::kMinNavWidth);
    EXPECT_EQ(clamped.window.centerWidth, WindowLayout::kMinCenterWidth);
    EXPECT_EQ(clamped.window.inspectorWidth, WindowLayout::kMinInspectorWidth);
    EXPECT_FALSE(clamped.window.inspectorVisible);
    EXPECT_FALSE(clamped.window.trafficVisible);
}

} // namespace
