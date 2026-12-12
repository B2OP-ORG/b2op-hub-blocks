# Everything on the screen. ui/render/ and the files named below know SDL; the rest only
# ImGui, so that tests can run the whole interface without a window.
b2op_add_module(ui
    SOURCES
        CanvasView.cpp
        CommandPalette.cpp
        Commands.cpp
        Dialogs.cpp
        EditorHost.cpp
        FilePicker.cpp
        FramePacer.cpp
        Look.cpp
        MainUi.cpp
        MainWindow.cpp
        Notices.cpp
        Panels.cpp
        RichText.cpp
        SettingsWindow.cpp
        Shortcut.cpp
        SystemFilePicker.cpp
        Textures.cpp
        WidgetGallery.cpp
        Widgets.cpp
        devices/ConnectDialog.cpp
        devices/ConsolePanel.cpp
        devices/ConsoleView.cpp
        devices/ConsoleView.h
        devices/DeviceFilesPanel.cpp
        devices/DevicePanels.h
        devices/DeviceUi.cpp
        devices/DeviceUi.h
        devices/DevicesPanel.cpp
        devices/HardwareTestDialog.cpp
        devices/HardwareTestDialog.h
        devices/InspectorPanel.cpp
        projects/ExplorerPanel.cpp
        projects/FileDocument.cpp
        projects/FileDocument.h
        projects/HubsDialog.cpp
        projects/ProjectPanels.h
        projects/ProjectUi.cpp
        projects/ProjectUi.h
        projects/ProjectsPanel.cpp
        render/GpuRenderer.cpp
        render/Rasterizer.cpp
        render/SoftwareRenderer.cpp
    DEPENDS b2op_base b2op_device b2op_hwtest b2op_i18n b2op_project b2op_run b2op_settings b2op::imgui
    PRIVATE_DEPENDS b2op::sdl b2op::stb_image)
if(WIN32)
    target_link_libraries(b2op_ui PRIVATE d3d11 dxgi dxguid)
endif()
