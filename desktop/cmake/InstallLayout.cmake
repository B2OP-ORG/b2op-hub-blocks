# Where things go below the install prefix. base::locatePaths() looks for the same places.
#
#   Linux (.deb with prefix /usr, AppImage with <AppDir>/usr)   Windows (installer, zip)
#     bin/b2op-hub-editor                                         b2op-hub-editor.exe
#     share/b2op-hub-editor/  read-only app data                  resources/
#     lib/b2op-hub-editor/tools/  bundled programs                tools/
if(WIN32)
    set(B2OP_INSTALL_BIN ".")
    set(B2OP_INSTALL_RESOURCES "resources")
    set(B2OP_INSTALL_TOOLS "tools")
    set(B2OP_STAGE_PREFIX "${CMAKE_BINARY_DIR}/bin") # where the executable is built
else()
    set(B2OP_INSTALL_BIN "bin")
    set(B2OP_INSTALL_RESOURCES "share/b2op-hub-editor")
    set(B2OP_INSTALL_TOOLS "lib/b2op-hub-editor/tools")
    set(B2OP_STAGE_PREFIX "${CMAKE_BINARY_DIR}")
endif()
