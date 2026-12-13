add_library(FileCore STATIC
    AsciiUtils.h
    AsciiUtils.cpp
    BandwidthLimiter.h
    BandwidthLimiter.cpp
    CancelToken.h
    CancelToken.cpp
    ContentHasher.h
    ContentHasher.cpp
    DisplayFormat.h
    DisplayFormat.cpp
    DiskUsageTree.h
    DiskUsageTree.cpp
    ExactDuplicateFinder.h
    ExactDuplicateFinder.cpp
    TreemapLayout.h
    TreemapLayout.cpp
    FileClassifier.h
    FileClassifier.cpp
    FileScanner.h
    FileScanner.cpp
    FileTypes.h
    FileTypes.cpp
    FileValueObjects.h
    FileValueObjects.cpp
    IFileSystem.h
    LocalFileSystem.h
    LocalFileSystem.cpp
    PlatformPaths.h
    PlatformPaths.cpp
    RenamerEngine.h
    RenamerEngine.cpp
    ScanSettings.h
    ScanSettings.cpp
    StreamingCopier.h
    StreamingCopier.cpp
    TaskScheduler.h
    TaskScheduler.cpp
    TaskTracker.h
    TaskTracker.cpp
)

target_include_directories(FileCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(FileCore PUBLIC
    Threads::Threads
)

apply_compiler_flags(FileCore)
enforce_zero_qt(FileCore)
