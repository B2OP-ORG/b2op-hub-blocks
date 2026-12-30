#include "device/ErrorKeys.h"
#include "device/Links.h"

#include "base/Files.h"
#include "base/Log.h"
#include "base/Strings.h"

#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

namespace b2op::device
{

namespace fs = std::filesystem;
namespace log = base::log;
using base::fail;

namespace
{

// ── List ─────────────────────────────────────────────────────────────────────────────────

/// First line of a file in /sys, or an empty text.
std::string attribute(const fs::path& folder, const char* name)
{
    const base::Result<std::string> content = base::readFile(folder / name);
    return content ? std::string(base::trim(*content)) : std::string();
}

std::uint16_t hexAttribute(const fs::path& folder, const char* name)
{
    const std::string text = attribute(folder, name);
    std::uint16_t value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value, 16);
    return value;
}

/// Folder of the USB device that a tty belongs to. Other serial ports have none.
fs::path usbDevice(const fs::path& tty)
{
    std::error_code error;
    for (fs::path folder = fs::canonical(tty / "device", error); !error && folder.has_relative_path();
         folder = folder.parent_path())
    {
        if (fs::exists(folder / "idVendor", error))
            return folder;
    }
    return {};
}

// ── Transport ────────────────────────────────────────────────────────────────────────────

class FileDescriptor
{
  public:
    FileDescriptor() = default;
    explicit FileDescriptor(int number) : m_number(number) {}
    ~FileDescriptor() { reset(); }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    int get() const { return m_number; }
    void reset(int number = -1)
    {
        if (m_number >= 0)
            ::close(m_number);
        m_number = number;
    }

  private:
    int m_number = -1;
};

/// Name of the group that may use the file, for the explanation.
std::string groupOf(const std::string& path)
{
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0)
        return {};
    const group* const entry = ::getgrgid(info.st_gid);
    return entry ? entry->gr_name : "";
}

base::Result<> openError(const std::string& path, int code)
{
    const std::string detail = path + ": " + std::strerror(code);
    switch (code)
    {
    case EACCES:
    case EPERM:
        return fail(errors::kPortDenied, detail, {{"port", path}, {"group", groupOf(path)}});
    case EBUSY:
        return fail(errors::kPortBusy, detail, {{"port", path}});
    case ENOENT:
    case ENODEV:
    case ENXIO:
        return fail(errors::kPortGone, detail, {{"port", path}});
    default:
        return fail(errors::kPortFailed, detail, {{"port", path}});
    }
}

class SerialTransport final : public Transport
{
  public:
    explicit SerialTransport(const SerialPort& port) : m_path(port.path), m_converter(!port.isEspressif()) {}
    ~SerialTransport() override { close(); }

    LinkKind kind() const override { return LinkKind::Serial; }
    std::string name() const override { return fs::path(m_path).filename(); }
    bool mayReplay() const override { return m_converter; }

    base::Result<> open(Callbacks callbacks, std::stop_token) override
    {
        m_port.reset(::open(m_path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC));
        if (m_port.get() < 0)
            return openError(errno);
        // Both, because other programs know only one of them.
        if (::flock(m_port.get(), LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK)
        {
            m_port.reset();
            return openError(EBUSY);
        }
        ::ioctl(m_port.get(), TIOCEXCL);

        termios settings{};
        if (::tcgetattr(m_port.get(), &settings) != 0)
            return openError(errno);
        ::cfmakeraw(&settings);
        settings.c_cflag &= ~static_cast<tcflag_t>(CSTOPB | CRTSCTS);
        settings.c_cflag |= CLOCAL | CREAD;
        settings.c_cc[VMIN] = 1;
        settings.c_cc[VTIME] = 0;
        ::cfsetispeed(&settings, B115200);
        ::cfsetospeed(&settings, B115200);
        if (::tcsetattr(m_port.get(), TCSANOW, &settings) != 0)
            return openError(errno);

        // Boards with a USB-serial converter use these two lines to reset the chip, but only
        // when they differ. Linux switches both on at once when a port is opened, and both off
        // when it is closed. Hubs with their own USB take the first of them as a sign that
        // somebody listens. So both stay on, and are never changed one after the other.
        int lines = TIOCM_DTR | TIOCM_RTS;
        ::ioctl(m_port.get(), TIOCMBIS, &lines);

        m_wake.reset(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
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
            const std::uint64_t one = 1;
            (void)!::write(m_wake.get(), &one, sizeof one);
            m_thread.join();
        }
        m_open = false;
        const std::lock_guard lock(m_mutex);
        if (m_port.get() >= 0)
            ::ioctl(m_port.get(), TIOCNXCL); // stays otherwise if somebody else has it open
        m_port.reset();
    }

    base::Result<> write(ByteView bytes) override
    {
        const std::lock_guard lock(m_mutex);
        while (!bytes.empty())
        {
            if (!m_open)
                return fail(errors::kLost, "The port is closed");
            const ssize_t count = ::write(m_port.get(), bytes.data(), bytes.size());
            if (count > 0)
            {
                bytes = bytes.subspan(static_cast<std::size_t>(count));
                continue;
            }
            if (count < 0 && errno != EAGAIN && errno != EINTR)
                return fail(errors::kLost, std::strerror(errno));
            constexpr int milliseconds = 3000;
            pollfd ready{m_port.get(), POLLOUT, 0};
            if (::poll(&ready, 1, milliseconds) == 0)
                return fail(errors::kNoAnswer, "The port takes no data");
        }
        return {};
    }

  private:
    base::Result<> openError(int code) const { return device::openError(m_path, code); }

    void read(const Callbacks& callbacks, const std::stop_token& stop)
    {
        std::uint8_t buffer[4096];
        while (!stop.stop_requested())
        {
            pollfd events[] = {{m_port.get(), POLLIN, 0}, {m_wake.get(), POLLIN, 0}};
            if (::poll(events, 2, -1) < 0 && errno != EINTR)
                break;
            if (events[1].revents)
                continue;
            if (!events[0].revents)
                continue;
            const ssize_t count = ::read(m_port.get(), buffer, sizeof buffer);
            if (count > 0)
                callbacks.data({buffer, static_cast<std::size_t>(count)});
            else if (count == 0 || (errno != EAGAIN && errno != EINTR))
                break; // unplugged
        }
        if (stop.stop_requested())
            return;
        log::debug("{}: the link broke", m_path);
        m_open = false;
        callbacks.lost();
    }

    const std::string m_path;
    const bool m_converter;
    FileDescriptor m_port;
    FileDescriptor m_wake;
    std::mutex m_mutex;
    std::atomic<bool> m_open = false;
    std::jthread m_thread;
};

class LinuxSerialPorts final : public SerialPorts
{
  public:
    base::Result<> check(const SerialPort& port) override
    {
        return ::access(port.path.c_str(), R_OK | W_OK) == 0 ? base::Result<>{} : openError(port.path, errno);
    }

    std::vector<SerialPort> list() override
    {
        std::vector<SerialPort> ports;
        std::error_code error;
        for (const fs::directory_entry& tty : fs::directory_iterator("/sys/class/tty", error))
        {
            const std::string name = tty.path().filename();
            // The names of USB devices; there are dozens of others.
            if (!name.starts_with("ttyACM") && !name.starts_with("ttyUSB"))
                continue;
            const fs::path device = usbDevice(tty.path());
            if (device.empty())
                continue;
            ports.push_back({.path = "/dev/" + name,
                             .product = attribute(device, "product"),
                             .vendorId = hexAttribute(device, "idVendor"),
                             .productId = hexAttribute(device, "idProduct"),
                             .serialNumber = attribute(device, "serial"),
                             .location = device.filename()});
        }
        std::ranges::sort(ports, {}, &SerialPort::path);
        return ports;
    }

    std::unique_ptr<Transport> transport(const SerialPort& port) override
    {
        return std::make_unique<SerialTransport>(port);
    }
};

} // namespace

std::unique_ptr<SerialPorts> systemSerialPorts()
{
    return std::make_unique<LinuxSerialPorts>();
}

} // namespace b2op::device
