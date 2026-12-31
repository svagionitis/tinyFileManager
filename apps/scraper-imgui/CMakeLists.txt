add_library(ScraperUiCore STATIC
    ScraperUiTypes.h
    ScraperUiArgs.h
    ScraperUiArgs.cpp
    SchemaFormModel.h
    SchemaFormModel.cpp
    ScraperUiWorker.h
    ScraperUiWorker.cpp
    HttpLogBuffer.h
    HttpLogBuffer.cpp
    CapTabsModel.h
    CapTabsModel.cpp
    ThemeImagePolicy.h
    ThemeImagePolicy.cpp
)

target_include_directories(ScraperUiCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(ScraperUiCore PUBLIC
    ScraperCore
    MediaCore
    FileCore
    Threads::Threads
)

apply_compiler_flags(ScraperUiCore)
enforce_zero_qt(ScraperUiCore)

if(TFM_HAS_IMGUI)
    # Dear ImGui >= 1.89.3 renamed imgui_impl_sdl.{h,cpp} to imgui_impl_sdl2.{h,cpp}.
    if(EXISTS "${TFM_IMGUI_BACKEND_DIR}/imgui_impl_sdl2.cpp")
        set(_tfm_imgui_sdl_src "${TFM_IMGUI_BACKEND_DIR}/imgui_impl_sdl2.cpp")
        set(_tfm_imgui_sdl2_def TFM_IMGUI_HAS_SDL2_BACKEND=1)
    else()
        set(_tfm_imgui_sdl_src "${TFM_IMGUI_BACKEND_DIR}/imgui_impl_sdl.cpp")
        set(_tfm_imgui_sdl2_def "")
    endif()
    if(TFM_IMGUI_LIB)
        find_library(_tfm_stb_lib NAMES stb)
        add_library(imgui_vendor STATIC
            "${_tfm_imgui_sdl_src}"
            "${TFM_IMGUI_BACKEND_DIR}/imgui_impl_opengl3.cpp"
        )
        target_link_libraries(imgui_vendor PUBLIC
            "${TFM_IMGUI_LIB}"
            TFM::SDL2
            OpenGL::GL
        )
        if(_tfm_stb_lib)
            target_link_libraries(imgui_vendor PUBLIC "${_tfm_stb_lib}")
        endif()
    else()
        add_library(imgui_vendor STATIC
            "${TFM_IMGUI_SOURCE_DIR}/imgui.cpp"
            "${TFM_IMGUI_SOURCE_DIR}/imgui_draw.cpp"
            "${TFM_IMGUI_SOURCE_DIR}/imgui_tables.cpp"
            "${TFM_IMGUI_SOURCE_DIR}/imgui_widgets.cpp"
            "${_tfm_imgui_sdl_src}"
            "${TFM_IMGUI_BACKEND_DIR}/imgui_impl_opengl3.cpp"
        )
        target_link_libraries(imgui_vendor PUBLIC
            TFM::SDL2
            OpenGL::GL
        )
    endif()

    target_include_directories(imgui_vendor SYSTEM PUBLIC
        "${TFM_IMGUI_SOURCE_DIR}"
        "${TFM_IMGUI_SOURCE_DIR}/backends"
    )
    if(_tfm_imgui_sdl2_def)
        target_compile_definitions(imgui_vendor PUBLIC "${_tfm_imgui_sdl2_def}")
    endif()

    add_executable(tfm-scraper-gui
        main.cpp
        SchemaWidgets.h
        SchemaWidgets.cpp
        DoctorView.h
        DoctorView.cpp
        CapTabsView.h
        CapTabsView.cpp
        PinsRetryView.h
        PinsRetryView.cpp
        ImGuiTheme.h
        ImGuiTheme.cpp
    )

    if(TFM_HAS_IMGUI_IMAGES)
        target_sources(tfm-scraper-gui PRIVATE
            TextureCache.h
            TextureCache.cpp
        )
        target_compile_definitions(tfm-scraper-gui PRIVATE TFM_IMGUI_ENABLE_IMAGES=1)
        if(TFM_HAS_STB_IMAGE)
            target_include_directories(tfm-scraper-gui SYSTEM PRIVATE "${TFM_STB_IMAGE_INCLUDE_DIR}")
            target_compile_definitions(tfm-scraper-gui PRIVATE TFM_HAS_STB_IMAGE=1)
            if(TFM_HAS_STB_IMAGE_RESIZE)
                target_compile_definitions(tfm-scraper-gui PRIVATE TFM_HAS_STB_IMAGE_RESIZE=1)
            endif()
        endif()
    endif()

    target_link_libraries(tfm-scraper-gui PRIVATE
        ScraperUiCore
        imgui_vendor
    )

    apply_compiler_flags(tfm-scraper-gui)
    enforce_zero_qt(tfm-scraper-gui)
endif()
