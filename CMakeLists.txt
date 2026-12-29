cmake_minimum_required(VERSION 3.21)

project(tinyFileManager
    VERSION 0.1.0
    DESCRIPTION "Cross-platform C++17 file and media manager with scrapers and MQTT sync"
    LANGUAGES CXX C
)

# ==============================================================================
# Global C++17 & Build Defaults
# ==============================================================================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ==============================================================================
# Feature & Quality Options
# ==============================================================================
option(TFM_ENABLE_QT "Build Qt6 adapter (FileManagerQt) and Qt6 GUI (tfm-gui)" ON)
option(TFM_BUILD_APPS "Build Tier 3 applications (CLI, TUI, optional GUI)" ON)
option(TFM_BUILD_CLI "Build headless CLI client (tfm-cli)" ON)
option(TFM_BUILD_TUI "Build interactive terminal UI client (tfm-tui)" ON)
option(TFM_BUILD_SCRAPER_IMGUI "Build standalone Dear ImGui scraper UI (ScraperUiCore + optional tfm-scraper-gui)" ON)
set(TFM_FETCH_IMGUI "AUTO" CACHE STRING "Resolve/fetch Dear ImGui for ScraperImGui (AUTO, ON, OFF)")
set_property(CACHE TFM_FETCH_IMGUI PROPERTY STRINGS AUTO ON OFF)
set(TFM_IMGUI_ENABLE_IMAGES "AUTO" CACHE STRING "Enable optional image preview cache in tfm-scraper-gui (AUTO, ON, OFF)")
set_property(CACHE TFM_IMGUI_ENABLE_IMAGES PROPERTY STRINGS AUTO ON OFF)
option(TFM_BUILD_TESTS "Build automated unit and integration tests" ON)
option(TFM_ENABLE_SYNC "Enable MQTT synchronization library (SyncCore)" ON)
option(TFM_ENABLE_FFMPEG "Enable programmatic in-process FFmpeg (libav*) decoder" OFF)
option(TFM_ENABLE_GSTREAMER "Enable programmatic in-process GStreamer (appsink) decoder" OFF)
option(TFM_ENABLE_WHISPER "Enable programmatic in-process whisper.cpp ASR backend" OFF)
option(TFM_FETCH_WHISPER "Fetch and build whisper.cpp from pinned source when TFM_ENABLE_WHISPER=ON" OFF)
option(TFM_ENABLE_UCHARDET "Enable optional uchardet CJK/Arabic subtitle encoding detection" OFF)
set(TFM_ENABLE_CURL "AUTO" CACHE STRING "Enable libcurl HTTP/TLS backend for ScraperCore (AUTO, ON, OFF)")
set_property(CACHE TFM_ENABLE_CURL PROPERTY STRINGS AUTO ON OFF)
if(WIN32)
    option(TFM_ENABLE_WINHTTP "Enable native WinHTTP TLS backend for ScraperCore" ON)
else()
    option(TFM_ENABLE_WINHTTP "Enable native WinHTTP TLS backend for ScraperCore" OFF)
endif()
option(TFM_ENABLE_FUZZING "Enable libFuzzer targets (Clang only)" OFF)

option(WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(ENABLE_HARDENING "Enable security hardening compiler/linker flags" ON)
option(ENABLE_ASAN "Enable AddressSanitizer (+ LeakSanitizer on Linux)" OFF)
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(ENABLE_COVERAGE "Enable branch/MC/DC coverage instrumentation (GCC/Clang)" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerFlags)
include(Dependencies)

# ==============================================================================
# Tier 1: Core Libraries (Strictly Zero Qt)
# ==============================================================================
add_subdirectory(libs/FileCore)
add_subdirectory(libs/MediaCore)
add_subdirectory(libs/ScraperCore)
if(TFM_ENABLE_SYNC)
    add_subdirectory(libs/SyncCore)
endif()

# ==============================================================================
# Tier 3: Zero-Qt Terminal Applications
# ==============================================================================
if(TFM_BUILD_APPS AND TFM_BUILD_CLI AND TFM_ENABLE_SYNC)
    add_subdirectory(apps/cli)
endif()
if(TFM_BUILD_APPS AND TFM_BUILD_TUI AND TFM_ENABLE_SYNC)
    add_subdirectory(apps/tui)
endif()
if(TFM_BUILD_APPS AND TFM_BUILD_SCRAPER_IMGUI)
    add_subdirectory(apps/scraper-imgui)
endif()

# ==============================================================================
# Tier 2 & Tier 3: Optional Qt6 Adapter & Desktop GUI
# ==============================================================================
if(TFM_ENABLE_QT AND TFM_ENABLE_SYNC)
    add_subdirectory(libs/FileManagerQt)
    if(TFM_BUILD_APPS)
        add_subdirectory(apps/gui-qt)
    endif()
endif()

# ==============================================================================
# Packaging (Install & CPack)
# ==============================================================================
include(Packaging)

# ==============================================================================
# Testing
# ==============================================================================
if(TFM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
