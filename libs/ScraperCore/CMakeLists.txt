add_library(ScraperCore STATIC
    AniDbScraper.h
    AniDbScraper.cpp
    AniListScraper.h
    AniListScraper.cpp
    ArtworkDownloader.h
    ArtworkDownloader.cpp
    BatchRetryQueue.h
    BatchRetryQueue.cpp
    BatchRetryRunner.h
    BatchRetryRunner.cpp
    ActorThumbCache.h
    ActorThumbCache.cpp
    BsPlayerScraper.h
    BsPlayerScraper.cpp
    DeezerScraper.h
    DeezerScraper.cpp
    DiscogsScraper.h
    DiscogsScraper.cpp
    FanartScraper.h
    FanartScraper.cpp
    GestdownScraper.h
    GestdownScraper.cpp
    HdTrailersScraper.h
    HdTrailersScraper.cpp
    HttpClientConfig.h
    HttpClientFactory.cpp
    HttpClientUtils.h
    HttpClientUtils.cpp
    IHttpClient.h
    IResponseCacheStore.h
    ISecretStore.h
    NullHttpClient.h
    OsSecretStore.h
    OsSecretStore.cpp
    ImdbScraper.h
    ImdbScraper.cpp
    IScraper.h
    ItunesScraper.h
    ItunesScraper.cpp
    JimakuScraper.h
    JimakuScraper.cpp
    KodiRpcClient.h
    KodiRpcClient.cpp
    LastFmScraper.h
    LastFmScraper.cpp
    MalScraper.h
    MalScraper.cpp
    MatchPinStore.h
    MatchPinStore.cpp
    MdbListScraper.h
    MdbListScraper.cpp
    MediaServerRefresh.h
    MediaServerRefresh.cpp
    MetadataMerge.h
    MetadataMerge.cpp
    MetaScraper.h
    MetaScraper.cpp
    MpdbScraper.h
    MpdbScraper.cpp
    MusicBrainzScraper.h
    MusicBrainzScraper.cpp
    NextEpisodeScraper.h
    NextEpisodeScraper.cpp
    OfdbScraper.h
    OfdbScraper.cpp
    OmdbScraper.h
    OmdbScraper.cpp
    OpenSubtitlesHash.h
    OpenSubtitlesHash.cpp
    OpenSubtitlesScraper.h
    OpenSubtitlesScraper.cpp
    PodnapisiScraper.h
    PodnapisiScraper.cpp
    RateLimiter.h
    RateLimiter.cpp
    ResponseCache.h
    ResponseCache.cpp
    SqliteResponseCacheStore.h
    SqliteResponseCacheStore.cpp
    RottenTomatoesScraper.h
    RottenTomatoesScraper.cpp
    ScrapeMatchSession.h
    ScrapeMatchSession.cpp
    ScraperConfigSchema.h
    ScraperConfigSchema.cpp
    ScraperConfigStore.h
    ScraperConfigStore.cpp
    ScraperDoctor.h
    ScraperDoctor.cpp
    ScraperRegistry.h
    ScraperRegistry.cpp
    ScraperTypes.h
    ScraperUtils.h
    ScraperUtils.cpp
    ScraperValueObjects.h
    ScraperValueObjects.cpp
    SevenZDecode.h
    SevenZDecode.cpp
    SubdlScraper.h
    SubdlScraper.cpp
    SubSourceScraper.h
    SubSourceScraper.cpp
    SubtitleArchive.h
    SubtitleArchive.cpp
    SubtitleDownloader.h
    SubtitleDownloader.cpp
    SubtitleEncoding.h
    SubtitleEncoding.cpp
    TheAudioDbScraper.h
    TheAudioDbScraper.cpp
    TmdbScraper.h
    TmdbScraper.cpp
    TraktScraper.h
    TraktScraper.cpp
    TraktAuth.h
    TraktAuth.cpp
    TraktSyncClient.h
    TraktSyncClient.cpp
    TvdbScraper.h
    TvdbScraper.cpp
    TvMazeScraper.h
    TvMazeScraper.cpp
    WikidataScraper.h
    WikidataScraper.cpp
    WikipediaScraper.h
    WikipediaScraper.cpp
    YifySubtitlesScraper.h
    YifySubtitlesScraper.cpp
    ZipInflate.h
    ZipInflate.cpp
)

target_include_directories(ScraperCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ScraperCore PUBLIC
    MediaCore
    FileCore
    Threads::Threads
)

target_link_libraries(ScraperCore PRIVATE
    tfm_sqlite3
)

if(TFM_HAS_LZMASDK)
    target_link_libraries(ScraperCore PRIVATE tfm_lzmasdk)
    target_compile_definitions(ScraperCore PRIVATE TFM_HAS_LZMASDK=1)
endif()

if(TFM_HAS_CURL)
    target_sources(ScraperCore PRIVATE
        CurlHttpClient.h
        CurlHttpClient.cpp
    )
    target_compile_definitions(ScraperCore PRIVATE TFM_HAS_CURL=1)
    target_link_libraries(ScraperCore PRIVATE TFM::CURL)
endif()

if(TFM_HAS_UCHARDET)
    target_compile_definitions(ScraperCore PRIVATE TFM_HAS_UCHARDET=1)
    target_link_libraries(ScraperCore PRIVATE TFM::Uchardet)
endif()

if(WIN32)
    target_link_libraries(ScraperCore PRIVATE advapi32 ws2_32)
    if(TFM_ENABLE_WINHTTP)
        target_sources(ScraperCore PRIVATE
            WinHttpClient.h
            WinHttpClient.cpp
        )
        target_compile_definitions(ScraperCore PRIVATE TFM_HAS_WINHTTP=1)
        target_link_libraries(ScraperCore PRIVATE winhttp)
    endif()
endif()

apply_compiler_flags(ScraperCore)
enforce_zero_qt(ScraperCore)
