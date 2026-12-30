# Read-only app data. Files that are already plain in the web app are installed from there;
# data that exists only as TypeScript was exported to data/generated/ (npm run export-desktop).
set(_web "${CMAKE_SOURCE_DIR}/..")

install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/generated/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/generated" COMPONENT resources
    # Workspaces for the tests, not for the program.
    PATTERN "samples" EXCLUDE)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/fonts/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/fonts" COMPONENT resources)
install(DIRECTORY "${_web}/src/lsp/stubs/files/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/stubs" COMPONENT resources
    PATTERN "__pycache__" EXCLUDE)
install(DIRECTORY "${_web}/src/docs/guides/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/guides" COMPONENT resources
    FILES_MATCHING PATTERN "*.md")
# Blocks are drawn from their sources; the files of them are for the web app.
install(DIRECTORY "${_web}/src/docs/pictures/screens" "${_web}/src/docs/pictures/app"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/pictures" COMPONENT resources
    FILES_MATCHING PATTERN "*.png"
    PATTERN "*.web.*" EXCLUDE)
install(DIRECTORY "${_web}/src/docs/pictures/sources/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/pictures/sources" COMPONENT resources
    PATTERN "__pycache__" EXCLUDE)
install(DIRECTORY "${_web}/public/examples/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/examples" COMPONENT resources
    PATTERN "__pycache__" EXCLUDE
    PATTERN ".*" EXCLUDE)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/third_party/licenses/"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/licenses" COMPONENT resources)
install(FILES "${_web}/LICENSE.txt"
    DESTINATION "${B2OP_INSTALL_RESOURCES}/licenses" RENAME "b2op-hub-editor.txt" COMPONENT resources)

# esptool for the packages that ship it (the full AppImage, Windows): Python wheels from
# tools/esptool-bundle/build_wheels.py, run by the user's own Python (never bundled). The folder
# also has esptool's source package, for its licence (GPL-2.0-or-later).
set(B2OP_ESPTOOL_WHEELS "" CACHE PATH "Wheel folder of tools/esptool-bundle/build_wheels.py to ship (empty: none)")
if(B2OP_ESPTOOL_WHEELS)
    if(NOT EXISTS "${B2OP_ESPTOOL_WHEELS}/index.json")
        message(FATAL_ERROR "B2OP_ESPTOOL_WHEELS: no index.json in ${B2OP_ESPTOOL_WHEELS}")
    endif()
    install(DIRECTORY "${B2OP_ESPTOOL_WHEELS}/" DESTINATION "${B2OP_INSTALL_TOOLS}/esptool-wheels" COMPONENT tools)
    install(FILES "${CMAKE_SOURCE_DIR}/tools/esptool-bundle/unpack.py" DESTINATION "${B2OP_INSTALL_TOOLS}/esptool-wheels" COMPONENT tools)
endif()

if(B2OP_BUNDLE_TOOLS)
    # Placeholder that proves the switch works. The programs themselves are added with the
    # features that need them.
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/tools/README.txt"
        DESTINATION "${B2OP_INSTALL_TOOLS}" COMPONENT tools)
endif()

# Puts the same files next to the freshly built program, so it runs from the build tree.
add_custom_target(b2op_stage_resources ALL
    COMMAND "${CMAKE_COMMAND}" -DCMAKE_INSTALL_COMPONENT=resources "-DCMAKE_INSTALL_PREFIX=${B2OP_STAGE_PREFIX}"
        -P "${CMAKE_BINARY_DIR}/cmake_install.cmake"
    COMMENT "Staging resources"
    VERBATIM)
unset(_web)
