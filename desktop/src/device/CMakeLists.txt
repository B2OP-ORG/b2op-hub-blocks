# Hubs: protocol, links, sessions, console log, the simulated hub. No GUI.
b2op_add_module(device
    SOURCES
        Board.cpp
        Connection.cpp
        Connection.h
        ConsoleLog.cpp
        DeviceManager.cpp
        HubClient.cpp
        KnownDevices.cpp
        Reconnect.cpp
        RemoteSender.cpp
        Session.cpp
        Worker.h
        link/Links.cpp
        protocol/Features.cpp
        protocol/Framing.cpp
        protocol/Messages.cpp
        protocol/Remote.cpp
        sim/MockHub.cpp
    LINUX_SOURCES
        ../platform/linux/BluetoothLinux.cpp
        ../platform/linux/SdBus.cpp
        ../platform/linux/SdBus.h
        ../platform/linux/SerialLinux.cpp
    WINDOWS_SOURCES
        ../platform/windows/BluetoothWindows.cpp
        ../platform/windows/SerialWindows.cpp
        ../platform/windows/WinRtBluetooth.h
    DEPENDS b2op_base b2op_i18n)
if(WIN32)
    target_link_libraries(b2op_device PRIVATE setupapi cfgmgr32 advapi32)
    # Older versions of MinGW lack some of the headers. Then everything works but Bluetooth.
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_LIBRARIES runtimeobject)
    set(CMAKE_REQUIRED_INCLUDES "${CMAKE_SOURCE_DIR}/src/platform/windows")
    check_cxx_source_compiles("
        #include \"WinRtBluetooth.h\"
        using namespace ABI::Windows::Devices::Bluetooth;
        using namespace ABI::Windows::Foundation;
        int main()
        {
            Microsoft::WRL::ComPtr<IAsyncOperation<GenericAttributeProfile::GattDeviceServicesResult*>> services;
            Microsoft::WRL::ComPtr<IAsyncOperation<ABI::Windows::Devices::Radios::Radio*>> radio;
            Microsoft::WRL::ComPtr<Advertisement::IBluetoothLEAdvertisementWatcher> watcher;
            Microsoft::WRL::ComPtr<GenericAttributeProfile::IGattSession> session;
            return RoInitialize(RO_INIT_MULTITHREADED);
        }
        " B2OP_HAS_WINRT_BLUETOOTH)
    unset(CMAKE_REQUIRED_LIBRARIES)
    unset(CMAKE_REQUIRED_INCLUDES)
    if(B2OP_HAS_WINRT_BLUETOOTH)
        target_compile_definitions(b2op_device PRIVATE B2OP_HAS_WINRT_BLUETOOTH=1)
        target_link_libraries(b2op_device PRIVATE runtimeobject)
    else()
        message(WARNING "The Windows headers have no Bluetooth: it will be missing in this build.")
    endif()
else()
    # Only its header: the library is loaded when Bluetooth is used, see SdBus.h.
    find_path(B2OP_SYSTEMD_INCLUDE systemd/sd-bus.h)
    if(NOT B2OP_SYSTEMD_INCLUDE)
        message(FATAL_ERROR "systemd/sd-bus.h is missing. Install libsystemd-dev (Debian) or systemd-libs (Arch).")
    endif()
    target_include_directories(b2op_device SYSTEM PRIVATE "${B2OP_SYSTEMD_INCLUDE}")
    target_link_libraries(b2op_device PRIVATE ${CMAKE_DL_LIBS})
endif()
