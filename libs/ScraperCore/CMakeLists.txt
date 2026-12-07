add_library(ScraperCore STATIC
    FanartScraper.h
    FanartScraper.cpp
    IHttpClient.h
    ImdbScraper.h
    ImdbScraper.cpp
    IScraper.h
    JsonLite.h
    JsonLite.cpp
    MetaScraper.h
    MetaScraper.cpp
    NextEpisodeScraper.h
    NextEpisodeScraper.cpp
    OmdbScraper.h
    OmdbScraper.cpp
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
    TmdbScraper.h
    TmdbScraper.cpp
    TraktScraper.h
    TraktScraper.cpp
    TvdbScraper.h
    TvdbScraper.cpp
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
