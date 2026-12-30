#include "TestList.h"

#include "device/ErrorKeys.h"
#include "device/Messages.h"

#include <algorithm>
#include <cmath>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::Bytes;
using device::Command;
using device::encodeCommand;

namespace
{

/// Only these are sockets: the others are built-in devices.
constexpr std::uint8_t kSockets = 6;
/// Mode of all motors with a rotation sensor that reports their position in degrees.
constexpr std::uint8_t kPosition = 2;
constexpr std::uint8_t kBrake = 127;

struct Plugged
{
    std::uint8_t port = 0;
    std::uint16_t type = 0;
};

bool isMotor(std::uint16_t type)
{
    return type == 1 || type == 2 || (type >= 46 && type <= 49) || type == 38 || type == 39 || type == 41 ||
           type == 75 || type == 76;
}

bool hasEncoder(std::uint16_t type)
{
    return isMotor(type) && type != 1 && type != 2 && type != 39 && type != 41;
}

/// The number that the device on a port has, or nothing if the board has no such port.
std::optional<std::uint16_t> typeOn(Context& t, std::uint8_t port)
{
    const base::Result<Bytes> answer = t.hub().command(encodeCommand(Command::PortGetDeviceType, {port}));
    if (!answer && answer.error().key == device::errors::kHub && answer.error().detail.contains("bad port"))
        return std::nullopt;
    const std::optional<std::uint16_t> type = device::decodeDeviceType(t.need(answer));
    t.check(type.has_value(), "the answer is too short");
    return type;
}

std::vector<Plugged> plugged(Context& t)
{
    std::vector<Plugged> result;
    for (std::uint8_t port = 0; port < kSockets; ++port)
    {
        if (const std::uint16_t type = typeOn(t, port).value_or(0))
            result.push_back({port, type});
    }
    return result;
}

std::string list(Context& t, const std::vector<Plugged>& devices)
{
    std::string text;
    for (const Plugged& device : devices)
        text += fmt::format("{}{}: type {}", text.empty() ? "" : ", ", t.board().portName(device.port), device.type);
    return text.empty() ? "nothing plugged in" : text;
}

/// A function for waitForUser() that looks at the ports only now and then.
auto nowAndThen(std::function<bool()> look)
{
    return [look = std::move(look), next = Clock::time_point{}]() mutable {
        if (Clock::now() < next)
            return false;
        next = Clock::now() + 200ms;
        return look();
    };
}

// ── Without anybody's help ───────────────────────────────────────────────────────────────

std::string types(Context& t)
{
    const std::vector<Plugged> devices = plugged(t);
    int sockets = 0;
    for (std::uint8_t port = 0; port < kSockets; ++port)
        sockets += typeOn(t, port).has_value();
    t.check(sockets > 0, "the board has no ports");
    for (const std::uint8_t builtIn : {6, 7, 8})
        (void)typeOn(t, builtIn);
    if (!t.isSimulated())
    {
        for (const Plugged& device : devices)
        {
            const std::string type =
                t.value(fmt::format("__import__('hub').ports.{}.getDeviceType()", t.board().portName(device.port)));
            t.check(type == std::to_string(device.type), "port {}: Python says {}, the protocol {}",
                    t.board().portName(device.port), type, device.type);
        }
    }
    return fmt::format("{} ports, {}", sockets, list(t, devices));
}

std::string values(Context& t)
{
    const std::vector<Plugged> devices = plugged(t);
    if (devices.empty())
        Context::skip("nothingPlugged");
    std::string note;
    for (const Plugged& device : devices)
    {
        const std::string name = t.board().portName(device.port);
        const std::vector<float> values =
            device::decodePortValue(t.need(t.hub().command(encodeCommand(Command::PortGetValue, {device.port, 0, 0}))));
        t.check(!values.empty() && std::isfinite(values[0]), "port {} gives no value", name);
        if (t.isSimulated())
            continue;
        const std::string modes =
            t.python(fmt::format("import hub\n"
                                 "p=hub.ports.{}\n"
                                 "assert p.isDeviceConnected() and p.device() is not None,'gone'\n"
                                 "n=p.getModeCount()\n"
                                 "assert p.getInfoStr(),'no description'\n"
                                 "print(p.device().name(),'modes:',"
                                 "' '.join(p.getMode(i).name for i in range(n)),end='')",
                                 name));
        note += fmt::format("{}{}: {}", note.empty() ? "" : "; ", name, modes);
    }
    return note;
}

std::string handles(Context& t)
{
    t.python("import hub\n"
             "from lpf2 import devices as d\n"
             "n=0\n"
             "for q in 'ABCDEF':\n"
             " p=getattr(hub.ports,q,None)\n"
             " if p is None or p.isDeviceConnected(): continue\n"
             " n+=1\n"
             " assert p.device() is None,q+' is not empty'\n"
             " m=p.device(d.encoder_motor)\n"
             " assert isinstance(m,d.encoder_motor),q\n"
             " m.startPower(50)\n"
             " assert p.device(d.color_sensor).getReflectivity()==0,q+' has a value'\n"
             " p.disable()\n"
             " assert p.isDisabled(),q+' is not disabled'\n"
             " p.enable()\n"
             " assert not p.isDisabled(),q+' is still disabled'\n");
    return {};
}

/// A description of a motor that exists only in the hub's memory.
constexpr std::string_view kDescriptor = "import lpf2, time\n"
                                         "d = lpf2.device_descriptor()\n"
                                         "m = lpf2.mode()\n"
                                         "m.name = 'PWR'\n"
                                         "m.min, m.max = -100, 100\n"
                                         "m.format = 0\n"
                                         "m.dataSets = 1\n"
                                         "m.outMapping = 1\n"
                                         "d.modes = [m]\n"
                                         "p = lpf2.virtual.port()\n"
                                         "assert not p.isDeviceConnected(), 'a new port is not empty'\n"
                                         "got = []\n";

std::string pretend(Context& t)
{
    t.checkProgram(std::string(kDescriptor) +
                   "motor = lpf2.virtual.device(d)\n"
                   "motor.setWriteDataCallback(lambda mode, data, *more: got.append((mode, bytes(data))) or 0)\n"
                   "p.attachDevice(motor)\n"
                   "assert p.isDeviceConnected(), 'the device is not there'\n"
                   "assert p.getModeCount() == 1, '%d modes' % p.getModeCount()\n"
                   "p.writeData(0, b'\\x28')\n"
                   "time.sleep_ms(50)\n"
                   "assert got == [(0, b'\\x28')], 'the device got ' + str(got)\n"
                   "p.detachDevice()\n"
                   "assert not p.isDeviceConnected(), 'the device is still there'\n"
                   "from lpf2 import color, device_type\n"
                   "assert color.RED == 9 and device_type.HUB_LED == 23, 'constants'\n");
    return "lpf2 " + t.value("__import__('lpf2').__version__");
}

/// With a class of its own, as the documentation shows.
std::string pretendClass(Context& t)
{
    t.checkProgram(std::string(kDescriptor) + "class Motor(lpf2.virtual.device):\n"
                                              "    def startPower(self, pw):\n"
                                              "        got.append(pw)\n"
                                              "motor = Motor(d)\n"
                                              "p.attachDevice(motor)\n"
                                              "p.startPower(40)\n"
                                              "p.startPower(-100)\n"
                                              "time.sleep_ms(50)\n"
                                              "assert got == [40, -100], 'the motor got ' + str(got)\n"
                                              "p.detachDevice()\n");
    return {};
}

/// A port of its own kind. The hub's main task calls it, not only Python.
std::string portClass(Context& t)
{
    const device::ProtocolVersion needed{1, 8, 0};
    if (t.hub().hello().version < needed)
        Context::skip("oldFirmware"); // it restarts
    t.checkProgram("import lpf2, time, gc\n"
                   "got = []\n"
                   "class Port(lpf2.port):\n"
                   "    def __init__(self):\n"
                   "        super().__init__()\n"
                   "        self.n = 0\n"
                   "    def update(self):\n"
                   "        self.n += 1\n"
                   "    def startPower(self, pw):\n"
                   "        got.append(pw)\n"
                   "        super().startPower(pw)\n"
                   "    def deviceConnected(self):\n"
                   "        return self.n > 5\n"
                   "p = Port()\n"
                   "gc.collect()\n"
                   "time.sleep_ms(400)\n"
                   "assert p.n > 10, 'update() was called %d times' % p.n\n"
                   "p.startPower(40)\n"
                   "p.startSpeed(50)\n"
                   "assert got == [40], 'the port got ' + str(got)\n"
                   "assert p.isDeviceConnected(), 'deviceConnected() was not asked'\n"
                   "assert p.setMode(0) == 1, 'a mode without setMode()'\n"
                   "n = p.n\n"
                   "p.disable()\n"
                   "time.sleep_ms(50)\n"
                   "n = p.n\n"
                   "time.sleep_ms(50)\n"
                   "assert p.n == n, 'update() of a disabled port'\n"
                   "lpf2.port().startPower(1)\n");
    // An update() that does not end must not shut out the computer.
    t.startProgram("import lpf2, time\n"
                   "class Port(lpf2.port):\n"
                   "    def __init__(self):\n"
                   "        super().__init__()\n"
                   "    def update(self):\n"
                   "        print('endless')\n"
                   "        while True:\n"
                   "            pass\n"
                   "p = Port()\n"
                   "time.sleep(20)\n");
    t.waitForOutput("endless");
    t.stopProgram();
    return {};
}

// ── With somebody who plugs things in ────────────────────────────────────────────────────

std::string plug(Context& t)
{
    std::vector<Plugged> before = plugged(t);
    if (before.empty())
        t.waitForUser("plugIn", {}, nowAndThen([&] { return !plugged(t).empty(); }));
    before = plugged(t);
    t.waitForUser("unplug", {}, nowAndThen([&] { return plugged(t).size() < before.size(); }));
    before = plugged(t);
    t.waitForUser("plugIn", {}, nowAndThen([&] { return plugged(t).size() > before.size(); }));
    return list(t, plugged(t));
}

/// A motor for the test, with the user's permission to turn it.
std::uint8_t motor(Context& t)
{
    const auto find = [&]() -> std::optional<std::uint8_t> {
        const std::vector<Plugged> devices = plugged(t);
        const auto found = std::ranges::find_if(devices, [](const Plugged& d) { return hasEncoder(d.type); });
        return found == devices.end() ? std::nullopt : std::optional(found->port);
    };
    if (!find())
    {
        if (t.motorAllowed.has_value())
            Context::skip("noMotor"); // asked before
        t.motorAllowed = 0xFF;
        t.waitForUser("plugMotor", {}, nowAndThen([&] { return find().has_value(); }));
        t.sleep(1s); // it has to introduce itself first
    }
    const std::uint8_t port = find().value();
    if (t.motorAllowed != port)
    {
        t.ready("motorFree", {{"port", t.board().portName(port)}});
        t.motorAllowed = port;
    }
    return port;
}

/// The motor of a test. It stops at the end, also when something went wrong: nobody else would
/// stop it.
class Motor
{
  public:
    explicit Motor(Context& t) : m_context(t), m_port(motor(t)) {}
    ~Motor()
    {
        if (!m_context.isLost())
            (void)m_context.hub().command(encodeCommand(Command::MotorStartPower, {m_port, 0}));
    }
    Motor(const Motor&) = delete;
    Motor& operator=(const Motor&) = delete;
    operator std::uint8_t() const { return m_port; }

  private:
    Context& m_context;
    const std::uint8_t m_port;
};

/// In degrees from where preset() was called.
float position(Context& t, std::uint8_t port)
{
    const std::vector<float> values =
        device::decodePortValue(t.need(t.hub().command(encodeCommand(Command::PortGetValue, {port, kPosition, 0}))));
    t.check(!values.empty(), "the motor gives no position");
    return values[0] - t.motorZero;
}

/// Calls the current position 0.
void preset(Context& t, std::uint8_t port)
{
    Bytes command = encodeCommand(Command::MotorPresetEncoder, {port});
    device::appendBig(command, 0, 4);
    t.need(t.hub().command(command));
    t.sleep(200ms);
    // The hub counts from there for its commands, but the motor goes on telling its own number.
    t.motorZero += position(t, port);
}

void power(Context& t, std::uint8_t port, int percent)
{
    t.need(t.hub().command(
        encodeCommand(Command::MotorStartPower, {port, static_cast<std::uint8_t>(static_cast<std::int8_t>(percent))})));
}

/// Waits until the motor stands still, and returns where.
float standstill(Context& t, std::uint8_t port, std::chrono::milliseconds limit = 5s)
{
    float last = position(t, port);
    int still = 0;
    for (const auto end = Clock::now() + limit; Clock::now() < end;)
    {
        t.sleep(100ms);
        const float now = position(t, port);
        still = std::abs(now - last) < 1 ? still + 1 : 0;
        last = now;
        if (still >= 4)
            return last;
    }
    t.fail("the motor does not stop, it is at {:.0f} degrees", last);
}

std::string motorPower(Context& t)
{
    const Motor port(t);
    preset(t, port);
    power(t, port, 60);
    t.sleep(700ms);
    const float forward = position(t, port);
    t.check(forward > 40, "it turned by {:.0f} degrees with a power of 60", forward);
    // The other way at once, without a stop between.
    power(t, port, -60);
    t.sleep(300ms);
    const float top = position(t, port);
    t.sleep(500ms);
    const float back = position(t, port);
    power(t, port, 0);
    standstill(t, port);
    t.check(back < top - 40, "it turned by {:.0f} degrees with a power of -60", back - top);
    return fmt::format("{:.0f} degrees in 0.7 s", forward);
}

std::string motorSpeed(Context& t)
{
    const Motor port(t);
    const auto speed = [&](int percent) {
        t.need(t.hub().command(encodeCommand(
            Command::MotorStartSpeed, {port, static_cast<std::uint8_t>(static_cast<std::int8_t>(percent)), 100})));
        t.sleep(500ms); // until it is that fast
        const float from = position(t, port);
        const auto start = Clock::now();
        t.sleep(600ms);
        const float turned = position(t, port) - from;
        return turned / std::chrono::duration<float>(Clock::now() - start).count();
    };
    for (const Command ramp : {Command::MotorSetAccTime, Command::MotorSetDecTime})
        t.need(t.hub().command(encodeCommand(ramp, {port, 0, 100, 0})));
    const float slow = speed(30);
    const float fast = speed(70);
    const float back = speed(-30);
    power(t, port, 0);
    standstill(t, port);
    t.check(slow > 20 && fast > 1.5F * slow && back < -20,
            "speeds of 30, 70 and -30 are {:.0f}, {:.0f} and {:.0f} degrees/s", slow, fast, back);
    return fmt::format("{:.0f}, {:.0f} and {:.0f} degrees/s", slow, fast, back);
}

std::string motorTime(Context& t)
{
    const Motor port(t);
    preset(t, port);
    const auto start = Clock::now();
    Bytes command = encodeCommand(Command::MotorStartSpeedTime, {port});
    device::appendBig(command, 800, 2);
    device::append(command, Bytes{50, 100, kBrake});
    t.need(t.hub().command(command));
    t.sleep(600ms);
    const float before = position(t, port);
    t.sleep(80ms);
    t.check(position(t, port) > before, "it stopped before its time");
    const float end = standstill(t, port);
    const double took = std::chrono::duration<double>(Clock::now() - start).count();
    t.check(end > 40 && took < 3, "it turned by {:.0f} degrees and stood still after {:.1f} s", end, took);
    return fmt::format("{:.0f} degrees in 0.8 s", end);
}

std::string motorDegrees(Context& t)
{
    const Motor port(t);
    std::string note;
    for (const int speed : {50, -50})
    {
        preset(t, port);
        Bytes command = encodeCommand(Command::MotorStartSpeedDeg, {port});
        device::appendBig(command, 360, 4);
        device::append(command, Bytes{static_cast<std::uint8_t>(static_cast<std::int8_t>(speed)), 100, kBrake});
        t.need(t.hub().command(command));
        t.sleep(300ms);
        const float end = standstill(t, port, 8s);
        const float wanted = speed > 0 ? 360 : -360;
        t.check(std::abs(end - wanted) < 25, "it turned by {:.0f} instead of {:.0f} degrees", end, wanted);
        note += fmt::format("{}{:.0f}", note.empty() ? "" : " and ", end);
    }
    return note + " degrees";
}

std::string motorPosition(Context& t)
{
    const Motor port(t);
    preset(t, port);
    std::string note;
    // At first it is there already, and has only to brake.
    for (const int wanted : {0, 180, -90, 0})
    {
        Bytes command = encodeCommand(Command::MotorGotoAbsPos, {port});
        device::appendBig(command, static_cast<std::uint32_t>(wanted), 4);
        device::append(command, Bytes{50, 100, kBrake});
        t.need(t.hub().command(command));
        t.sleep(300ms);
        const float end = standstill(t, port, 8s);
        t.check(std::abs(end - static_cast<float>(wanted)) < 20, "it went to {:.0f} instead of {} degrees", end,
                wanted);
        note += fmt::format("{}{:.0f}", note.empty() ? "" : ", ", end);
    }
    return note + " degrees";
}

std::string sensors(Context& t)
{
    const auto find = [&] {
        std::vector<Plugged> devices = plugged(t);
        std::erase_if(devices, [](const Plugged& device) { return isMotor(device.type); });
        return devices;
    };
    if (find().empty())
    {
        t.waitForUser("plugSensor", {}, nowAndThen([&] { return !find().empty(); }));
        t.sleep(1s);
    }
    if (!t.hub().supports(device::Kind::Live))
        Context::skip("oldFirmware");
    const std::vector<Plugged> devices = find();
    t.forgetLive();
    t.need(t.hub().watchLive(true));
    for (const Plugged& device : devices)
    {
        const auto look = [&]() -> std::optional<std::vector<float>> {
            const device::LiveFrame live = t.live();
            const auto value = std::ranges::find(live.portValues, device.port, &device::LiveFrame::PortValue::port);
            return value == live.portValues.end() ? std::nullopt : std::optional(value->values);
        };
        const std::string name = t.board().portName(device.port);
        t.waitFor([&] { return look().has_value(); }, 3s);
        const std::optional<std::vector<float>> before = look();
        t.check(before.has_value(), "the sensor on port {} sends no values", name);
        t.waitForUser("useSensor", {{"port", name}}, [&] { return look() != before; });
    }
    t.need(t.hub().watchLive(false));
    return list(t, devices);
}

constexpr Test kTests[] = {
    {"ports", "types", types, {.feature = "lpf2"}},
    {"ports", "values", values, {.feature = "lpf2"}},
    {"ports", "handles", handles, {.feature = "lpf2", .python = true}},
    {"ports", "pretend", pretend, {.python = true}},
    {"ports", "pretendClass", pretendClass, {.python = true}},
    {"ports", "portClass", portClass, {.python = true}},
    {"ports", "plug", plug, {.feature = "lpf2", .user = true}},
    {"ports", "sensors", sensors, {.feature = "lpf2", .user = true}},
    {"motors", "power", motorPower, {.feature = "lpf2", .user = true, .python = true}},
    {"motors", "speed", motorSpeed, {.feature = "lpf2", .user = true, .python = true}},
    {"motors", "time", motorTime, {.feature = "lpf2", .user = true, .python = true}},
    {"motors", "degrees", motorDegrees, {.feature = "lpf2", .user = true, .python = true}},
    {"motors", "position", motorPosition, {.feature = "lpf2", .user = true, .python = true}},
};

} // namespace

std::span<const Test> portTests()
{
    return kTests;
}

} // namespace b2op::hwtest
