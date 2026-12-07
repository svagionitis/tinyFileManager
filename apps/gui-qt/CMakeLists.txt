set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_library(GuiQtCore STATIC
    MainWindow.h
    MainWindow.cpp
    TrafficInspectorWidget.h
    TrafficInspectorWidget.cpp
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

apply_compiler_flags(GuiQtCore)

add_executable(tfm-gui
    main.cpp
)

target_link_libraries(tfm-gui
    PRIVATE
        GuiQtCore
)

apply_compiler_flags(tfm-gui)
