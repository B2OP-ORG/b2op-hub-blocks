#include "device/ErrorKeys.h"
#include "device/Links.h"

#include "TestSupport.h"

#include <doctest/doctest.h>

#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <thread>

using namespace b2op;
using namespace b2op::device;
using namespace std::chrono_literals;

namespace
{

/// The other end of a serial line, as a program.
struct Terminal
{
    Terminal() : master(::posix_openpt(O_RDWR | O_NOCTTY))
    {
        REQUIRE(::grantpt(master) == 0);
        REQUIRE(::unlockpt(master) == 0);
        path = ::ptsname(master);
    }
    ~Terminal() { hangUp(); }
    void hangUp()
    {
        if (master >= 0)
            ::close(master);
        master = -1;
    }
    std::string read(std::size_t size) const
    {
        std::string text(size, '\0');
        std::size_t done = 0;
        pollfd ready{master, POLLIN, 0};
        while (done < size && ::poll(&ready, 1, 2000) > 0)
        {
            const ssize_t count = ::read(master, text.data() + done, size - done);
            if (count <= 0)
                break;
            done += static_cast<std::size_t>(count);
        }
        text.resize(done);
        return text;
    }
    int master;
    std::string path;
};

struct Receiver
{
    Transport::Callbacks callbacks()
    {
        return {.data =
                    [this](ByteView bytes) {
                        const std::lock_guard lock(mutex);
                        text += asText(bytes);
                    },
                .lost = [this] { ++lost; }};
    }
    bool waitFor(const std::string& wanted)
    {
        for (int i = 0; i < 2000; ++i)
        {
            {
                const std::lock_guard lock(mutex);
                if (text == wanted)
                    return true;
            }
            std::this_thread::sleep_for(1ms);
        }
        return false;
    }
    std::mutex mutex;
    std::string text;
    std::atomic<int> lost = 0;
};

} // namespace

TEST_CASE("A serial port moves every byte unchanged")
{
    const Terminal terminal;
    Receiver receiver;
    const std::unique_ptr<Transport> port = systemSerialPorts()->transport({.path = terminal.path});
    REQUIRE(port->open(receiver.callbacks(), {}));
    CHECK(port->kind() == LinkKind::Serial);

    std::string all;
    for (int i = 0; i < 256; ++i)
        all += static_cast<char>(i);
    REQUIRE(::write(terminal.master, all.data(), all.size()) == 256);
    CHECK(receiver.waitFor(all));

    std::string large;
    for (int i = 0; i < 400; ++i)
        large += all;
    std::jthread writer([&] { CHECK(port->write(asBytes(large))); });
    CHECK(terminal.read(large.size()) == large);
    writer.join();
    port->close();
    CHECK(receiver.lost == 0);
    CHECK(port->write(asBytes("x")).error().key == errors::kLost);
}

TEST_CASE("A serial port that disappears")
{
    Terminal terminal;
    Receiver receiver;
    const std::unique_ptr<Transport> port = systemSerialPorts()->transport({.path = terminal.path});
    REQUIRE(port->open(receiver.callbacks(), {}));
    terminal.hangUp();
    for (int i = 0; i < 2000 && receiver.lost == 0; ++i)
        std::this_thread::sleep_for(1ms);
    CHECK(receiver.lost == 1);
    CHECK_FALSE(port->write(asBytes("x")));
    port->close();
    CHECK(receiver.lost == 1);
}

TEST_CASE("Serial ports that cannot be opened")
{
    const auto keyFor = [](const std::string& path) {
        Receiver receiver;
        const base::Result<> opened = systemSerialPorts()->transport({.path = path})->open(receiver.callbacks(), {});
        return opened ? std::string("opened") : opened.error().key;
    };
    CHECK(keyFor("/dev/ttyNONE") == errors::kPortGone);
    CHECK(keyFor("/dev/null") == errors::kPortFailed);
    if (::geteuid() != 0) // root may open everything
    {
        const test::TemporaryDirectory folder;
        const std::string forbidden = folder.path() / "port";
        ::close(::open(forbidden.c_str(), O_CREAT | O_WRONLY, 0));
        CHECK(keyFor(forbidden) == errors::kPortDenied);
    }

    const Terminal terminal;
    Receiver receiver;
    const std::unique_ptr<Transport> first = systemSerialPorts()->transport({.path = terminal.path});
    REQUIRE(first->open(receiver.callbacks(), {}));
    CHECK(keyFor(terminal.path) == errors::kPortBusy);
    first->close();
    CHECK(keyFor(terminal.path) == "opened");
}

TEST_CASE("The list of serial ports has USB devices only")
{
    for (const SerialPort& port : systemSerialPorts()->list())
    {
        CHECK(port.path.starts_with("/dev/tty"));
        CHECK(port.vendorId != 0);
        CHECK_FALSE(port.location.empty());
    }
}
