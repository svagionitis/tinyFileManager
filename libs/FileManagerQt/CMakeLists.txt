set(CMAKE_AUTOMOC ON)

add_library(FileManagerQt STATIC
    FileTableModel.h
    FileTableModel.cpp
    MovieTableModel.h
    MovieTableModel.cpp
    MovieSetTreeModel.h
    MovieSetTreeModel.cpp
    TvShowTableModel.h
    TvShowTableModel.cpp
    TvShowTreeModel.h
    TvShowTreeModel.cpp
    MediaFilesModel.h
    MediaFilesModel.cpp
    MediaFilterProxyModel.h
    MediaFilterProxyModel.cpp
    MusicTableModel.h
    MusicTableModel.cpp
    SyncConflictModel.h
    SyncConflictModel.cpp
    SyncPlanModel.h
    SyncPlanModel.cpp
    SubtitleTableModel.h
    SubtitleTableModel.cpp
    DataSourceModel.h
    DataSourceModel.cpp
    DuplicateTreeModel.h
    DuplicateTreeModel.cpp
    TaskListModel.h
    TaskListModel.cpp
    ArtworkCache.h
    ArtworkCache.cpp
    ArtworkChooserModel.h
    ArtworkChooserModel.cpp
    ScrapeCandidateModel.h
    ScrapeCandidateModel.cpp
    TrailerTableModel.h
    TrailerTableModel.cpp
    FileManagerController.h
    FileManagerControllerHelpers.h
    FileManagerController.cpp
    FileManagerControllerMedia.cpp
    FileManagerControllerBatch.cpp
    FileManagerControllerSync.cpp
    FileManagerControllerScrape.cpp
    FileManagerControllerSets.cpp
    FileManagerControllerPrefs.cpp
    FileManagerControllerApi.cpp
)

target_include_directories(FileManagerQt
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(FileManagerQt
    PUBLIC
        FileCore
        MediaCore
        ScraperCore
        SyncCore
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

apply_compiler_flags(FileManagerQt)
