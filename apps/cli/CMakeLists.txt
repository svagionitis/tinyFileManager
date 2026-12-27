add_library(CliCore STATIC
    CliTypes.h
    CliParser.h
    CliParser.cpp
    CliOutput.h
    CliOutput.cpp
    CliApp.h
    CliAppHelpers.h
    CliApp.cpp
    CliAppMedia.cpp
    CliAppCatalog.cpp
    CliAppSync.cpp
    CliAppScrape.cpp
    CliAppApi.cpp
)

target_include_directories(CliCore
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(CliCore
    PUBLIC
        FileCore
        MediaCore
        ScraperCore
        SyncCore
)

apply_compiler_flags(CliCore)
enforce_zero_qt(CliCore)

add_executable(tfm-cli
    main.cpp
)

target_link_libraries(tfm-cli
    PRIVATE
        CliCore
)

apply_compiler_flags(tfm-cli)
enforce_zero_qt(tfm-cli)
