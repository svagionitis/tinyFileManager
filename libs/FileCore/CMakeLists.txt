add_library(FileCore STATIC
    FileTypes.h
    FileTypes.cpp
    IFileSystem.h
)

target_include_directories(FileCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

apply_compiler_flags(FileCore)
enforce_zero_qt(FileCore)
