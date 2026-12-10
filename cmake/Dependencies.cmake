# ==============================================================================
# Dependencies.cmake — Minimal External Dependency Resolution
# ==============================================================================

find_package(Threads REQUIRED)

# 1. Vendored SQLite3 Amalgamation (or system SQLite3 fallback)
add_subdirectory(third_party/sqlite3)

# 2. GoogleTest (only when tests are enabled)
if(TFM_BUILD_TESTS)
    find_package(GTest QUIET)
    if(NOT GTest_FOUND)
        include(FetchContent)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(googletest)
    endif()
    include(GoogleTest)
endif()

# 3. Optional Qt6 (strictly isolated to Tier 2/3 when TFM_ENABLE_QT=ON)
if(TFM_ENABLE_QT)
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test)
endif()

# 4. Optional Programmatic Media Decoders (Tier 1 MediaCore opt-in)
if(TFM_ENABLE_FFMPEG OR TFM_ENABLE_GSTREAMER)
    find_package(PkgConfig REQUIRED)
endif()

if(TFM_ENABLE_FFMPEG)
    pkg_check_modules(TFM_FFMPEG REQUIRED IMPORTED_TARGET
        libavformat
        libavcodec
        libavutil
        libswscale
        libswresample
    )
endif()

if(TFM_ENABLE_GSTREAMER)
    pkg_check_modules(TFM_GSTREAMER REQUIRED IMPORTED_TARGET
        gstreamer-1.0
        gstreamer-app-1.0
    )
endif()

if(TFM_ENABLE_WHISPER)
    find_package(whisper CONFIG REQUIRED)
endif()
