# ==============================================================================
# Vendored SQLite3 Amalgamation (Public Domain, Zero External Dependencies)
# ==============================================================================
option(TFM_FETCH_SQLITE3 "Automatically download SQLite3 amalgamation if missing" ON)

set(_tfm_sqlite_src_dir "")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sqlite3.c" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sqlite3.h")
    set(_tfm_sqlite_src_dir "${CMAKE_CURRENT_SOURCE_DIR}")
else()
    find_package(SQLite3 QUIET)
    if(SQLite3_FOUND)
        add_library(tfm_sqlite3 INTERFACE)
        target_link_libraries(tfm_sqlite3 INTERFACE SQLite::SQLite3)
        set(TFM_HAS_SQLITE3 TRUE PARENT_SCOPE)
        return()
    endif()

    if(TFM_FETCH_SQLITE3)
        include(FetchContent)
        FetchContent_Declare(
            sqlite3_amalgamation
            URL https://www.sqlite.org/2024/sqlite-amalgamation-3470200.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(sqlite3_amalgamation)
        if(EXISTS "${sqlite3_amalgamation_SOURCE_DIR}/sqlite3.c" AND
           EXISTS "${sqlite3_amalgamation_SOURCE_DIR}/sqlite3.h")
            set(_tfm_sqlite_src_dir "${sqlite3_amalgamation_SOURCE_DIR}")
        endif()
    endif()
endif()

if(_tfm_sqlite_src_dir)
    add_library(tfm_sqlite3 STATIC
        "${_tfm_sqlite_src_dir}/sqlite3.c"
        "${_tfm_sqlite_src_dir}/sqlite3.h"
    )

    target_include_directories(tfm_sqlite3 SYSTEM PUBLIC
        "${_tfm_sqlite_src_dir}"
    )

    target_compile_definitions(tfm_sqlite3 PUBLIC
        SQLITE_ENABLE_FTS5=1
        SQLITE_THREADSAFE=1
        SQLITE_OMIT_LOAD_EXTENSION=1
        SQLITE_DQS=0
    )

    # Suppress third-party compiler warnings strictly on sqlite3.c
    if(MSVC)
        target_compile_options(tfm_sqlite3 PRIVATE /W0)
    else()
        target_compile_options(tfm_sqlite3 PRIVATE -w)
    endif()

    target_link_libraries(tfm_sqlite3 PUBLIC Threads::Threads)
    if(UNIX AND NOT APPLE)
        target_link_libraries(tfm_sqlite3 PUBLIC ${CMAKE_DL_LIBS})
    endif()

    message(STATUS "SQLite3 amalgamation enabled from ${_tfm_sqlite_src_dir}")
    set(TFM_HAS_SQLITE3 TRUE PARENT_SCOPE)
else()
    message(STATUS
        "SQLite3 amalgamation not found in third_party/sqlite3/ and system SQLite3 not found. "
        "Drop sqlite3.c/sqlite3.h into third_party/sqlite3/ or install sqlite3 (vcpkg/apt) to enable TFM_HAS_SQLITE3."
    )
    set(TFM_HAS_SQLITE3 FALSE PARENT_SCOPE)
endif()
