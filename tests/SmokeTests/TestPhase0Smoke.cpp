/// @file TestPhase0Smoke.cpp
/// @brief Phase 0 smoke tests verifying CTest, MockFileSystem, ZeroHeapGuard, and SQLite3 FTS5.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#if defined(TFM_HAS_SQLITE3)
#include <sqlite3.h>
#endif

#include "FileTypes.h"
#include "MockFileSystem.h"
#include "MockHttpClient.h"
#include "MockTransport.h"
#include "ZeroHeapGuard.h"

namespace {

TEST(Phase0Smoke, MockFileSystemWriteRenameAndTraversal) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/movies/matrix"), tfm::file::FileError::Ok);

    const std::vector<std::uint8_t> payload{0x4DU, 0x4BU, 0x56U};
    ASSERT_EQ(fs.writeAtomic("/movies/matrix/movie.nfo", payload), tfm::file::FileError::Ok);
    EXPECT_TRUE(fs.exists("/movies/matrix/movie.nfo"));

    tfm::file::FileStat st{};
    ASSERT_EQ(fs.stat("/movies/matrix/movie.nfo", st), tfm::file::FileError::Ok);
    EXPECT_EQ(st.sizeBytes, 3U);
    EXPECT_FALSE(st.isDirectory);

    ASSERT_EQ(fs.renameFile("/movies/matrix/movie.nfo", "/movies/matrix/film.nfo"),
              tfm::file::FileError::Ok);
    EXPECT_FALSE(fs.exists("/movies/matrix/movie.nfo"));
    EXPECT_TRUE(fs.exists("/movies/matrix/film.nfo"));

    // Path traversal must be rejected deterministically.
    EXPECT_EQ(fs.writeAtomic("/movies/../escape.txt", payload), tfm::file::FileError::InvalidPath);
}

TEST(Phase0Smoke, MockTransportFragmentedRead) {
    tfm::test::MockTransport transport{};
    transport.feedRx({0x10U, 0x20U, 0x30U, 0x40U});
    transport.setMaxReadChunk(2U);

    std::uint8_t buf[4]{0U, 0U, 0U, 0U};
    EXPECT_EQ(transport.read(buf, 4U), 2U);
    EXPECT_EQ(buf[0], 0x10U);
    EXPECT_EQ(buf[1], 0x20U);

    EXPECT_EQ(transport.read(buf + 2U, 2U), 2U);
    EXPECT_EQ(buf[2], 0x30U);
    EXPECT_EQ(buf[3], 0x40U);
}

TEST(Phase0Smoke, MockHttpClientFixtureLookup) {
    tfm::test::MockHttpClient http{};
    tfm::test::MockHttpResponse okResp{};
    okResp.statusCode = 200U;
    okResp.body = R"({"title":"The Matrix"})";
    http.registerGet("https://api.example.test/movie/603", okResp);

    const tfm::test::MockHttpResponse hit{http.get("https://api.example.test/movie/603")};
    EXPECT_EQ(hit.statusCode, 200U);
    EXPECT_EQ(hit.body, R"({"title":"The Matrix"})");

    const tfm::test::MockHttpResponse miss{http.get("https://api.example.test/missing")};
    EXPECT_EQ(miss.statusCode, 404U);
    EXPECT_EQ(http.requests().size(), 2U);
}

TEST(Phase0Smoke, ZeroHeapGuardVerifiesFastPath) {
    if (!tfm::test::ZeroHeapGuard::isSupported()) {
        GTEST_SKIP() << "ZeroHeapGuard disabled under sanitizer build.";
    }

    {
        const tfm::test::ZeroHeapGuard guard{};
        const std::string_view label{tfm::file::fileErrorName(tfm::file::FileError::NotFound)};
        EXPECT_EQ(label, "NotFound");
        EXPECT_EQ(guard.allocCount(), 0U);
    }

    {
        const tfm::test::ZeroHeapGuard guard{};
        std::vector<std::uint8_t> heapBuf{};
        heapBuf.reserve(64U);
        EXPECT_GT(guard.allocCount(), 0U);
    }
}

#if defined(TFM_HAS_SQLITE3)
TEST(Phase0Smoke, SqliteFts5InMemoryQuery) {
    sqlite3* db{nullptr};
    ASSERT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    ASSERT_NE(db, nullptr);

    const char* const createSql{"CREATE VIRTUAL TABLE movies_fts USING fts5(title);"};
    ASSERT_EQ(sqlite3_exec(db, createSql, nullptr, nullptr, nullptr), SQLITE_OK);

    const char* const insertSql{"INSERT INTO movies_fts(title) VALUES ('The Matrix');"};
    ASSERT_EQ(sqlite3_exec(db, insertSql, nullptr, nullptr, nullptr), SQLITE_OK);

    sqlite3_stmt* stmt{nullptr};
    const char* const querySql{"SELECT title FROM movies_fts WHERE movies_fts MATCH 'Matrix';"};
    ASSERT_EQ(sqlite3_prepare_v2(db, querySql, -1, &stmt, nullptr), SQLITE_OK);
    ASSERT_EQ(sqlite3_step(stmt), SQLITE_ROW);

    const unsigned char* const text{sqlite3_column_text(stmt, 0)};
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(text)), "The Matrix");

    sqlite3_finalize(stmt);
    sqlite3_close(db);
}
#endif

} // namespace
