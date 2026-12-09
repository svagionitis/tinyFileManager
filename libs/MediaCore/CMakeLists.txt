add_library(MediaCore STATIC
    BuiltinMediaProbe.h
    BuiltinMediaProbe.cpp
    ICatalogStore.h
    IMediaProbe.h
    MediaEntities.h
    MediaLibraryIndexer.h
    MediaLibraryIndexer.cpp
    MediaScanSettings.h
    MediaScanSettings.cpp
    DataSourceRegistry.h
    DataSourceRegistry.cpp
    MediaValueObjects.h
    MediaValueObjects.cpp
    MemoryCatalogStore.h
    MemoryCatalogStore.cpp
    NfoCodec.h
    NfoCodec.cpp
    PerceptualHash.h
    PerceptualHash.cpp
    SqliteCatalogStore.h
    SqliteCatalogStore.cpp
    XmlLite.h
    XmlLite.cpp
)

target_include_directories(MediaCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(MediaCore PUBLIC
    FileCore
)

if(TFM_HAS_SQLITE3)
    target_link_libraries(MediaCore PRIVATE tfm_sqlite3)
    target_compile_definitions(MediaCore PUBLIC TFM_HAS_SQLITE3=1)
endif()

apply_compiler_flags(MediaCore)
enforce_zero_qt(MediaCore)
