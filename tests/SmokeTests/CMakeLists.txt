add_executable(TestPhase0Smoke
    TestPhase0Smoke.cpp
)

target_link_libraries(TestPhase0Smoke PRIVATE
    FileCore
    TestSupport
    GTest::gtest_main
)

if(TFM_HAS_SQLITE3)
    target_link_libraries(TestPhase0Smoke PRIVATE tfm_sqlite3)
    target_compile_definitions(TestPhase0Smoke PRIVATE TFM_HAS_SQLITE3=1)
endif()

apply_compiler_flags(TestPhase0Smoke)
enforce_zero_qt(TestPhase0Smoke)

gtest_discover_tests(TestPhase0Smoke)
