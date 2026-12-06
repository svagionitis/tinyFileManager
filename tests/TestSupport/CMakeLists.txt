add_library(TestSupport STATIC
    MockFileSystem.h
    MockFileSystem.cpp
    MockTransport.h
    MockTransport.cpp
    MockHttpClient.h
    MockHttpClient.cpp
    ZeroHeapGuard.h
    ZeroHeapGuard.cpp
)

target_include_directories(TestSupport PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(TestSupport PUBLIC
    FileCore
)

apply_compiler_flags(TestSupport)
enforce_zero_qt(TestSupport)
