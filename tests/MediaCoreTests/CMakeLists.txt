add_executable(TestMediaCore
    TestMediaValueObjects.cpp
    TestNfoCodec.cpp
    TestBuiltinMediaProbe.cpp
    TestMediaBadgeFormatter.cpp
    TestCatalogStore.cpp
    TestMusicAndSongs.cpp
    TestDataSourceRegistry.cpp
    TestMediaScanSettings.cpp
    TestMediaLibraryIndexer.cpp
    TestPerceptualHashZeroHeap.cpp
    TestMediaFingerprinter.cpp
    TestMediaDuplicateFinder.cpp
    TestMediaFilter.cpp
    TestBulkEditorAndBatch.cpp
    TestCatalogExporter.cpp
    TestLiveSubtitles.cpp
)

target_link_libraries(TestMediaCore PRIVATE
    MediaCore
    FileCore
    TestSupport
    GTest::gtest_main
)

apply_compiler_flags(TestMediaCore)
enforce_zero_qt(TestMediaCore)

gtest_discover_tests(TestMediaCore)
