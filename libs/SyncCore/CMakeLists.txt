add_library(SyncCore STATIC
    SyncValueObjects.h
    SyncValueObjects.cpp
    SyncFilter.h
    SyncFilter.cpp
    SyncTypes.h
    ITransport.h
    TcpTransport.h
    TcpTransport.cpp
    ISyncChannel.h
    MqttCodec.h
    MqttCodec.cpp
    MqttClient.h
    MqttClient.cpp
    MqttSyncChannel.h
    MqttSyncChannel.cpp
    LocalFolderSyncChannel.h
    LocalFolderSyncChannel.cpp
    PeerFrameCodec.h
    PeerFrameCodec.cpp
    DirectTcpSyncChannel.h
    DirectTcpSyncChannel.cpp
    HttpSyncChannel.h
    HttpSyncChannel.cpp
    SyncStateDb.h
    SyncStateDb.cpp
    SyncPlanner.h
    SyncPlanner.cpp
    SyncPlanOverrides.h
    SyncPlanOverrides.cpp
    ConflictResolver.h
    ConflictResolver.cpp
    DirectoryLock.h
    DirectoryLock.cpp
    FreeSpaceChecker.h
    FreeSpaceChecker.cpp
    SyncEngine.h
    SyncEngine.cpp
)

add_library(tfm::SyncCore ALIAS SyncCore)

target_include_directories(SyncCore
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(SyncCore
    PUBLIC
        FileCore
)

if(WIN32)
    target_link_libraries(SyncCore PRIVATE ws2_32)
endif()

apply_compiler_flags(SyncCore)
enforce_zero_qt(SyncCore)
