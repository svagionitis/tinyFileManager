# ==============================================================================
# Dependencies.cmake — Minimal Cross-Platform External Dependency Resolution
# ==============================================================================

find_package(Threads REQUIRED)

# 1. Vendored SQLite3 Amalgamation (or system / vcpkg SQLite3 fallback)
add_subdirectory(third_party/sqlite3)

# 1b. Vendored LZMA SDK .7z Decoder (Public Domain, Zero External Dependencies)
add_subdirectory(third_party/lzmasdk)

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
    find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test OPTIONAL_COMPONENTS Svg)
endif()

# 4. Optional Programmatic Media Decoders & ASR (Tier 1 MediaCore opt-in)
if(TFM_ENABLE_FFMPEG OR TFM_ENABLE_GSTREAMER)
    find_package(PkgConfig QUIET)
endif()

# --- 4a. FFmpeg (libav*) -> normalized TFM::FFmpeg ---
if(TFM_ENABLE_FFMPEG)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(TFM_FFMPEG QUIET IMPORTED_TARGET
            libavformat
            libavcodec
            libavutil
            libswscale
            libswresample
        )
    endif()

    if(TARGET PkgConfig::TFM_FFMPEG)
        add_library(TFM::FFmpeg ALIAS PkgConfig::TFM_FFMPEG)
    else()
        # Windows MSVC / SDK prefix fallback (zero pkg-config required)
        set(_ffmpeg_hints "")
        if(DEFINED FFMPEG_ROOT)
            list(APPEND _ffmpeg_hints "${FFMPEG_ROOT}")
        elseif(DEFINED ENV{FFMPEG_ROOT})
            list(APPEND _ffmpeg_hints "$ENV{FFMPEG_ROOT}")
        endif()

        find_path(TFM_FFMPEG_INCLUDE_DIR
            NAMES libavformat/avformat.h
            HINTS ${_ffmpeg_hints}
            PATH_SUFFIXES include
        )
        find_library(TFM_AVFORMAT_LIB NAMES avformat HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib lib/x64)
        find_library(TFM_AVCODEC_LIB NAMES avcodec HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib lib/x64)
        find_library(TFM_AVUTIL_LIB NAMES avutil HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib lib/x64)
        find_library(TFM_SWSCALE_LIB NAMES swscale HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib lib/x64)
        find_library(TFM_SWRESAMPLE_LIB NAMES swresample HINTS ${_ffmpeg_hints} PATH_SUFFIXES lib lib/x64)

        if(TFM_FFMPEG_INCLUDE_DIR AND TFM_AVFORMAT_LIB AND TFM_AVCODEC_LIB AND
           TFM_AVUTIL_LIB AND TFM_SWSCALE_LIB AND TFM_SWRESAMPLE_LIB)
            add_library(TFM::FFmpeg INTERFACE IMPORTED)
            set_target_properties(TFM::FFmpeg PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${TFM_FFMPEG_INCLUDE_DIR}"
                INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${TFM_FFMPEG_INCLUDE_DIR}"
                INTERFACE_LINK_LIBRARIES "${TFM_AVFORMAT_LIB};${TFM_AVCODEC_LIB};${TFM_AVUTIL_LIB};${TFM_SWSCALE_LIB};${TFM_SWRESAMPLE_LIB}"
            )
        else()
            message(FATAL_ERROR
                "TFM_ENABLE_FFMPEG=ON but FFmpeg dev libraries were not found.\n"
                "  Ubuntu:  ./scripts/install_deps_ubuntu.sh --ffmpeg\n"
                "  Windows: .\\scripts\\Install-Deps.ps1 -Ffmpeg (or set -DFFMPEG_ROOT=<sdk> / vcpkg feature 'ffmpeg')"
            )
        endif()
    endif()
endif()

# --- 4b. GStreamer (gstreamer-1.0 + appsink) -> normalized TFM::GStreamer ---
if(TFM_ENABLE_GSTREAMER)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(TFM_GSTREAMER QUIET IMPORTED_TARGET
            gstreamer-1.0
            gstreamer-app-1.0
            gstreamer-pbutils-1.0
        )
    endif()

    if(TARGET PkgConfig::TFM_GSTREAMER)
        add_library(TFM::GStreamer ALIAS PkgConfig::TFM_GSTREAMER)
    else()
        # Windows GStreamer MSVC x86_64 SDK / custom prefix fallback
        set(_gst_hints "")
        if(DEFINED GSTREAMER_ROOT)
            list(APPEND _gst_hints "${GSTREAMER_ROOT}")
        elseif(DEFINED ENV{GSTREAMER_1_0_ROOT_MSVC_X86_64})
            list(APPEND _gst_hints "$ENV{GSTREAMER_1_0_ROOT_MSVC_X86_64}")
        elseif(DEFINED ENV{GSTREAMER_ROOT})
            list(APPEND _gst_hints "$ENV{GSTREAMER_ROOT}")
        endif()

        find_path(TFM_GST_INCLUDE_DIR
            NAMES gst/gst.h
            HINTS ${_gst_hints}
            PATH_SUFFIXES include/gstreamer-1.0 include
        )
        find_path(TFM_GLIB_INCLUDE_DIR
            NAMES glib.h
            HINTS ${_gst_hints}
            PATH_SUFFIXES include/glib-2.0 include
        )
        find_path(TFM_GLIBCONFIG_INCLUDE_DIR
            NAMES glibconfig.h
            HINTS ${_gst_hints}
            PATH_SUFFIXES lib/glib-2.0/include include/glib-2.0 include
        )
        find_library(TFM_GST_LIB NAMES gstreamer-1.0 HINTS ${_gst_hints} PATH_SUFFIXES lib)
        find_library(TFM_GSTAPP_LIB NAMES gstapp-1.0 HINTS ${_gst_hints} PATH_SUFFIXES lib)
        find_library(TFM_GSTPBUTILS_LIB NAMES gstpbutils-1.0 HINTS ${_gst_hints} PATH_SUFFIXES lib)
        find_library(TFM_GOBJECT_LIB NAMES gobject-2.0 HINTS ${_gst_hints} PATH_SUFFIXES lib)
        find_library(TFM_GLIB_LIB NAMES glib-2.0 HINTS ${_gst_hints} PATH_SUFFIXES lib)

        if(TFM_GST_INCLUDE_DIR AND TFM_GLIB_INCLUDE_DIR AND TFM_GLIBCONFIG_INCLUDE_DIR AND
           TFM_GST_LIB AND TFM_GSTAPP_LIB AND TFM_GSTPBUTILS_LIB AND TFM_GOBJECT_LIB AND TFM_GLIB_LIB)
            set(_gst_incs "${TFM_GST_INCLUDE_DIR};${TFM_GLIB_INCLUDE_DIR};${TFM_GLIBCONFIG_INCLUDE_DIR}")
            add_library(TFM::GStreamer INTERFACE IMPORTED)
            set_target_properties(TFM::GStreamer PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${_gst_incs}"
                INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_gst_incs}"
                INTERFACE_LINK_LIBRARIES "${TFM_GST_LIB};${TFM_GSTAPP_LIB};${TFM_GSTPBUTILS_LIB};${TFM_GOBJECT_LIB};${TFM_GLIB_LIB}"
            )
        else()
            message(FATAL_ERROR
                "TFM_ENABLE_GSTREAMER=ON but GStreamer dev libraries were not found.\n"
                "  Ubuntu:  ./scripts/install_deps_ubuntu.sh --gstreamer\n"
                "  Windows: .\\scripts\\Install-Deps.ps1 -GStreamer (or set GSTREAMER_1_0_ROOT_MSVC_X86_64)"
            )
        endif()
    endif()
endif()

# --- 4c. Whisper (whisper.cpp C-API) -> normalized TFM::Whisper ---
if(TFM_ENABLE_WHISPER)
    find_package(whisper CONFIG QUIET)
    if(NOT TARGET whisper AND TFM_FETCH_WHISPER)
        include(FetchContent)
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
        set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            whisper
            URL https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.7.5.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(whisper)
    endif()

    if(TARGET whisper)
        add_library(TFM::Whisper ALIAS whisper)
    else()
        message(FATAL_ERROR
            "TFM_ENABLE_WHISPER=ON but whisper.cpp was not found.\n"
            "  Pass -DTFM_FETCH_WHISPER=ON to build from source automatically, or run:\n"
            "  Ubuntu:  ./scripts/install_deps_ubuntu.sh --whisper\n"
            "  Windows: .\\scripts\\Install-Deps.ps1 -Whisper (or vcpkg feature 'whisper')"
        )
    endif()
endif()

# 5. Optional libcurl HTTP/TLS backend for ScraperCore (AUTO, ON, OFF)
set(TFM_HAS_CURL OFF)
string(TOUPPER "${TFM_ENABLE_CURL}" _tfm_curl_mode)
if(_tfm_curl_mode STREQUAL "AUTO" OR _tfm_curl_mode STREQUAL "ON")
    find_package(CURL QUIET)
    if(CURL_FOUND)
        set(TFM_HAS_CURL ON)
        if(NOT TARGET TFM::CURL)
            add_library(TFM::CURL INTERFACE IMPORTED)
            if(TARGET CURL::libcurl)
                # Use INTERFACE link rather than ALIAS because vcpkg defines CURL::libcurl as an ALIAS.
                target_link_libraries(TFM::CURL INTERFACE CURL::libcurl)
            else()
                set_target_properties(TFM::CURL PROPERTIES
                    INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${CURL_INCLUDE_DIRS}"
                )
                # target_link_libraries accepts optimized/debug keywords from FindCURL on Windows/vcpkg.
                target_link_libraries(TFM::CURL INTERFACE ${CURL_LIBRARIES})
            endif()
        endif()
        message(STATUS "ScraperCore HTTP backend: libcurl ${CURL_VERSION_STRING} enabled")
    elseif(_tfm_curl_mode STREQUAL "ON")
        message(FATAL_ERROR
            "TFM_ENABLE_CURL=ON but libcurl development files were not found.\n"
            "  Ubuntu:  sudo apt-get install libcurl4-openssl-dev\n"
            "  Windows: vcpkg install curl (or pass -DTFM_ENABLE_CURL=OFF to use WinHTTP)"
        )
    else()
        message(STATUS "ScraperCore HTTP backend: libcurl not found (falling back)")
    endif()
elseif(_tfm_curl_mode STREQUAL "OFF")
    message(STATUS "ScraperCore HTTP backend: libcurl disabled by TFM_ENABLE_CURL=OFF")
else()
    message(FATAL_ERROR "Invalid TFM_ENABLE_CURL='${TFM_ENABLE_CURL}'. Expected AUTO, ON, or OFF.")
endif()

# 6. Optional uchardet statistical subtitle encoding detection
set(TFM_HAS_UCHARDET OFF)
if(TFM_ENABLE_UCHARDET)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(TFM_UCHARDET QUIET IMPORTED_TARGET uchardet)
    endif()
    if(TARGET PkgConfig::TFM_UCHARDET)
        add_library(TFM::Uchardet ALIAS PkgConfig::TFM_UCHARDET)
        set(TFM_HAS_UCHARDET ON)
        message(STATUS "SubtitleEncoding: uchardet enabled")
    else()
        message(FATAL_ERROR
            "TFM_ENABLE_UCHARDET=ON but libuchardet development files were not found.\n"
            "  Ubuntu:  sudo apt-get install libuchardet-dev\n"
            "  Windows: vcpkg install uchardet"
        )
    endif()
endif()

# 7. Optional Dear ImGui resolution for apps/scraper-imgui (TFM_FETCH_IMGUI: AUTO, ON, OFF)
set(TFM_HAS_IMGUI OFF)
set(TFM_IMGUI_SOURCE_DIR "")
set(TFM_IMGUI_LIB "")
set(TFM_IMGUI_BACKEND_DIR "")
if(TFM_BUILD_SCRAPER_IMGUI)
    string(TOUPPER "${TFM_FETCH_IMGUI}" _tfm_imgui_mode)
    if(NOT (_tfm_imgui_mode STREQUAL "AUTO" OR _tfm_imgui_mode STREQUAL "ON" OR _tfm_imgui_mode STREQUAL "OFF"))
        message(FATAL_ERROR "Invalid TFM_FETCH_IMGUI='${TFM_FETCH_IMGUI}'. Expected AUTO, ON, or OFF.")
    endif()

    if(DEFINED TFM_IMGUI_DIR AND EXISTS "${TFM_IMGUI_DIR}/imgui.h")
        set(TFM_IMGUI_SOURCE_DIR "${TFM_IMGUI_DIR}")
        set(TFM_IMGUI_BACKEND_DIR "${TFM_IMGUI_DIR}/backends")
    elseif(EXISTS "${CMAKE_SOURCE_DIR}/third_party/imgui/imgui.h")
        set(TFM_IMGUI_SOURCE_DIR "${CMAKE_SOURCE_DIR}/third_party/imgui")
        set(TFM_IMGUI_BACKEND_DIR "${CMAKE_SOURCE_DIR}/third_party/imgui/backends")
    else()
        find_path(_tfm_sys_imgui_inc NAMES imgui.h PATH_SUFFIXES imgui)
        find_library(_tfm_sys_imgui_lib NAMES imgui)
        if(_tfm_sys_imgui_inc AND _tfm_sys_imgui_lib)
            set(TFM_IMGUI_SOURCE_DIR "${_tfm_sys_imgui_inc}")
            set(TFM_IMGUI_LIB "${_tfm_sys_imgui_lib}")
            if(EXISTS "/usr/share/doc/libimgui-dev/examples/backends/imgui_impl_opengl3.cpp")
                set(TFM_IMGUI_BACKEND_DIR "/usr/share/doc/libimgui-dev/examples/backends")
            elseif(EXISTS "${_tfm_sys_imgui_inc}/backends/imgui_impl_opengl3.cpp")
                set(TFM_IMGUI_BACKEND_DIR "${_tfm_sys_imgui_inc}/backends")
            endif()
        endif()
    endif()

    if(TFM_IMGUI_SOURCE_DIR STREQUAL "" AND (_tfm_imgui_mode STREQUAL "ON" OR _tfm_imgui_mode STREQUAL "AUTO"))
        include(FetchContent)
        FetchContent_Declare(
            imgui
            URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.8.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        if(_tfm_imgui_mode STREQUAL "AUTO")
            message(STATUS "ScraperImGui: Dear ImGui not found locally; attempting FetchContent (AUTO)...")
        endif()
        # Dear ImGui v1.91.8 has no CMakeLists.txt; MakeAvailable downloads/extracts it and sets imgui_SOURCE_DIR (CMP0169).
        FetchContent_MakeAvailable(imgui)
        if(EXISTS "${imgui_SOURCE_DIR}/imgui.h")
            set(TFM_IMGUI_SOURCE_DIR "${imgui_SOURCE_DIR}")
            set(TFM_IMGUI_BACKEND_DIR "${imgui_SOURCE_DIR}/backends")
        elseif(_tfm_imgui_mode STREQUAL "ON")
            message(FATAL_ERROR "TFM_FETCH_IMGUI=ON but Dear ImGui fetch failed.")
        endif()
    endif()

    if(NOT TFM_IMGUI_SOURCE_DIR STREQUAL "")
        find_package(OpenGL QUIET)
        # Prefer CMake config package (works on Linux distro packages and Windows vcpkg/official SDL2);
        # fall back to pkg-config when SDL2Config.cmake is unavailable.
        find_package(SDL2 CONFIG QUIET)
        if(TARGET SDL2::SDL2)
            add_library(TFM::SDL2 ALIAS SDL2::SDL2)
        elseif(TARGET SDL2::SDL2-static)
            add_library(TFM::SDL2 ALIAS SDL2::SDL2-static)
        else()
            find_package(PkgConfig QUIET)
            if(PKG_CONFIG_FOUND)
                pkg_check_modules(TFM_SDL2 QUIET IMPORTED_TARGET sdl2)
                if(TARGET PkgConfig::TFM_SDL2)
                    add_library(TFM::SDL2 ALIAS PkgConfig::TFM_SDL2)
                endif()
            endif()
        endif()
        if(OpenGL_FOUND AND TARGET TFM::SDL2 AND NOT TFM_IMGUI_BACKEND_DIR STREQUAL "")
            set(TFM_HAS_IMGUI ON)
            message(STATUS "ScraperImGui: Dear ImGui + SDL2 + OpenGL3 enabled (${TFM_IMGUI_SOURCE_DIR}, backends=${TFM_IMGUI_BACKEND_DIR})")
        elseif(_tfm_imgui_mode STREQUAL "ON")
            message(FATAL_ERROR "TFM_FETCH_IMGUI=ON requires OpenGL, SDL2, and ImGui backend sources.")
        else()
            message(STATUS "ScraperImGui: ImGui found but SDL2/OpenGL/backends missing; building headless ScraperUiCore only")
        endif()
    else()
        message(STATUS "ScraperImGui: Dear ImGui not found (TFM_FETCH_IMGUI=${_tfm_imgui_mode}); building headless ScraperUiCore only")
    endif()
endif()

# 8. Optional OpenGL texture preview cache for tfm-scraper-gui (TFM_IMGUI_ENABLE_IMAGES: AUTO, ON, OFF)
set(TFM_HAS_IMGUI_IMAGES OFF)
if(TFM_BUILD_SCRAPER_IMGUI)
    string(TOUPPER "${TFM_IMGUI_ENABLE_IMAGES}" _tfm_img_mode)
    if(NOT _tfm_img_mode MATCHES "^(AUTO|ON|OFF)$")
        message(FATAL_ERROR "Invalid TFM_IMGUI_ENABLE_IMAGES='${TFM_IMGUI_ENABLE_IMAGES}'. Expected AUTO, ON, or OFF.")
    endif()
    if(_tfm_img_mode STREQUAL "ON")
        if(NOT TFM_HAS_IMGUI)
            message(FATAL_ERROR "TFM_IMGUI_ENABLE_IMAGES=ON requires TFM_HAS_IMGUI=ON (ImGui + SDL2 + OpenGL3).")
        endif()
        set(TFM_HAS_IMGUI_IMAGES ON)
    elseif(_tfm_img_mode STREQUAL "AUTO" AND TFM_HAS_IMGUI)
        set(TFM_HAS_IMGUI_IMAGES ON)
    endif()
    if(TFM_HAS_IMGUI_IMAGES)
        set(_tfm_vendored_stb "${CMAKE_SOURCE_DIR}/third_party/stb")
        if(EXISTS "${_tfm_vendored_stb}/stb_image.h")
            set(TFM_STB_IMAGE_INCLUDE_DIR "${_tfm_vendored_stb}")
        else()
            find_path(TFM_STB_IMAGE_INCLUDE_DIR NAMES stb/stb_image.h stb_image.h)
        endif()
        if(TFM_STB_IMAGE_INCLUDE_DIR)
            set(TFM_HAS_STB_IMAGE ON)
            message(STATUS "ScraperImGui: TextureCache + stb_image previews enabled (${TFM_STB_IMAGE_INCLUDE_DIR})")
        else()
            set(TFM_HAS_STB_IMAGE OFF)
            message(STATUS "ScraperImGui: TextureCache enabled (stb_image.h not found; live preview decode disabled)")
        endif()
    endif()
endif()
