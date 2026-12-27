set(CMAKE_AUTOMOC ON)

add_executable(TestFileManagerQt
    TestQtHelpers.h
    TestFileManagerQt.cpp
    TestModels.cpp
    TestController.cpp
    TestMainWindow.cpp
)

target_link_libraries(TestFileManagerQt
    PRIVATE
        GuiQtCore
        FileManagerQt
        TestSupport
        GTest::gtest
        Qt6::Test
)

apply_compiler_flags(TestFileManagerQt)

add_test(NAME TestFileManagerQt COMMAND TestFileManagerQt)
set_tests_properties(TestFileManagerQt PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    LABELS "FileManagerQt"
)
if(WIN32)
    set_tests_properties(TestFileManagerQt PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    )
endif()
