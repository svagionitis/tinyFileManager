add_executable(TestFuzzRegression
    TestFuzzRegression.cpp
)

target_link_libraries(TestFuzzRegression
    PRIVATE
        FileCore
        MediaCore
        ScraperCore
        SyncCore
        GTest::gtest_main
)

apply_compiler_flags(TestFuzzRegression)
enforce_zero_qt(TestFuzzRegression)

include(GoogleTest)
gtest_discover_tests(TestFuzzRegression
    PROPERTIES LABELS "FuzzRegression"
)

if(TFM_ENABLE_FUZZING)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "TFM_ENABLE_FUZZING=ON requires Clang (libFuzzer).")
    endif()

    function(tfm_add_fuzzer target_name src_file)
        add_executable(${target_name} ${src_file})
        target_link_libraries(${target_name} PRIVATE ${ARGN})
        if(WIN32)
            # Match LLVM's prebuilt Windows libFuzzer runtime (built without MSVC STL ASan annotations).
            target_compile_definitions(${target_name} PRIVATE
                _DISABLE_STRING_ANNOTATION=1
                _DISABLE_VECTOR_ANNOTATION=1
            )
            target_compile_options(${target_name} PRIVATE -fsanitize=fuzzer,address -fno-omit-frame-pointer)
            target_link_options(${target_name} PRIVATE -fsanitize=fuzzer,address)
        else()
            target_compile_options(${target_name} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
            target_link_options(${target_name} PRIVATE -fsanitize=fuzzer,address,undefined)
        endif()
        apply_compiler_flags(${target_name})
        enforce_zero_qt(${target_name})
    endfunction()

    tfm_add_fuzzer(fuzz_nfo_parser fuzz_nfo_parser.cpp MediaCore)
    tfm_add_fuzzer(fuzz_xml_lite fuzz_xml_lite.cpp MediaCore)
    tfm_add_fuzzer(fuzz_mqtt_codec fuzz_mqtt_codec.cpp SyncCore)
    tfm_add_fuzzer(fuzz_scraper_json fuzz_scraper_json.cpp ScraperCore)
    tfm_add_fuzzer(fuzz_sevenz_decode fuzz_sevenz_decode.cpp ScraperCore)
    tfm_add_fuzzer(fuzz_zip_inflate fuzz_zip_inflate.cpp ScraperCore)
    tfm_add_fuzzer(fuzz_renamer_template fuzz_renamer_template.cpp FileCore)
    tfm_add_fuzzer(fuzz_peer_frame fuzz_peer_frame.cpp SyncCore)
    tfm_add_fuzzer(fuzz_media_probe fuzz_media_probe.cpp MediaCore)
    tfm_add_fuzzer(fuzz_subtitle_archive fuzz_subtitle_archive.cpp ScraperCore)
    tfm_add_fuzzer(fuzz_subtitle_codec fuzz_subtitle_codec.cpp MediaCore ScraperCore)
    tfm_add_fuzzer(fuzz_sync_state_db fuzz_sync_state_db.cpp SyncCore)
    tfm_add_fuzzer(fuzz_rename_journal fuzz_rename_journal.cpp FileCore)
    tfm_add_fuzzer(fuzz_http_utils fuzz_http_utils.cpp ScraperCore)
endif()
