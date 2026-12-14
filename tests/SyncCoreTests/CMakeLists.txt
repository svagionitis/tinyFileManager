add_executable(TestSyncCore
    TestSyncValueObjects.cpp
    TestSyncFilter.cpp
    TestMqttCodecZeroHeap.cpp
    TestMqttClient.cpp
    TestPeerAndHttpChannels.cpp
    TestSyncPlannerAndConflicts.cpp
    TestSyncPlanOverrides.cpp
    TestSyncLockAndSpace.cpp
    TestSyncEngine.cpp
)

target_link_libraries(TestSyncCore
    PRIVATE
        SyncCore
        TestSupport
        GTest::gtest_main
)

apply_compiler_flags(TestSyncCore)
enforce_zero_qt(TestSyncCore)

include(GoogleTest)
gtest_discover_tests(TestSyncCore
    PROPERTIES LABELS "SyncCore"
)
