#include "TestList.h"

#include "device/Messages.h"

#include <algorithm>
#include <array>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::BoardPin;
using device::Command;
using device::encodeCommand;

namespace
{

int readPin(Context& t, int gpio)
{
    const device::Bytes answer =
        t.need(t.hub().command(encodeCommand(Command::GpioRead, {static_cast<std::uint8_t>(gpio)})));
    t.check(answer.size() == 1 && answer[0] <= 1, "pin {} gives a strange answer", gpio);
    return answer[0];
}

void writePin(Context& t, int gpio, int level)
{
    t.need(t.hub().command(
        encodeCommand(Command::GpioWrite, {static_cast<std::uint8_t>(gpio), static_cast<std::uint8_t>(level)})));
}

void needPins(Context& t)
{
    if (t.board().pins.empty())
        Context::skip("noPins");
    if (!t.hub().supports(Command::GpioRead))
        Context::skip("oldFirmware");
}

std::string read(Context& t)
{
    needPins(t);
    std::string note;
    for (const BoardPin& pin : t.board().pins)
        note += fmt::format("{}{}={}", note.empty() ? "" : " ", pin.gpio, readPin(t, pin.gpio));
    if (!t.isSimulated())
        t.refused(t.hub().command(encodeCommand(Command::GpioRead, {200})), "pin 200", "bad pin");
    return note;
}

/// The LED on the board.
std::string lamp(Context& t)
{
    needPins(t);
    const std::vector<BoardPin>& pins = t.board().pins;
    const auto pin = std::ranges::find_if(pins, [](const BoardPin& p) { return p.label.contains("RGB"); });
    if (pin == pins.end())
        Context::skip("noLamp");
    const auto gpio = static_cast<std::uint8_t>(pin->gpio);
    t.python(fmt::format("import machine\nmachine.Pin({},machine.Pin.OUT)\n", pin->gpio));
    // These LEDs want green first.
    const auto set = [&](std::uint8_t g, std::uint8_t r, std::uint8_t b) {
        t.need(t.hub().command(encodeCommand(Command::NeopixelWrite, {gpio, g, r, b})));
    };
    set(0, 80, 0);
    t.confirm("lightRed");
    set(80, 0, 0);
    t.confirm("lightGreen");
    set(0, 0, 80);
    t.confirm("lightBlue");
    set(0, 0, 0);
    return {};
}

// ── Two pins connected with a wire ───────────────────────────────────────────────────────

/// Two neighbours that can do everything, and one more.
std::optional<Context::Wire> choosePins(const std::vector<BoardPin>& all)
{
    std::vector<int> good;
    for (const BoardPin& pin : all)
    {
        if (pin.adc && pin.pwm && !pin.strapping && pin.label.empty())
            good.push_back(pin.gpio);
    }
    std::ranges::sort(good);
    std::optional<Context::Wire> wire;
    for (std::size_t i = 0; i + 1 < good.size(); ++i)
    {
        // On the first ESP32, the analog inputs from 32 on work next to the radio. Other chips
        // have those at the beginning.
        if (good[i + 1] == good[i] + 1 && (!wire || good[i] >= 32))
            wire = Context::Wire{good[i], good[i + 1]};
    }
    if (!wire)
        return std::nullopt;
    for (const BoardPin& pin : all)
    {
        if (pin.pwm && !pin.strapping && pin.label.empty() && pin.gpio != wire->from && pin.gpio != wire->to)
            wire->other = pin.gpio;
    }
    return wire;
}

/// Python that begins with a = the one pin, b = the other.
std::string onWire(Context& t, std::string_view code)
{
    const Context::Wire& wire = *t.wire;
    return t.python(fmt::format("import machine,time\nP=machine.Pin\na={}\nb={}\nc={}\ntry:\n{}finally:\n"
                                " P(a,P.IN)\n P(b,P.IN)\n",
                                wire.from, wire.to, wire.other, code));
}

void needWire(Context& t)
{
    if (!t.wire)
        Context::skip("noWire");
}

std::string connectWire(Context& t)
{
    needPins(t);
    std::optional<Context::Wire> pins = choosePins(t.board().pins);
    if (!pins)
        Context::skip("noPins");
    t.ready("wire", {{"from", std::to_string(pins->from)},
                     {"to", std::to_string(pins->to)},
                     {"other", std::to_string(pins->other)}});
    // The weak resistors inside the chip are enough to see whether the wire is there.
    for (const int level : {1, 0, 1})
    {
        t.python(fmt::format("from machine import Pin\nPin({},Pin.IN,None)\nPin({},Pin.IN,Pin.{})\n", pins->to,
                             pins->from, level ? "PULL_UP" : "PULL_DOWN"));
        t.sleep(20ms);
        t.check(readPin(t, pins->to) == level, "pin {} does not follow pin {}", pins->to, pins->from);
    }
    t.wire = pins;
    return fmt::format("pins {} and {}", pins->from, pins->to);
}

std::string digital(Context& t)
{
    needWire(t);
    const Context::Wire wire = *t.wire;
    for (const auto& [out, in] : {std::pair(wire.from, wire.to), std::pair(wire.to, wire.from)})
    {
        t.python(fmt::format("from machine import Pin\nPin({},Pin.IN,None)\nPin({},Pin.OUT,value=0)\n", in, out));
        for (const int level : {1, 0, 1, 0})
        {
            writePin(t, out, level);
            t.check(readPin(t, in) == level, "pin {} is {}, but pin {} is not", out, level, in);
        }
        t.python(fmt::format("from machine import Pin\nPin({},Pin.IN)\n", out));
    }
    return {};
}

std::string interrupt(Context& t)
{
    needWire(t);
    onWire(t, " n=[0]\n"
              " def f(p): n[0]+=1\n"
              " o=P(a,P.OUT,value=0)\n"
              " i=P(b,P.IN)\n"
              " i.irq(f,P.IRQ_RISING|P.IRQ_FALLING)\n"
              " for k in range(10):\n"
              "  o.value(k%2==0)\n"
              "  time.sleep_ms(5)\n"
              " i.irq(None)\n"
              " assert n[0]==10,'%d of 10 changes were noticed'%n[0]\n");
    return {};
}

std::string pwm(Context& t)
{
    needWire(t);
    return onWire(t, " P(b,P.IN)\n"
                     " w=machine.PWM(P(a),freq=1000,duty_u16=16384)\n"
                     " time.sleep_ms(20)\n"
                     " h=machine.time_pulse_us(P(b),1,50000)\n"
                     " l=machine.time_pulse_us(P(b),0,50000)\n"
                     " f=w.freq()\n"
                     " w.duty_u16(49152)\n"
                     " time.sleep_ms(20)\n"
                     " h2=machine.time_pulse_us(P(b),1,50000)\n"
                     " w.deinit()\n"
                     " assert 990<=f<=1010,'frequency %d'%f\n"
                     " assert 200<h<300 and 700<l<800,'25 %%: %d us on, %d us off'%(h,l)\n"
                     " assert 700<h2<800,'75 %%: %d us on'%h2\n"
                     " print('%d and %d us of 1000'%(h,h2))\n");
}

std::string analog(Context& t)
{
    needWire(t);
    return onWire(t, " v=[]\n"
                     " for k in (1,0):\n"
                     "  P(a,P.OUT,value=k)\n"
                     "  d=machine.ADC(P(b))\n"
                     "  time.sleep_ms(5)\n"
                     "  v.append(sum(d.read_u16() for i in range(8))//8)\n"
                     " assert v[0]>50000 and v[1]<9000,'on: %d, off: %d of 65535'%tuple(v)\n"
                     " print('on: %d, off: %d of 65535'%tuple(v))\n");
}

std::string uart(Context& t)
{
    needWire(t);
    return onWire(t, " u=machine.UART(1,115200,tx=a,rx=b)\n"
                     " x=bytes(range(100))\n"
                     " time.sleep_ms(20)\n"
                     " u.read()\n"
                     " u.write(x)\n"
                     " time.sleep_ms(60)\n"
                     " y=u.read()\n"
                     " u.deinit()\n"
                     " assert y==x,'%d of 100 bytes came back'%len(y or b'')\n");
}

std::string spi(Context& t)
{
    needWire(t);
    if (t.wire->other < 0)
        Context::skip("noPins");
    return onWire(t, " s=machine.SPI(1,baudrate=1000000,sck=c,mosi=a,miso=b)\n"
                     " x=bytes(range(64))\n"
                     " y=bytearray(64)\n"
                     " s.write_readinto(x,y)\n"
                     " s.deinit()\n"
                     " P(c,P.IN)\n"
                     " n=sum(i==j for i,j in zip(x,y))\n"
                     " assert n==64,'%d of 64 bytes came back'%n\n");
}

constexpr Test kTests[] = {
    {"pins", "read", read},
    {"pins", "lamp", lamp, {.user = true, .python = true}},
    {"pins", "wire", connectWire, {.user = true, .python = true}},
    {"pins", "digital", digital, {.user = true, .python = true, .after = "wire"}},
    {"pins", "interrupt", interrupt, {.user = true, .python = true, .after = "wire"}},
    {"pins", "pwm", pwm, {.user = true, .python = true, .after = "wire"}},
    {"pins", "analog", analog, {.user = true, .python = true, .after = "wire"}},
    {"pins", "uart", uart, {.user = true, .python = true, .after = "wire"}},
    {"pins", "spi", spi, {.user = true, .python = true, .after = "wire"}},
};

} // namespace

std::span<const Test> pinTests()
{
    return kTests;
}

} // namespace b2op::hwtest
