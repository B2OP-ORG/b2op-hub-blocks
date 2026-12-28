# Projects: the format shared with the web app, folders on disk, workspaces, zip files. No GUI.
b2op_add_module(project
    SOURCES
        FileActions.cpp
        Folder.cpp
        Manifest.cpp
        Paths.cpp
        Project.cpp
        Versions.cpp
        Workbench.cpp
        Workspace.cpp
        WorkspacePlatform.h
        Zip.cpp
    LINUX_SOURCES
        ../platform/linux/WorkspaceLinux.cpp
    WINDOWS_SOURCES
        ../platform/windows/WorkspaceWindows.cpp
    DEPENDS b2op_base b2op_i18n b2op_undo
    PRIVATE_DEPENDS b2op::miniz)
