#include "device/ErrorKeys.h"
#include "device/Links.h"

#include "base/Log.h"
#include "base/Strings.h"

// clang-format off
#include <windows.h>
#include <initguid.h>
#include <devguid.h>
#include <devpkey.h>
#include <cfgmgr32.h>
#include <setupapi.h>
// clang-format on

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <mutex>
#include <system_error>
#include <thread>

namespace b2op::device
{

namespace log = base::log;
using base::fail;

namespace
{

std::string systemMessage(DWORD code)
{
    return fmt::format("{} ({})", base::fromWide(base::toWide(std::system_category().message(static_cast<int>(code)))),
                       code);
}

// ── List ─────────────────────────────────────────────────────────────────────────────────

class DeviceSet
{
  public:
    DeviceSet() : m_handle(::SetupDiGetClassDevsW(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT)) {}
    ~DeviceSet()
    {
        if (m_handle != INVALID_HANDLE_VALUE)
            ::SetupDiDestroyDeviceInfoList(m_handle);
    }
    DeviceSet(const DeviceSet&) = delete;
    DeviceSet& operator=(const DeviceSet&) = delete;
    HDEVINFO get() const { return m_handle; }

  private:
    HDEVINFO m_handle;
};

/// "COM3"
std::string portName(HDEVINFO devices, SP_DEVINFO_DATA& device)
{
    const HKEY key = ::SetupDiOpenDevRegKey(devices, &device, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (key == INVALID_HANDLE_VALUE)
        return {};
    wchar_t name[64] = {};
    DWORD size = sizeof name - sizeof(wchar_t);
    const LSTATUS result = ::RegQueryValueExW(key, L"PortName", nullptr, nullptr, reinterpret_cast<BYTE*>(name), &size);
    ::RegCloseKey(key);
    return result == ERROR_SUCCESS ? base::fromWide(name) : std::string();
}

std::string textProperty(DEVINST device, const DEVPROPKEY& key)
{
    wchar_t text[256] = {};
    DEVPROPTYPE type = 0;
    ULONG size = sizeof text - sizeof(wchar_t);
    const CONFIGRET result = ::CM_Get_DevNode_PropertyW(device, &key, &type, reinterpret_cast<BYTE*>(text), &size, 0);
    return result == CR_SUCCESS && type == DEVPROP_TYPE_STRING ? base::fromWide(text) : std::string();
}

std::string instanceId(DEVINST device)
{
    wchar_t text[MAX_DEVICE_ID_LEN + 1] = {};
    return ::CM_Get_Device_IDW(device, text, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS ? base::fromWide(text) : std::string();
}

std::uint16_t hexAfter(const std::string& text, std::string_view mark)
{
    const std::size_t at = text.find(mark);
    std::uint16_t value = 0;
    if (at != std::string::npos)
        std::from_chars(text.data() + at + mark.size(), text.data() + std::min(at + mark.size() + 4, text.size()),
                        value, 16);
    return value;
}

/// Fills in what the USB device says about itself. False for a port that is no USB device.
///
/// Its id is "USB\VID_303A&PID_1001\<serial number>". A device with several functions has one
/// more level, "USB\VID_303A&PID_1001&MI_00\<some number>", whose parent it is.
bool describeUsb(DEVINST device, SerialPort& port)
{
    std::string id = instanceId(device);
    port.product = textProperty(device, DEVPKEY_Device_BusReportedDeviceDesc);
    if (id.contains("&MI_"))
    {
        DEVINST parent = 0;
        if (::CM_Get_Parent(&parent, device, 0) == CR_SUCCESS)
        {
            device = parent;
            id = instanceId(parent);
        }
    }
    const bool ftdi = id.starts_with("FTDIBUS\\");
    if (!ftdi && !id.starts_with("USB\\"))
        return false;
    port.vendorId = hexAfter(id, "VID_");
    port.productId = hexAfter(id, "PID_");
    const std::string last = id.substr(id.rfind('\\') + 1);
    // Windows makes up a number with "&" for a device without one of its own.
    if (!ftdi && !last.contains('&'))
        port.serialNumber = last;
    port.location = textProperty(device, DEVPKEY_Device_LocationInfo);
    return true;
}

// ── Transport ────────────────────────────────────────────────────────────────────────────

/// A handle of Windows that closes itself.
class Handle
{
  public:
    explicit Handle(HANDLE handle = nullptr) : m_handle(handle) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return m_handle; }
    explicit operator bool() const { return m_handle && m_handle != INVALID_HANDLE_VALUE; }
    void reset(HANDLE handle = nullptr)
    {
        if (*this)
            ::CloseHandle(m_handle);
        m_handle = handle;
    }

  private:
    HANDLE m_handle;
};

class SerialTransport final : public Transport
{
  public:
    explicit SerialTransport(const SerialPort& port) : m_path(port.path), m_converter(!port.isEspressif()) {}
    ~SerialTransport() override { close(); }

    LinkKind kind() const override { return LinkKind::Serial; }
    std::string name() const override { return m_path; }
    bool mayReplay() const override { return m_converter; }

    base::Result<> open(Callbacks callbacks, std::stop_token) override
    {
        const std::wstring file = L"\\\\.\\" + base::toWide(m_path); // needed from COM10 on
        m_port.reset(::CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OVERLAPPED, nullptr));
        if (!m_port)
            return openError(::GetLastError());

        ::SetupComm(m_port.get(), 16 * 1024, 16 * 1024);
        DCB settings{};
        settings.DCBlength = sizeof settings;
        if (!::GetCommState(m_port.get(), &settings))
            return openError(::GetLastError());
        settings.BaudRate = 115200;
        settings.ByteSize = 8;
        settings.Parity = NOPARITY;
        settings.StopBits = ONESTOPBIT;
        settings.fBinary = TRUE;
        settings.fParity = FALSE;
        settings.fOutxCtsFlow = settings.fOutxDsrFlow = FALSE;
        settings.fDsrSensitivity = FALSE;
        settings.fOutX = settings.fInX = FALSE;
        settings.fNull = settings.fErrorChar = settings.fAbortOnError = FALSE;
        // Boards with a USB-serial converter use these two lines to reset the chip, but only
        // when they differ in one way: RTS on, DTR off. Hubs with their own USB take DTR as a
        // sign that somebody listens. So both are on, and DTR is the first to come and the
        // last to go.
        settings.fDtrControl = DTR_CONTROL_ENABLE;
        settings.fRtsControl = RTS_CONTROL_DISABLE;
        if (!::SetCommState(m_port.get(), &settings))
            return openError(::GetLastError());
        ::EscapeCommFunction(m_port.get(), SETRTS);

        // Reading returns as soon as anything is there, and after a second without anything.
        COMMTIMEOUTS timeouts{};
        timeouts.ReadIntervalTimeout = MAXDWORD;
        timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
        timeouts.ReadTotalTimeoutConstant = 1000;
        timeouts.WriteTotalTimeoutConstant = 3000;
        ::SetCommTimeouts(m_port.get(), &timeouts);
        ::PurgeComm(m_port.get(), PURGE_RXCLEAR | PURGE_TXCLEAR);

        m_stop.reset(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
        m_open = true;
        m_thread = std::jthread(
            [this, callbacks = std::move(callbacks)](const std::stop_token& stop) { read(callbacks, stop); });
        return {};
    }

    void close() override
    {
        if (m_thread.joinable())
        {
            m_thread.request_stop();
            ::SetEvent(m_stop.get());
            m_thread.join();
        }
        m_open = false;
        const std::lock_guard lock(m_mutex);
        if (m_port)
        {
            ::EscapeCommFunction(m_port.get(), CLRRTS);
            ::EscapeCommFunction(m_port.get(), CLRDTR);
        }
        m_port.reset();
    }

    base::Result<> write(ByteView bytes) override
    {
        const std::lock_guard lock(m_mutex);
        const Handle done(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
        while (!bytes.empty())
        {
            if (!m_open)
                return fail(errors::kLost, "The port is closed");
            OVERLAPPED operation{};
            operation.hEvent = done.get();
            DWORD count = 0;
            const BOOL started =
                ::WriteFile(m_port.get(), bytes.data(), static_cast<DWORD>(bytes.size()), nullptr, &operation);
            if ((!started && ::GetLastError() != ERROR_IO_PENDING) ||
                !::GetOverlappedResult(m_port.get(), &operation, &count, TRUE))
                return fail(errors::kLost, systemMessage(::GetLastError()));
            if (count == 0)
                return fail(errors::kNoAnswer, "The port takes no data");
            bytes = bytes.subspan(count);
        }
        return {};
    }

  private:
    base::Result<> openError(DWORD code)
    {
        m_port.reset();
        const std::string detail = m_path + ": " + systemMessage(code);
        const char* key = errors::kPortFailed;
        if (code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION)
            key = errors::kPortBusy;
        else if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND || code == ERROR_DEVICE_NOT_CONNECTED)
            key = errors::kPortGone;
        return fail(key, detail, {{"port", m_path}});
    }

    void read(const Callbacks& callbacks, const std::stop_token& stop)
    {
        const Handle arrived(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
        std::uint8_t buffer[4096];
        while (!stop.stop_requested())
        {
            OVERLAPPED operation{};
            operation.hEvent = arrived.get();
            if (!::ReadFile(m_port.get(), buffer, sizeof buffer, nullptr, &operation) &&
                ::GetLastError() != ERROR_IO_PENDING)
                break;
            const HANDLE events[] = {arrived.get(), m_stop.get()};
            if (::WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0)
                ::CancelIoEx(m_port.get(), &operation);
            DWORD count = 0;
            if (!::GetOverlappedResult(m_port.get(), &operation, &count, TRUE))
                break;
            if (count > 0)
            {
                callbacks.data({buffer, count});
                continue;
            }
            // Some drivers go on returning nothing after the device was unplugged.
            DWORD problems = 0;
            COMSTAT state{};
            if (!::ClearCommError(m_port.get(), &problems, &state))
                break;
        }
        if (stop.stop_requested())
            return;
        log::debug("{}: the link broke: {}", m_path, systemMessage(::GetLastError()));
        m_open = false;
        callbacks.lost();
    }

    const std::string m_path;
    const bool m_converter;
    Handle m_port;
    Handle m_stop;
    std::mutex m_mutex;
    std::atomic<bool> m_open = false;
    std::jthread m_thread;
};

class WindowsSerialPorts final : public SerialPorts
{
  public:
    std::vector<SerialPort> list() override
    {
        std::vector<SerialPort> ports;
        const DeviceSet devices;
        SP_DEVINFO_DATA device{};
        device.cbSize = sizeof device;
        for (DWORD i = 0; ::SetupDiEnumDeviceInfo(devices.get(), i, &device); ++i)
        {
            SerialPort port{.path = portName(devices.get(), device)};
            if (port.path.starts_with("COM") && describeUsb(device.DevInst, port))
                ports.push_back(std::move(port));
        }
        // COM3 before COM10.
        std::ranges::sort(ports, {}, [](const SerialPort& port) { return std::pair(port.path.size(), port.path); });
        return ports;
    }

    /// Windows lets every user open them.
    base::Result<> check(const SerialPort&) override { return {}; }

    std::unique_ptr<Transport> transport(const SerialPort& port) override
    {
        return std::make_unique<SerialTransport>(port);
    }
};

} // namespace

std::unique_ptr<SerialPorts> systemSerialPorts()
{
    return std::make_unique<WindowsSerialPorts>();
}

} // namespace b2op::device
