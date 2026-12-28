set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_library(GuiQtCore STATIC
    MainWindow.h
    MainWindow.cpp
    MainWindowPages.cpp
    MainWindowTables.cpp
    MainWindowDialogs.cpp
    TrafficInspectorWidget.h
    TrafficInspectorWidget.cpp
    VisualInspectorWidget.h
    VisualInspectorWidget.cpp
    TaskProgressBarWidget.h
    TaskProgressBarWidget.cpp
    TaskPopupDialog.h
    TaskPopupDialog.cpp
    DataSourcesDialog.h
    DataSourcesDialog.cpp
    ScanSettingsDialog.h
    ScanSettingsDialog.cpp
    StorageMapWidget.h
    StorageMapWidget.cpp
    SubtitleSearchDialog.h
    SubtitleSearchDialog.cpp
    BadgeDelegate.h
    BadgeDelegate.cpp
    EditorDelegates.h
    EditorDelegates.cpp
    ArtworkChooserDialog.h
    ArtworkChooserDialog.cpp
    FacetFilterBar.h
    FacetFilterBar.cpp
    SyncFilterDialog.h
    SyncFilterDialog.cpp
    SyncComparisonWidget.h
    SyncComparisonWidget.cpp
    BulkEditDialog.h
    BulkEditDialog.cpp
    EntityEditDialog.h
    EntityEditDialog.cpp
    CatalogExportDialog.h
    CatalogExportDialog.cpp
    ScrapeMatchDialog.h
    ScrapeMatchDialog.cpp
    ScraperSettingsDialog.h
    ScraperSettingsDialog.cpp
    RenamePreviewDialog.h
    RenamePreviewDialog.cpp
    NfoToolsDialog.h
    NfoToolsDialog.cpp
    DiagnosticsDialog.h
    DiagnosticsDialog.cpp
    TraktSyncDialog.h
    TraktSyncDialog.cpp
    PostProcessDialog.h
    PostProcessDialog.cpp
    KodiRpcDialog.h
    KodiRpcDialog.cpp
    MediaServerDialog.h
    MediaServerDialog.cpp
    MissingEpisodesDialog.h
    MissingEpisodesDialog.cpp
    EpisodeOrderDialog.h
    EpisodeOrderDialog.cpp
    IconFactory.h
    IconFactory.cpp
    I18nManager.h
    I18nManager.cpp
    ThemePalette.h
    ThemePalette.cpp
    UiMotion.h
    UiMotion.cpp
    resources.qrc
)

target_include_directories(GuiQtCore
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(GuiQtCore
    PUBLIC
        FileManagerQt
)

if(TARGET Qt6::Svg)
    target_link_libraries(GuiQtCore PUBLIC Qt6::Svg)
    target_compile_definitions(GuiQtCore PUBLIC TFM_HAS_QT_SVG=1)
endif()

find_package(Qt6 COMPONENTS LinguistTools QUIET)
if(Qt6LinguistTools_FOUND AND COMMAND qt_add_translations)
    qt_add_translations(GuiQtCore
        TS_FILES
            i18n/tfm_de.ts
            i18n/tfm_el.ts
            i18n/tfm_fr.ts
            i18n/tfm_es.ts
        RESOURCE_PREFIX "/i18n"
        LRELEASE_OPTIONS -silent
    )
endif()

apply_compiler_flags(GuiQtCore)

add_executable(tfm-gui
    main.cpp
)

target_link_libraries(tfm-gui
    PRIVATE
        GuiQtCore
)

apply_compiler_flags(tfm-gui)

if(WIN32)
    get_target_property(_qt_qmake_location Qt6::qmake IMPORTED_LOCATION)
    if(_qt_qmake_location)
        get_filename_component(_qt_bin_dir "${_qt_qmake_location}" DIRECTORY)
        find_program(TFM_WINDEPLOYQT_EXECUTABLE NAMES windeployqt HINTS "${_qt_bin_dir}")
        if(TFM_WINDEPLOYQT_EXECUTABLE)
            add_custom_command(TARGET tfm-gui POST_BUILD
                COMMAND "${TFM_WINDEPLOYQT_EXECUTABLE}"
                    --no-translations
                    --no-opengl-sw
                    --no-system-d3d-compiler
                    "$<TARGET_FILE:tfm-gui>"
                COMMENT "Deploying matching Qt6 runtime DLLs for tfm-gui"
            )
        endif()
    endif()
endif()
