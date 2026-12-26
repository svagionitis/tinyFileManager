add_executable(TestFileCore
    TestFileValueObjects.cpp
    TestJsonLite.cpp
    TestLocalFileSystem.cpp
    TestFileClassifierZeroHeap.cpp
    TestContentHasher.cpp
    TestDisplayFormat.cpp
    TestExactDuplicateFinder.cpp
    TestTreemapLayout.cpp
    TestTaskSchedulerConcurrency.cpp
    TestFileScanner.cpp
    TestParallelScannerConcurrency.cpp
    TestRenamerEngine.cpp
    TestScanSettings.cpp
    TestStreamingCopier.cpp
    TestTaskTracker.cpp
    TestLoggingFramework.cpp
    TestLogZeroHeap.cpp
    TestLogConcurrency.cpp
    TestFolderWatcher.cpp
    TestOsTrash.cpp
    TestPowerCutProtection.cpp
)

target_link_libraries(TestFileCore PRIVATE
    FileCore
    TestSupport
    GTest::gtest_main
)

apply_compiler_flags(TestFileCore)
enforce_zero_qt(TestFileCore)

gtest_discover_tests(TestFileCore)
