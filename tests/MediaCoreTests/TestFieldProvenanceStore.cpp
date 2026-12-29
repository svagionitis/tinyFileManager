/// @file TestFieldProvenanceStore.cpp
/// @brief Edge-case unit tests for MemoryCatalogStore and SqliteCatalogStore field_provenance.
#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "FieldProvenance.h"
#include "ICatalogStore.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MemoryCatalogStore.h"
#include "SqliteCatalogStore.h"

namespace {

using namespace tfm::media;

void runProvenanceContractSuite(ICatalogStore& store) {
    DataSource src{};
    src.name = "Movies";
    src.rootPath = "/movies";
    src.kind = DataSourceKind::Movies;
    ASSERT_EQ(store.upsertSource(src), CatalogError::Ok);

    Movie m{};
    m.sourceId = src.id;
    m.title = "The Matrix";
    ASSERT_EQ(store.upsertMovie(m), CatalogError::Ok);

    Song s{};
    s.sourceId = src.id;
    s.title = "Track One";
    ASSERT_EQ(store.upsertSong(s), CatalogError::Ok);

    // Invalid entityId (0) rejected.
    FieldProvenanceMap out{};
    EXPECT_EQ(store.loadProvenance(ProvenanceTarget::Movie, MediaId{}, out),
              CatalogError::ConstraintViolation);
    EXPECT_EQ(store.saveProvenance(ProvenanceTarget::Movie, MediaId{}, out),
              CatalogError::ConstraintViolation);
    EXPECT_EQ(store.clearProvenance(ProvenanceTarget::Movie, MediaId{}),
              CatalogError::ConstraintViolation);

    // Absent entity returns empty map.
    ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Movie, m.id, out), CatalogError::Ok);
    EXPECT_TRUE(out.empty());

    // Save + load round-trip with manual lock and SQL-injection-like key.
    const std::string evilKey{"plot'; DROP TABLE field_provenance; --"};
    FieldProvenanceMap prov{};
    prov[evilKey] = FieldOrigin{"manual", 1000, true};
    prov["ratings"] = FieldOrigin{"tmdb", 2000, false};
    ASSERT_EQ(store.saveProvenance(ProvenanceTarget::Movie, m.id, prov), CatalogError::Ok);

    ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Movie, m.id, out), CatalogError::Ok);
    ASSERT_EQ(out.size(), 2U);
    EXPECT_TRUE(isFieldManual(out, evilKey));
    EXPECT_EQ(out.at(evilKey).providerId, "manual");
    EXPECT_EQ(out.at(evilKey).updatedAtMs, 1000);
    EXPECT_FALSE(isFieldManual(out, "ratings"));
    EXPECT_EQ(out.at("ratings").providerId, "tmdb");
    EXPECT_EQ(out.at("ratings").updatedAtMs, 2000);

    // Kind isolation: same numeric ID under TvShow is independent.
    FieldProvenanceMap tvProv{};
    tvProv["title"] = FieldOrigin{"tvdb", 3000, false};
    ASSERT_EQ(store.saveProvenance(ProvenanceTarget::TvShow, m.id, tvProv), CatalogError::Ok);
    ASSERT_EQ(store.clearProvenance(ProvenanceTarget::TvShow, m.id), CatalogError::Ok);
    ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Movie, m.id, out), CatalogError::Ok);
    EXPECT_EQ(out.size(), 2U);

    // Oversized map (> kMaxProvenanceEntries) rejected without clobbering existing rows.
    FieldProvenanceMap tooMany{};
    for (std::size_t i{0U}; i <= kMaxProvenanceEntries; ++i) {
        tooMany["f" + std::to_string(i)] = FieldOrigin{"tmdb", 5000, false};
    }
    EXPECT_EQ(store.saveProvenance(ProvenanceTarget::Movie, m.id, tooMany),
              CatalogError::ConstraintViolation);
    ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Movie, m.id, out), CatalogError::Ok);
    EXPECT_EQ(out.size(), 2U);

    // Empty / oversized / NUL key or provider rejected.
    FieldProvenanceMap badKey{};
    badKey[""] = FieldOrigin{"tmdb", 1, false};
    EXPECT_EQ(store.saveProvenance(ProvenanceTarget::Movie, m.id, badKey),
              CatalogError::ConstraintViolation);
    FieldProvenanceMap longKey{};
    longKey[std::string(65U, 'k')] = FieldOrigin{"tmdb", 1, false};
    EXPECT_EQ(store.saveProvenance(ProvenanceTarget::Movie, m.id, longKey),
              CatalogError::ConstraintViolation);
    FieldProvenanceMap nulProv{};
    nulProv["plot"] = FieldOrigin{std::string{"a\0b", 3U}, 1, false};
    EXPECT_EQ(store.saveProvenance(ProvenanceTarget::Movie, m.id, nulProv),
              CatalogError::ConstraintViolation);

    // Entity delete clears provenance rows.
    ASSERT_EQ(store.removeMovie(m.id), CatalogError::Ok);
    ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Movie, m.id, out), CatalogError::Ok);
    EXPECT_TRUE(out.empty());

    ASSERT_EQ(store.saveProvenance(ProvenanceTarget::Song, s.id, tvProv), CatalogError::Ok);
    ASSERT_EQ(store.removeSong(s.id), CatalogError::Ok);
    ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Song, s.id, out), CatalogError::Ok);
    EXPECT_TRUE(out.empty());
}

TEST(FieldProvenanceStoreTest, MemoryCatalogStoreContract) {
    MemoryCatalogStore store{};
    runProvenanceContractSuite(store);
}

#if defined(TFM_HAS_SQLITE3)
TEST(FieldProvenanceStoreTest, SqliteCatalogStoreContractAndReopen) {
    const auto nowTick{std::chrono::steady_clock::now().time_since_epoch().count()};
    const std::filesystem::path tmpDir{
        std::filesystem::temp_directory_path() /
        ("tfm_prov_store_test_" + std::to_string(nowTick))};
    std::filesystem::create_directories(tmpDir);
    const std::string dbPath{(tmpDir / "catalog.sqlite").string()};

    {
        SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dbPath), CatalogError::Ok);
        runProvenanceContractSuite(store);
    }

    // Verify persistence across close & reopen.
    MediaId movieId{};
    {
        SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dbPath), CatalogError::Ok);
        DataSource src{};
        src.name = "M2";
        src.rootPath = "/m2";
        src.kind = DataSourceKind::Movies;
        ASSERT_EQ(store.upsertSource(src), CatalogError::Ok);
        Movie m{};
        m.sourceId = src.id;
        m.title = "Arrival";
        ASSERT_EQ(store.upsertMovie(m), CatalogError::Ok);
        movieId = m.id;

        FieldProvenanceMap prov{};
        markFieldManual(prov, "plot", 10000);
        prov["title"] = FieldOrigin{"imdb", 20000, false};
        ASSERT_EQ(store.saveProvenance(ProvenanceTarget::Movie, movieId, prov), CatalogError::Ok);
    }
    {
        SqliteCatalogStore store{};
        ASSERT_EQ(store.open(dbPath), CatalogError::Ok);
        FieldProvenanceMap loaded{};
        ASSERT_EQ(store.loadProvenance(ProvenanceTarget::Movie, movieId, loaded), CatalogError::Ok);
        ASSERT_EQ(loaded.size(), 2U);
        EXPECT_TRUE(isFieldManual(loaded, "plot"));
        EXPECT_FALSE(isFieldFresh(loaded, "title", 50000, 10000));
        EXPECT_TRUE(isFieldFresh(loaded, "title", 25000, 10000));
    }

    std::error_code ec{};
    std::filesystem::remove_all(tmpDir, ec);
}
#endif

} // namespace
