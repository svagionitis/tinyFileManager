add_executable(TestMediaCore
    TestMediaValueObjects.cpp
    TestXmlLite.cpp
    TestNfoCodec.cpp
    TestBuiltinMediaProbe.cpp
    TestBuiltinMediaProbeEdge.cpp
    TestBuiltinMediaProbeSamples.cpp
    TestFullMediaProbing.cpp
    TestAspectRatioDetector.cpp
    TestAudioTagReader.cpp
    TestStillFrameGrabber.cpp
    TestMediaBadgeFormatter.cpp
    TestMediaInfoFormatter.cpp
    TestMediaInspectorBuilder.cpp
    TestCatalogStore.cpp
    TestFieldProvenanceStore.cpp
    TestMusicAndSongs.cpp
    TestDataSourceRegistry.cpp
    TestEpisodeOrdering.cpp
    TestHttpApiRouter.cpp
    TestMediaScanSettings.cpp
    TestMissingEpisodes.cpp
    TestMovieSets.cpp
    TestMediaLibraryIndexer.cpp
    TestLibraryWorkspace.cpp
    TestPerceptualHashZeroHeap.cpp
    TestMediaFingerprinter.cpp
    TestMediaDuplicateFinder.cpp
    TestMediaFilter.cpp
    TestBulkEditorAndBatch.cpp
    TestCatalogExporter.cpp
    TestCatalogSnapshot.cpp
    TestAppConfigAndSqliteScan.cpp
    TestModuleConfigs.cpp
    TestLiveSubtitles.cpp
    TestRichEntityFields.cpp
    TestUiViewPrefs.cpp
    TestNfoNamingPolicy.cpp
    TestPostProcessRunner.cpp
)

target_link_libraries(TestMediaCore PRIVATE
    MediaCore
    FileCore
    TestSupport
    GTest::gtest_main
)

target_compile_definitions(TestMediaCore PRIVATE
    TFM_SAMPLE_VIDEOS_DIR="${CMAKE_SOURCE_DIR}/tests/samples/videos"
)

if(TFM_HAS_SQLITE3)
    target_link_libraries(TestMediaCore PRIVATE tfm_sqlite3)
endif()

apply_compiler_flags(TestMediaCore)
enforce_zero_qt(TestMediaCore)

gtest_discover_tests(TestMediaCore)
