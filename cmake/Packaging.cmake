# Install rules and packages: a zip and an installer for Windows, a .deb for
# Debian. Build them with cpack.

if(WIN32)
    set(doc_dir licenses)
else()
    set(doc_dir ${CMAKE_INSTALL_DATADIR}/doc/coldhex-viewer)
endif()

install(TARGETS coldhex_viewer
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES packaging/THIRD-PARTY.txt DESTINATION ${doc_dir})
install(FILES "${libdwarf_SOURCE_DIR}/src/lib/libdwarf/LGPL.txt"
    DESTINATION ${doc_dir} RENAME LGPL-2.1.txt)
install(FILES "${hidapi_SOURCE_DIR}/LICENSE-orig.txt"
    DESTINATION ${doc_dir} RENAME hidapi.txt)

set(CPACK_PACKAGE_NAME coldhex-viewer)
set(CPACK_PACKAGE_VENDOR "ColdHex")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Live watch for ARM Cortex-M targets")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/hakanyz/coldhex_viewer")
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_STRIP_FILES ON)

if(WIN32)
    install(FILES LICENSE DESTINATION ${doc_dir} RENAME LICENSE.txt)

    # Qt and the compiler runtime, so that nothing else has to be installed.
    install(CODE "
        execute_process(
            COMMAND \"$<TARGET_FILE:Qt6::windeployqt>\" --release --compiler-runtime
                --no-translations --no-opengl-sw --no-system-d3d-compiler
                --skip-plugin-types generic,iconengines,imageformats,networkinformation,tls
                \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/$<TARGET_FILE_NAME:coldhex_viewer>\"
            COMMAND_ERROR_IS_FATAL ANY)
    ")

    set(CPACK_GENERATOR ZIP INNOSETUP)
    set(CPACK_PACKAGE_FILE_NAME "coldhex-viewer-${PROJECT_VERSION}-windows-x64")
    set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PackagingOptions.cmake")

    # The installer needs CMake 3.27 and Inno Setup 6. It installs to
    # Program Files, for all users.
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "ColdHex Viewer")
    set(CPACK_PACKAGE_EXECUTABLES coldhex_viewer "ColdHex Viewer")
    set(CPACK_CREATE_DESKTOP_LINKS coldhex_viewer)
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_INNOSETUP_ARCHITECTURE x64)
    set(CPACK_INNOSETUP_PROGRAM_MENU_FOLDER .)
    set(CPACK_INNOSETUP_ICON_FILE
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/coldhex-viewer.ico")
    set(CPACK_INNOSETUP_RUN_EXECUTABLES coldhex_viewer)
    # Never change the id: a new version finds the installed one by it.
    set(CPACK_INNOSETUP_SETUP_AppId "ColdHexViewer")
    set(CPACK_INNOSETUP_SETUP_AppName "ColdHex Viewer")
    set(CPACK_INNOSETUP_SETUP_UninstallDisplayName "ColdHex Viewer")
    set(CPACK_INNOSETUP_SETUP_PrivilegesRequired admin)
    set(CPACK_INNOSETUP_SETUP_UninstallDisplayIcon "{app}\\coldhex_viewer.exe")
else()
    install(FILES LICENSE DESTINATION ${doc_dir} RENAME copyright)
    install(FILES packaging/linux/coldhex-viewer.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/icons/app.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/64x64/apps
        RENAME coldhex-viewer.png)
    install(FILES packaging/linux/60-coldhex-viewer.rules
        DESTINATION lib/udev/rules.d)

    set(CPACK_GENERATOR DEB)
    set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "hakanyz <hakanyz@users.noreply.github.com>")
    set(CPACK_DEBIAN_PACKAGE_SECTION electronics)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/postinst")
    set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
endif()

include(CPack)
