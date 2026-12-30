# ==============================================================================
# Vendored LZMA SDK C Decoder (Public Domain, Zero External Dependencies)
# ==============================================================================
set(_tfm_lzma_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/7zArcIn.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/7zBuf.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/7zCrc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/7zCrcOpt.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/7zDec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/7zStream.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Bcj2.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Bra.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Bra86.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/BraIA64.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/CpuArch.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Delta.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Lzma2Dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/LzmaDec.c"
)

set(_tfm_lzma_ok TRUE)
foreach(_f IN LISTS _tfm_lzma_sources)
    if(NOT EXISTS "${_f}")
        set(_tfm_lzma_ok FALSE)
        break()
    endif()
endforeach()

if(_tfm_lzma_ok)
    add_library(tfm_lzmasdk STATIC ${_tfm_lzma_sources})
    set_target_properties(tfm_lzmasdk PROPERTIES POSITION_INDEPENDENT_CODE ON)

    target_include_directories(tfm_lzmasdk SYSTEM PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    target_compile_definitions(tfm_lzmasdk PUBLIC
        Z7_DISABLE_AES=1
    )

    # Suppress third-party compiler warnings strictly on vendored C sources.
    if(MSVC)
        target_compile_options(tfm_lzmasdk PRIVATE /W0)
    else()
        target_compile_options(tfm_lzmasdk PRIVATE -w)
    endif()

    message(STATUS "LZMA SDK .7z decoder enabled from ${CMAKE_CURRENT_SOURCE_DIR}")
    set(TFM_HAS_LZMASDK TRUE PARENT_SCOPE)
else()
    message(STATUS "LZMA SDK sources missing under third_party/lzmasdk/; built-in .7z disabled.")
    set(TFM_HAS_LZMASDK FALSE PARENT_SCOPE)
endif()
