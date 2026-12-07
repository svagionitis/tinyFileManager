# ==============================================================================
# Packaging.cmake — Cross-Platform Install Rules & CPack Configuration
# ==============================================================================

include(GNUInstallDirs)

if(TARGET tfm-cli)
    install(TARGETS tfm-cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(TARGET tfm-tui)
    install(TARGETS tfm-tui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(TARGET tfm-gui)
    install(TARGETS tfm-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

install(FILES
    "${CMAKE_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
)

set(CPACK_PACKAGE_NAME "tinyFileManager")
set(CPACK_PACKAGE_VENDOR "Stavros Vagionitis")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Cross-platform C++17 file and media manager with scrapers and multi-transport sync")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")

if(WIN32)
    set(CPACK_GENERATOR "ZIP")
else()
    set(CPACK_GENERATOR "TGZ;DEB")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Stavros Vagionitis")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
endif()

include(CPack)
