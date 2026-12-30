# Everything except main(), so that tests can link it.
b2op_add_module(app
    SOURCES
        Application.cpp
        CommandLine.cpp
        Doctor.cpp
        Libraries.cpp
        Libraries.h
    LINUX_SOURCES ../platform/linux/ConsoleLinux.cpp
    WINDOWS_SOURCES ../platform/windows/ConsoleWindows.cpp
    DEPENDS b2op_base b2op_device b2op_settings
    PRIVATE_DEPENDS b2op_setup b2op_ui b2op::sdl)
if(NOT WIN32)
    target_link_libraries(b2op_app PRIVATE CURL::libcurl)
endif()

add_executable(b2op-hub-editor main.cpp)
target_link_libraries(b2op-hub-editor PRIVATE b2op_app b2op_warnings)

if(WIN32)
    # A GUI program: no console window opens. --version and --doctor write to the console the
    # program was started from.
    set_target_properties(b2op-hub-editor PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
        target_link_options(b2op-hub-editor PRIVATE /ENTRY:mainCRTStartup)
    endif()

    string(REPLACE "." "," B2OP_VERSION_COMMAS "${B2OP_VERSION_CORE}")
    set(B2OP_ICON_FILE "${CMAKE_SOURCE_DIR}/data/icons/b2op-hub-editor.ico")
    set(B2OP_MANIFEST_FILE "${CMAKE_SOURCE_DIR}/packaging/windows/b2op-hub-editor.manifest")
    configure_file("${CMAKE_SOURCE_DIR}/packaging/windows/b2op-hub-editor.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/b2op-hub-editor.rc" @ONLY)
    target_sources(b2op-hub-editor PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/b2op-hub-editor.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/b2op-hub-editor.rc" PROPERTIES
        OBJECT_DEPENDS "${B2OP_ICON_FILE};${B2OP_MANIFEST_FILE}")
    if(MSVC)
        target_sources(b2op-hub-editor PRIVATE "${B2OP_MANIFEST_FILE}") # merged by mt.exe
    endif()
elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
    # The release packages run on systems with another compiler than the one they were built with.
    target_link_options(b2op-hub-editor PRIVATE -static-libstdc++ -static-libgcc)
endif()

install(TARGETS b2op-hub-editor RUNTIME DESTINATION "${B2OP_INSTALL_BIN}" COMPONENT program)
