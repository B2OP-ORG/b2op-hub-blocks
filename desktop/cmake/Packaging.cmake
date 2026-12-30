# System integration files and CPack. CPack makes the .deb, the Windows installer and the zip;
# the AppImage is assembled from the same install rules by packaging/appimage/build.sh.

if(NOT WIN32)
    set(_linux "${CMAKE_SOURCE_DIR}/packaging/linux")
    install(FILES "${_linux}/b2op-hub-editor.desktop" DESTINATION share/applications COMPONENT desktop)
    install(FILES "${_linux}/com.b2op.editor.metainfo.xml" DESTINATION share/metainfo COMPONENT desktop)
    # Below 73, where systemd applies the uaccess tag.
    install(FILES "${_linux}/70-b2op-hub.rules" DESTINATION lib/udev/rules.d COMPONENT desktop)
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/deb/copyright"
        DESTINATION share/doc/b2op-hub-editor COMPONENT desktop)
    set(_icons "${CMAKE_SOURCE_DIR}/data/icons")
    install(FILES "${_icons}/b2op-hub-editor.svg"
        DESTINATION share/icons/hicolor/scalable/apps COMPONENT desktop)
    foreach(_size 16 24 32 48 64 128 256 512)
        install(FILES "${_icons}/b2op-hub-editor-${_size}.png"
            DESTINATION "share/icons/hicolor/${_size}x${_size}/apps" RENAME b2op-hub-editor.png COMPONENT desktop)
    endforeach()
endif()

set(CPACK_PACKAGE_NAME "b2op-hub-editor")
set(CPACK_PACKAGE_VENDOR "Rbel12b")
set(CPACK_PACKAGE_CONTACT "Rbel12b <Rbel12b@users.noreply.github.com>")
set(CPACK_PACKAGE_VERSION "${B2OP_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_DESCRIPTION_FILE "${CMAKE_SOURCE_DIR}/packaging/description.txt")
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/packages")
set(CPACK_MONOLITHIC_INSTALL ON) # components are only for staging the build tree
set(CPACK_STRIP_FILES ON)
set(CPACK_VERBATIM_VARIABLES ON)

if(WIN32)
    set(CPACK_GENERATOR "NSIS;ZIP")
    set(CPACK_PACKAGE_FILE_NAME "b2op-hub-editor-${B2OP_VERSION}-windows-x86_64")
    set(CPACK_PROJECT_CONFIG_FILE "${CMAKE_SOURCE_DIR}/cmake/CPackPerGenerator.cmake")
    # Our own NSIS.template.in is found here: the one of CPack always asks for administrator
    # rights.
    list(PREPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/packaging/windows")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "B2OP Hub Editor")
    set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "b2op-hub-editor")
    set(CPACK_NSIS_DISPLAY_NAME "B2OP Hub Editor")
    set(CPACK_NSIS_PACKAGE_NAME "B2OP Hub Editor")
    set(CPACK_NSIS_URL_INFO_ABOUT "${PROJECT_HOMEPAGE_URL}")
    set(CPACK_NSIS_COMPRESSOR "/SOLID lzma")
    set(CPACK_NSIS_DEFINES "
  !define APP_ICON \"${CMAKE_SOURCE_DIR}/data/icons/b2op-hub-editor.ico\"
  !define VERSION_NUMBERS \"${B2OP_VERSION_CORE}.0\"")
else()
    set(CPACK_GENERATOR "DEB")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    # "~" sorts before the release, "-" would separate a package revision.
    string(REPLACE "-" "~" CPACK_DEBIAN_PACKAGE_VERSION "${B2OP_VERSION}")
    set(CPACK_DEBIAN_PACKAGE_SECTION "electronics")
    set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
    # SDL3, FreeType, libcurl and libc are added by dpkg-shlibdeps.
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    # libsystemd is loaded at run time, for Bluetooth, so it has to be named here.
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "python3 (>= 3.10), esptool, libsystemd0")
    set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "bluez")
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
        "${CMAKE_SOURCE_DIR}/packaging/deb/postinst;${CMAKE_SOURCE_DIR}/packaging/deb/postrm")
    set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
endif()

include(CPack)
