# Foundation for all other modules: no GUI, no SDL.
configure_file(VersionInfo.h.in "${CMAKE_CURRENT_BINARY_DIR}/VersionInfo.h" @ONLY)

find_package(Threads REQUIRED)

b2op_add_module(base
    SOURCES
        AtomicFile.h
        Background.cpp
        BuildInfo.cpp
        CommandLine.cpp
        CommandLine.h
        Environment.cpp
        Files.cpp
        Http.cpp
        JsValue.cpp
        Json.cpp
        Log.cpp
        MainQueue.cpp
        Process.cpp
        ProcessImpl.h
        Sha256.cpp
        Strings.cpp
        ToolLocator.cpp
        ToolLocatorPlatform.h
        Version.cpp
    LINUX_SOURCES
        ../platform/linux/EnvironmentLinux.cpp
        ../platform/linux/FilesLinux.cpp
        ../platform/linux/HttpLinux.cpp
        ../platform/linux/PathsLinux.cpp
        ../platform/linux/ProcessLinux.cpp
        ../platform/linux/ToolLocatorLinux.cpp
    WINDOWS_SOURCES
        ../platform/windows/EnvironmentWindows.cpp
        ../platform/windows/FilesWindows.cpp
        ../platform/windows/HttpWindows.cpp
        ../platform/windows/PathsWindows.cpp
        ../platform/windows/ProcessWindows.cpp
        ../platform/windows/ToolLocatorWindows.cpp
    DEPENDS fmt::fmt nlohmann_json::nlohmann_json Threads::Threads)
target_include_directories(b2op_base PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
if(NOT WIN32)
    target_link_libraries(b2op_base PRIVATE CURL::libcurl)
endif()
if(WIN32)
    target_link_libraries(b2op_base PRIVATE shell32 ole32 advapi32 winhttp)
endif()
