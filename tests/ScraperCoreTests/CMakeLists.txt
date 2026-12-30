add_executable(TestScraperCore
    TestScraperValueObjects.cpp
    TestHttpClient.cpp
    TestScraperConfig.cpp
    TestScraperDoctor.cpp
    TestScraperSecurity.cpp
    TestSecretStore.cpp
    TestKodiRpcClient.cpp
    TestRateLimiterAndCache.cpp
    TestPersistentResponseCache.cpp
    TestProviders.cpp
    TestMetaScraper.cpp
    TestMediaServerRefresh.cpp
    TestMusicScrapers.cpp
    TestWikidataScraper.cpp
    TestSubtitleDownloader.cpp
    TestEncodingAndArchives.cpp
    TestArtworkDownloader.cpp
    TestMatchingQuality.cpp
    TestNetNewCapabilities.cpp
    TestBatchRetryRunner.cpp
    TestZipInflate.cpp
    TestSevenZDecode.cpp
    TestAdditionalScrapers.cpp
    TestScrapeMatch.cpp
    TestTraktSync.cpp
    TestActorThumbCache.cpp
)

target_link_libraries(TestScraperCore PRIVATE
    ScraperCore
    MediaCore
    FileCore
    TestSupport
    GTest::gtest_main
)

apply_compiler_flags(TestScraperCore)
enforce_zero_qt(TestScraperCore)

gtest_discover_tests(TestScraperCore)
