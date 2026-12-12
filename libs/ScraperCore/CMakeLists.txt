add_library(ScraperCore STATIC
    ArtworkDownloader.h
    ArtworkDownloader.cpp
    DiscogsScraper.h
    DiscogsScraper.cpp
    FanartScraper.h
    FanartScraper.cpp
    IHttpClient.h
    ImdbScraper.h
    ImdbScraper.cpp
    IScraper.h
    JsonLite.h
    JsonLite.cpp
    LastFmScraper.h
    LastFmScraper.cpp
    MetaScraper.h
    MetaScraper.cpp
    MusicBrainzScraper.h
    MusicBrainzScraper.cpp
    NextEpisodeScraper.h
    NextEpisodeScraper.cpp
    OmdbScraper.h
    OmdbScraper.cpp
    OpenSubtitlesHash.h
    OpenSubtitlesHash.cpp
    OpenSubtitlesScraper.h
    OpenSubtitlesScraper.cpp
    RateLimiter.h
    RateLimiter.cpp
    ResponseCache.h
    ResponseCache.cpp
    RottenTomatoesScraper.h
    RottenTomatoesScraper.cpp
    ScraperRegistry.h
    ScraperRegistry.cpp
    ScraperTypes.h
    ScraperUtils.h
    ScraperUtils.cpp
    ScraperValueObjects.h
    ScraperValueObjects.cpp
    SubtitleDownloader.h
    SubtitleDownloader.cpp
    TheAudioDbScraper.h
    TheAudioDbScraper.cpp
    TmdbScraper.h
    TmdbScraper.cpp
    TraktScraper.h
    TraktScraper.cpp
    TvdbScraper.h
    TvdbScraper.cpp
    WikidataScraper.h
    WikidataScraper.cpp
    WikipediaScraper.h
    WikipediaScraper.cpp
)

target_include_directories(ScraperCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ScraperCore PUBLIC
    MediaCore
    FileCore
    Threads::Threads
)

apply_compiler_flags(ScraperCore)
enforce_zero_qt(ScraperCore)
