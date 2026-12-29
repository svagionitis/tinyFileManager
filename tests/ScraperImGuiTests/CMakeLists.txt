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

apply_compiler_flags(TestScraperImGui)
enforce_zero_qt(TestScraperImGui)

gtest_discover_tests(TestScraperImGui)
