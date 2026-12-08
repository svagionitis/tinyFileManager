/// @file TestDataSourceRegistry.cpp
/// @brief Unit tests for MediaCore::DataSourceRegistry multi-source CRUD and persistence.
#include <vector>

#include <gtest/gtest.h>

#include "DataSourceRegistry.h"
#include "MockFileSystem.h"

namespace {

using tfm::media::DataSourceKind;
using tfm::media::DataSourceRegistry;
using tfm::media::MediaId;
using tfm::test::MockFileSystem;

TEST(TestDataSourceRegistry, ManagesMultipleSourcesFiltersAndPersistsAtomically) {
    DataSourceRegistry reg{};
    const MediaId id1{reg.addSource("/movies/4k/", DataSourceKind::Movies, "4K Movies")};
    const MediaId id2{reg.addSource("/music/flac", DataSourceKind::Music, "FLAC Library")};
    ASSERT_TRUE(id1.isValid());
    ASSERT_TRUE(id2.isValid());

    // Duplicate normalized path and empty path must be rejected.
    EXPECT_FALSE(reg.addSource("/movies/4k", DataSourceKind::Movies).isValid());
    EXPECT_FALSE(reg.addSource("", DataSourceKind::GenericFiles).isValid());

    EXPECT_EQ(reg.enabledSources().size(), 2U);
    EXPECT_EQ(reg.enabledSources(DataSourceKind::Movies).size(), 1U);

    EXPECT_TRUE(reg.setEnabled(id2, false));
    EXPECT_EQ(reg.enabledSources().size(), 1U);

    MockFileSystem fs{};
    ASSERT_EQ(reg.save(fs, "/cfg/sources.db"), tfm::file::FileError::Ok);

    DataSourceRegistry loaded{};
    ASSERT_EQ(loaded.load(fs, "/cfg/sources.db"), tfm::file::FileError::Ok);
    ASSERT_EQ(loaded.sources().size(), 2U);
    EXPECT_TRUE(loaded.sources()[0U].enabled);
    EXPECT_FALSE(loaded.sources()[1U].enabled);
    EXPECT_EQ(loaded.sources()[0U].source.rootPath, "/movies/4k");

    EXPECT_TRUE(loaded.removeSource(loaded.sources()[0U].source.id));
    EXPECT_EQ(loaded.sources().size(), 1U);
}

} // namespace
