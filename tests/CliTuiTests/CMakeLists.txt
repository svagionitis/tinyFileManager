add_executable(TestCliTui
    TestCliParser.cpp
    TestCliApp.cpp
    TestVirtualScreen.cpp
    TestTuiApp.cpp
    TestTuiParity.cpp
)

target_link_libraries(TestCliTui
    PRIVATE
        CliCore
        TuiCore
        TestSupport
        GTest::gtest_main
)

apply_compiler_flags(TestCliTui)
enforce_zero_qt(TestCliTui)

include(GoogleTest)
gtest_discover_tests(TestCliTui
    PROPERTIES LABELS "CliTui"
)
