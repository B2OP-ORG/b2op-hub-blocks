# Projects on hubs: upload, run, reload, stop, auto-reload, open from hub. No GUI.
set(_firmware_files "${CMAKE_SOURCE_DIR}/../src/device/firmwareFs.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_firmware_files}")
file(READ "${_firmware_files}" B2OP_FIRMWARE_FILES)
configure_file(FirmwareFilesData.h.in "${CMAKE_CURRENT_BINARY_DIR}/FirmwareFilesData.h" @ONLY)
unset(B2OP_FIRMWARE_FILES)

b2op_add_module(run
    SOURCES
        AutoReload.cpp
        DeviceSync.cpp
        FirmwareFiles.cpp
        RunPlan.cpp
        Runner.cpp
        UploadRecords.cpp
    DEPENDS b2op_base b2op_device b2op_i18n b2op_project)
target_include_directories(b2op_run PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
