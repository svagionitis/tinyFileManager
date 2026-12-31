add_executable(TestScraperImGui
    TestScraperImGui.cpp
)

target_link_libraries(TestScraperImGui PRIVATE
    ScraperUiCore
    ScraperCore
    MediaCore
    FileCore
    TestSupport
    GTest::gtest_main
)

if(TFM_HAS_STB_IMAGE)
    target_sources(TestScraperImGui PRIVATE TestStbImage.cpp)
    target_include_directories(TestScraperImGui SYSTEM PRIVATE "${TFM_STB_IMAGE_INCLUDE_DIR}")
    target_compile_definitions(TestScraperImGui PRIVATE TFM_HAS_STB_IMAGE=1)
    if(TFM_HAS_STB_IMAGE_RESIZE)
        target_compile_definitions(TestScraperImGui PRIVATE TFM_HAS_STB_IMAGE_RESIZE=1)
    endif()
endif()

apply_compiler_flags(TestScraperImGui)
enforce_zero_qt(TestScraperImGui)

gtest_discover_tests(TestScraperImGui)
