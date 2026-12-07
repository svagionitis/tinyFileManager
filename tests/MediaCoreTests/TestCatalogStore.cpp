/// @file TestCatalogStore.cpp
/// @brief CRUD, constraint, and search tests for MemoryCatalogStore and SqliteCatalogStore.

#include <vector>

#include <gtest/gtest.h>

#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MemoryCatalogStore.h"
#include "SqliteCatalogStore.h"

namespace {

void verifyCatalogContract(tfm::media::ICatalogStore& store) {
    EXPECT_GE(store.schemaVersion(), 1U);

    tfm::media::DataSource src{};
    src.name = "Movies";
    src.rootPath = "/media/movies";
    src.kind = tfm::media::DataSourceKind::Movies;
    ASSERT_EQ(store.upsertSource(src), tfm::media::CatalogError::Ok);
    EXPECT_TRUE(src.id.isValid());

    std::vector<tfm::media::DataSource> sources{};
    ASSERT_EQ(store.listSources(sources), tfm::media::CatalogError::Ok);
    ASSERT_EQ(sources.size(), 1U);
    EXPECT_EQ(sources[0].name, "Movies");

    tfm::media::Movie m1{};
    m1.sourceId = src.id;
    m1.title = "The Matrix";
    m1.plot = "A hacker learns the truth about reality.";
    m1.year = tfm::media::ReleaseYear::create(1999U);
    ASSERT_EQ(store.upsertMovie(m1), tfm::media::CatalogError::Ok);
    EXPECT_TRUE(m1.id.isValid());

    tfm::media::Movie fetched{};
    ASSERT_EQ(store.findMovie(m1.id, fetched), tfm::media::CatalogError::Ok);
    EXPECT_EQ(fetched.title, "The Matrix");

    std::vector<tfm::media::Movie> hits{};
    ASSERT_EQ(store.searchMovies("Matrix", hits), tfm::media::CatalogError::Ok);
    ASSERT_EQ(hits.size(), 1U);

    ASSERT_EQ(store.removeMovie(m1.id), tfm::media::CatalogError::Ok);
    EXPECT_EQ(store.findMovie(m1.id, fetched), tfm::media::CatalogError::NotFound);

    // Episode must fail foreign-key constraint when show does not exist.
    tfm::media::Episode orphan{};
    orphan.showId = tfm::media::MediaId{9999U};
    orphan.seasonNumber = 1U;
    orphan.episodeNumber = 1U;
    orphan.title = "Pilot";
    EXPECT_EQ(store.upsertEpisode(orphan), tfm::media::CatalogError::ConstraintViolation);

    tfm::media::TvShow show{};
    show.sourceId = src.id;
    show.title = "Breaking Bad";
    ASSERT_EQ(store.upsertTvShow(show), tfm::media::CatalogError::Ok);

    orphan.showId = show.id;
    ASSERT_EQ(store.upsertEpisode(orphan), tfm::media::CatalogError::Ok);

    std::vector<tfm::media::Episode> eps{};
    ASSERT_EQ(store.listEpisodes(show.id, eps), tfm::media::CatalogError::Ok);
    ASSERT_EQ(eps.size(), 1U);
    EXPECT_EQ(eps[0].title, "Pilot");
}

TEST(CatalogStoreTests, MemoryCatalogStorePassesFullContract) {
    tfm::media::MemoryCatalogStore store{};
    verifyCatalogContract(store);
}

#if defined(TFM_HAS_SQLITE3)
TEST(CatalogStoreTests, SqliteCatalogStorePassesFullContract) {
    tfm::media::SqliteCatalogStore store{};
    ASSERT_EQ(store.open(":memory:"), tfm::media::CatalogError::Ok);
    verifyCatalogContract(store);
}
#endif

} // namespace
