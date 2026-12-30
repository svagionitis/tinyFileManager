# ==============================================================================
# CompilerFlags.cmake — Strict Warnings, Hardening, Sanitizers & Zero-Qt Guard
# ==============================================================================

if(ENABLE_ASAN AND ENABLE_TSAN)
    message(FATAL_ERROR "ENABLE_ASAN and ENABLE_TSAN cannot be enabled simultaneously.")
endif()

if(TFM_ENABLE_FUZZING AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "TFM_ENABLE_FUZZING requires Clang.")
endif()

function(apply_compiler_flags target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /permissive-
            /utf-8
            /Zc:__cplusplus
            /w14365
            /we4365
        )
        if(WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE /WX)
        endif()

        if(ENABLE_HARDENING)
            target_compile_options(${target_name} PRIVATE /GS /guard:cf)
            target_link_options(${target_name} PRIVATE
                /DYNAMICBASE
                /NXCOMPAT
                /HIGHENTROPYVA
                /GUARD:CF
            )
        endif()

        if(ENABLE_ASAN)
            target_compile_options(${target_name} PRIVATE /fsanitize=address)
        endif()
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
            -Wshadow
            -Wnon-virtual-dtor
            -Wold-style-cast
        )
        if(WARNINGS_AS_ERRORS)
            target_compile_options(${target_name} PRIVATE -Werror)
        endif()

        if(ENABLE_HARDENING AND NOT ENABLE_ASAN AND NOT ENABLE_TSAN)
            target_compile_options(${target_name} PRIVATE -fstack-protector-strong)
            if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
                target_compile_options(${target_name} PRIVATE -D_FORTIFY_SOURCE=2)
            endif()
            if(UNIX AND NOT APPLE)
                target_link_options(${target_name} PRIVATE -Wl,-z,relro,-z,now)
            endif()
        endif()

        set(_san_flags "")
        if(ENABLE_ASAN)
            list(APPEND _san_flags "address")
        endif()
        if(ENABLE_UBSAN)
            list(APPEND _san_flags "undefined")
        endif()
        if(ENABLE_TSAN)
            list(APPEND _san_flags "thread")
        endif()

        if(_san_flags)
            string(JOIN "," _san_csv ${_san_flags})
            target_compile_options(${target_name} PRIVATE
                "-fsanitize=${_san_csv}"
                -fno-omit-frame-pointer
            )
            target_link_options(${target_name} PRIVATE "-fsanitize=${_san_csv}")
            if(ENABLE_UBSAN)
                target_compile_options(${target_name} PRIVATE -fno-sanitize-recover=all)
            endif()
        endif()

        if(TFM_ENABLE_FUZZING AND NOT target_name MATCHES "^fuzz_")
            target_compile_options(${target_name} PRIVATE -fsanitize=fuzzer-no-link)
            if(WIN32)
                target_compile_definitions(${target_name} PRIVATE
                    _DISABLE_STRING_ANNOTATION=1
                    _DISABLE_VECTOR_ANNOTATION=1
                )
            endif()
        endif()

        if(ENABLE_COVERAGE)
            if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
                target_compile_options(${target_name} PRIVATE -fprofile-instr-generate -fcoverage-mapping)
                target_link_options(${target_name} PRIVATE -fprofile-instr-generate)
                if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL "18.0")
                    target_compile_options(${target_name} PRIVATE -fcoverage-mcdc)
                endif()
            elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
                target_compile_options(${target_name} PRIVATE --coverage)
                target_link_options(${target_name} PRIVATE --coverage)
                if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL "14.0")
                    target_compile_options(${target_name} PRIVATE -fcondition-coverage)
                endif()
            endif()
        endif()
    endif()
endfunction()

function(enforce_zero_qt target_name)
    get_target_property(_libs ${target_name} LINK_LIBRARIES)
    if(_libs)
        foreach(_lib IN LISTS _libs)
            if(_lib MATCHES "^Qt[56]::")
                message(FATAL_ERROR
                    "Architectural violation: Core target '${target_name}' must not link '${_lib}'."
                )
            endif()
        endforeach()
    endif()
endfunction()
