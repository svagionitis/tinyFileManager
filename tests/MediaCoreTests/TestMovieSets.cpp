/// @file TestMovieSets.cpp
/// @brief Unit and edge-case tests for MovieSet catalog CRUD (Memory + SQLite v5) and MovieSetGrouper.

#include <cstddef>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MemoryCatalogStore.h"
#include "MissingSetMovieDetector.h"
#include "MockFileSystem.h"
#include "MovieSetArtwork.h"
#include "MovieSetGrouper.h"
#include "SqliteCatalogStore.h"

namespace {

void runCatalogMovieSetSuite(tfm::media::ICatalogStore& store) {
    tfm::media::MovieSet empty{};
    EXPECT_EQ(store.upsertMovieSet(empty), tfm::media::CatalogError::ConstraintViolation);

    tfm::media::MovieSet matrix{};
    matrix.name = "The Matrix Collection";
    matrix.overview = "Sci-fi trilogy.";
    ASSERT_EQ(store.upsertMovieSet(matrix), tfm::media::CatalogError::Ok);
    EXPECT_TRUE(matrix.id.isValid());

    // Case-insensitive duplicate name rejected.
    tfm::media::MovieSet dup{};
    dup.name = "the matrix collection";
    EXPECT_EQ(store.upsertMovieSet(dup), tfm::media::CatalogError::ConstraintViolation);

    tfm::media::MovieSet alien{};
    alien.name = "Alien Collection";
    ASSERT_EQ(store.upsertMovieSet(alien), tfm::media::CatalogError::Ok);

    tfm::media::MovieSet loaded{};
    ASSERT_EQ(store.findMovieSet(matrix.id, loaded), tfm::media::CatalogError::Ok);
    EXPECT_EQ(loaded.name, "The Matrix Collection");
    EXPECT_EQ(loaded.overview, "Sci-fi trilogy.");

    std::vector<tfm::media::MovieSet> all{};
    ASSERT_EQ(store.listMovieSets(all), tfm::media::CatalogError::Ok);
    ASSERT_EQ(all.size(), 2U);
    EXPECT_EQ(all[0].name, "Alien Collection");
    EXPECT_EQ(all[1].name, "The Matrix Collection");

    // Removing a set clears association without deleting movies.
    tfm::media::DataSource src{};
    src.name = "Movies";
    src.rootPath = "/movies";
    src.kind = tfm::media::DataSourceKind::Movies;
    ASSERT_EQ(store.upsertSource(src), tfm::media::CatalogError::Ok);

    tfm::media::Movie m{};
    m.sourceId = src.id;
    m.setId = matrix.id;
    m.title = "The Matrix";
    ASSERT_EQ(store.upsertMovie(m), tfm::media::CatalogError::Ok);

    // Verify setId round-trips via findMovie() and searchMovies() before delete.
    tfm::media::Movie beforeDel{};
    ASSERT_EQ(store.findMovie(m.id, beforeDel), tfm::media::CatalogError::Ok);
    EXPECT_EQ(beforeDel.setId.value(), matrix.id.value());

    std::vector<tfm::media::Movie> searchHits{};
    ASSERT_EQ(store.searchMovies("Matrix", searchHits), tfm::media::CatalogError::Ok);
    ASSERT_EQ(searchHits.size(), 1U);
    EXPECT_EQ(searchHits[0].setId.value(), matrix.id.value());

    // Movie with invalid setId stores SQL NULL and reads back invalid.
    tfm::media::Movie solo{};
    solo.sourceId = src.id;
    solo.title = "Inception";
    ASSERT_EQ(store.upsertMovie(solo), tfm::media::CatalogError::Ok);
    tfm::media::Movie loadedSolo{};
    ASSERT_EQ(store.findMovie(solo.id, loadedSolo), tfm::media::CatalogError::Ok);
    EXPECT_FALSE(loadedSolo.setId.isValid());

    // Updating a movie to clear setId persists NULL.
    m.setId = tfm::media::MediaId{};
    ASSERT_EQ(store.upsertMovie(m), tfm::media::CatalogError::Ok);
    tfm::media::Movie cleared{};
    ASSERT_EQ(store.findMovie(m.id, cleared), tfm::media::CatalogError::Ok);
    EXPECT_FALSE(cleared.setId.isValid());

    // Re-attach and verify removeMovieSet() clears set_id while keeping movie row.
    m.setId = matrix.id;
    ASSERT_EQ(store.upsertMovie(m), tfm::media::CatalogError::Ok);

    EXPECT_EQ(store.removeMovieSet(matrix.id), tfm::media::CatalogError::Ok);
    EXPECT_EQ(store.removeMovieSet(matrix.id), tfm::media::CatalogError::NotFound);
    EXPECT_EQ(store.findMovieSet(matrix.id, loaded), tfm::media::CatalogError::NotFound);

    tfm::media::Movie stillThere{};
    ASSERT_EQ(store.findMovie(m.id, stillThere), tfm::media::CatalogError::Ok);
    EXPECT_EQ(stillThere.title, "The Matrix");
    EXPECT_FALSE(stillThere.setId.isValid());
}

TEST(MovieSetsTests, MemoryCatalogStoreCrudAndUniqueness) {
    tfm::media::MemoryCatalogStore store{};
    EXPECT_EQ(store.schemaVersion(), tfm::media::MemoryCatalogStore::kCurrentSchemaVersion);
    runCatalogMovieSetSuite(store);
}

#if defined(TFM_HAS_SQLITE3)
TEST(MovieSetsTests, SqliteCatalogStoreV5CrudAndUniqueness) {
    tfm::media::SqliteCatalogStore store{};
    ASSERT_EQ(store.open(":memory:"), tfm::media::CatalogError::Ok);
    EXPECT_EQ(store.schemaVersion(), 5U);
    runCatalogMovieSetSuite(store);
}
#endif

TEST(MovieSetsTests, GrouperMergesCaseVariantsSortsAndPreservesMetadata) {
    tfm::media::Movie m1{};
    m1.title = "The Matrix Reloaded";
    m1.year = tfm::media::ReleaseYear::create(2003U);
    m1.setName = "  the matrix collection ";

    tfm::media::Movie m2{};
    m2.title = "The Matrix";
    m2.year = tfm::media::ReleaseYear::create(1999U);
    m2.setName = "The Matrix Collection";

    tfm::media::Movie m3{};
    m3.title = "Standalone";
    m3.setName = "   ";

    tfm::media::Movie m4{};
    m4.title = "Alien";
    m4.year = tfm::media::ReleaseYear::create(1979U);
    m4.setName = "Alien Collection";

    tfm::media::MovieSet existing{};
    existing.id = tfm::media::MediaId{42U};
    existing.name = "The Matrix Collection";
    existing.overview = "Saved overview";

    const auto groups{
        tfm::media::MovieSetGrouper::groupMovies({m1, m2, m3, m4}, {existing})};
    ASSERT_EQ(groups.size(), 2U);
    EXPECT_EQ(groups[0].set.name, "Alien Collection");
    ASSERT_EQ(groups[0].movieIndices.size(), 1U);
    EXPECT_EQ(groups[0].movieIndices[0], 3U);

    EXPECT_EQ(groups[1].set.id.value(), 42U);
    EXPECT_EQ(groups[1].set.name, "The Matrix Collection");
    EXPECT_EQ(groups[1].set.overview, "Saved overview");
    ASSERT_EQ(groups[1].movieIndices.size(), 2U);
    EXPECT_EQ(groups[1].movieIndices[0], 1U); // 1999 before 2003
    EXPECT_EQ(groups[1].movieIndices[1], 0U);
}

TEST(MovieSetsTests, GrouperHandlesEmptyInput) {
    const auto groups{tfm::media::MovieSetGrouper::groupMovies({})};
    EXPECT_TRUE(groups.empty());
}

TEST(MovieSetsTests, ArtworkFolderLayoutsSuffixesSanitizationAndDiscovery) {
    tfm::media::MovieSet set{};
    set.name = "The Matrix Collection";
    set.externalIds.push_back({"2344", tfm::media::ExternalProvider::Tmdb, true});

    tfm::media::SetArtworkPolicy pol{};
    EXPECT_EQ(tfm::media::MovieSetArtwork::resolvePath(
                  pol, set, tfm::media::ArtworkKind::Poster, "JPG"),
              "movieset-artwork/The Matrix Collection/poster.jpg");

    pol.layout = tfm::media::SetArtworkLayout::FlatPrefixed;
    EXPECT_EQ(tfm::media::MovieSetArtwork::resolvePath(
                  pol, set, tfm::media::ArtworkKind::Fanart, ".png"),
              "movieset-artwork/The Matrix Collection-fanart.png");

    pol.layout = tfm::media::SetArtworkLayout::KodiSubfolder;
    pol.idSuffix = tfm::media::SetIdSuffix::TmdbCurly;
    EXPECT_EQ(tfm::media::MovieSetArtwork::resolvePath(
                  pol, set, tfm::media::ArtworkKind::ClearLogo, "webp"),
              "movieset-artwork/The Matrix Collection {tmdb-2344}/clearlogo.webp");

    pol.idSuffix = tfm::media::SetIdSuffix::TmdbBracket;
    EXPECT_EQ(tfm::media::MovieSetArtwork::resolvePath(
                  pol, set, tfm::media::ArtworkKind::Banner, "jpg"),
              "movieset-artwork/The Matrix Collection [tmdbid=2344]/banner.jpg");

    // Crafted non-digit TMDb ID omits suffix safely.
    tfm::media::MovieSet evil{};
    evil.name = "Foo: Bar/Baz?...  ";
    evil.externalIds.push_back({"../evil", tfm::media::ExternalProvider::Tmdb, true});
    EXPECT_EQ(tfm::media::MovieSetArtwork::resolveFolderName(
                  evil, tfm::media::SetIdSuffix::TmdbCurly),
              "Foo_ Bar_Baz_");

    // Traversal, dot-dot, invalid folder, and bad ext return empty string.
    tfm::media::MovieSet dots{};
    dots.name = "..";
    EXPECT_TRUE(tfm::media::MovieSetArtwork::resolvePath(
                    pol, dots, tfm::media::ArtworkKind::Poster, "jpg").empty());
    tfm::media::SetArtworkPolicy badPol{};
    badPol.artworkFolder = "../outside";
    EXPECT_TRUE(tfm::media::MovieSetArtwork::resolvePath(
                    badPol, set, tfm::media::ArtworkKind::Poster, "jpg").empty());
    EXPECT_TRUE(tfm::media::MovieSetArtwork::resolvePath(
                    pol, set, tfm::media::ArtworkKind::Poster, "exe").empty());

    // Local discovery finds existing assets via MockFileSystem.
    tfm::test::MockFileSystem fs{};
    const tfm::media::SetArtworkPolicy discPol{};
    ASSERT_EQ(fs.createDirs("/lib/movieset-artwork/The Matrix Collection"),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/movieset-artwork/The Matrix Collection/poster.jpg", {}),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/movieset-artwork/The Matrix Collection/fanart.png", {}),
              tfm::file::FileError::Ok);
    const auto found{tfm::media::MovieSetArtwork::discoverLocal(fs, "/lib", discPol, set)};
    ASSERT_EQ(found.size(), 2U);
    EXPECT_EQ(found[0].kind, tfm::media::ArtworkKind::Poster);
    EXPECT_EQ(found[1].kind, tfm::media::ArtworkKind::Fanart);
}

TEST(MovieSetsTests, MissingSetMovieDetectorMatchesIdsFallbackDedupsAndFilters) {
    tfm::media::Movie localById{};
    localById.title = "Renamed Matrix";
    localById.externalIds.push_back({"603", tfm::media::ExternalProvider::Tmdb, true});

    tfm::media::Movie localByTitle{};
    localByTitle.title = "The Matrix Reloaded";
    localByTitle.year = tfm::media::ReleaseYear::create(2003U);

    tfm::media::Movie c1{};
    c1.title = "The Matrix";
    c1.year = tfm::media::ReleaseYear::create(1999U);
    c1.externalIds.push_back({"603", tfm::media::ExternalProvider::Tmdb, true});

    tfm::media::Movie c2{};
    c2.title = "the matrix reloaded";
    c2.year = tfm::media::ReleaseYear::create(2003U);

    tfm::media::Movie c3{};
    c3.title = "The Matrix Revolutions";
    c3.year = tfm::media::ReleaseYear::create(2003U);
    c3.externalIds.push_back({"605", tfm::media::ExternalProvider::Tmdb, true});

    tfm::media::Movie c4Dup{c3};
    tfm::media::Movie c5Future{};
    c5Future.title = "Matrix 5";
    c5Future.year = tfm::media::ReleaseYear::create(2028U);
    c5Future.externalIds.push_back({"99999", tfm::media::ExternalProvider::Tmdb, true});

    const auto allMissing{tfm::media::MissingSetMovieDetector::detect(
        {localById, localByTitle}, {c1, c2, c3, c4Dup, c5Future})};
    ASSERT_EQ(allMissing.size(), 2U);
    EXPECT_EQ(allMissing[0].title, "The Matrix Revolutions");
    EXPECT_EQ(allMissing[1].title, "Matrix 5");

    tfm::media::MissingSetMovieOpts opts{};
    opts.includeUnreleased = false;
    opts.currentYear = 2026U;
    const auto releasedOnly{tfm::media::MissingSetMovieDetector::detect(
        {localById, localByTitle}, {c1, c2, c3, c4Dup, c5Future}, opts)};
    ASSERT_EQ(releasedOnly.size(), 1U);
    EXPECT_EQ(releasedOnly[0].title, "The Matrix Revolutions");

    EXPECT_TRUE(tfm::media::MissingSetMovieDetector::detect({}, {}).empty());
}

} // namespace
