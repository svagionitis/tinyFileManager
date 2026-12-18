add_library(TuiCore STATIC
    Color.h
    UtfSymbols.h
    ITerminal.h
    NativeTerminal.h
    NativeTerminal.cpp
    VirtualScreen.h
    VirtualScreen.cpp
    TuiTypes.h
    TuiState.h
    TuiState.cpp
    TuiRenderer.h
    TuiRenderer.cpp
    TuiWorkspace.h
    TuiWorkspace.cpp
    TuiApp.h
    TuiApp.cpp
)

target_include_directories(TuiCore
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(TuiCore
    PUBLIC
        FileCore
        MediaCore
        ScraperCore
        SyncCore
)

apply_compiler_flags(TuiCore)
enforce_zero_qt(TuiCore)

add_executable(tfm-tui
    main.cpp
)

target_link_libraries(tfm-tui
    PRIVATE
        TuiCore
)

apply_compiler_flags(tfm-tui)
enforce_zero_qt(tfm-tui)
