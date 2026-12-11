#include "TestList.h"

#include "Media.h"
#include "device/Messages.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::Command;
using device::encodeCommand;

namespace
{

/// Goes on until it is stopped.
constexpr std::string_view kStay = "print(\"ready\")\nwhile True:\n    time.sleep_ms(20)\n";

/// Runs a program that shows or does something, until `question` is answered.
void show(Context& t, std::string_view code, std::string_view question, Values values = {})
{
    t.startProgram(std::string(code) + std::string(kStay));
    t.waitForOutput("ready");
    t.confirm(question, std::move(values));
    t.stopProgram();
}

/// Live values for as long as this exists.
class Watching
{
  public:
    explicit Watching(Context& t) : m_context(t)
    {
        if (!t.hub().supports(device::Kind::Live))
            Context::skip("oldFirmware");
        t.forgetLive();
        t.need(t.hub().watchLive(true));
    }
    ~Watching() { (void)m_context.hub().watchLive(false); }
    Watching(const Watching&) = delete;
    Watching& operator=(const Watching&) = delete;

  private:
    Context& m_context;
};

// ── Battery ──────────────────────────────────────────────────────────────────────────────

std::string battery(Context& t)
{
    const std::optional<device::BatteryReading> reading =
        device::decodeBattery(t.need(t.hub().command(encodeCommand(Command::HubGetBattery))));
    t.check(reading.has_value(), "the answer is too short");
    t.check(reading->percent >= 0 && reading->percent <= 100, "{} percent", reading->percent);
    t.check(reading->millivolts > 2500 && reading->millivolts < 15000, "{} mV", reading->millivolts);
    if (t.isSimulated())
        return {};
    const std::string state = t.python(fmt::format("import hub\n"
                                                   "b=hub.battery\n"
                                                   "assert abs(b.voltage()-{})<300,'Python says %d mV'%b.voltage()\n"
                                                   "assert 0<=b.percent()<=100,'percent'\n"
                                                   "s=b.state()\n"
                                                   "n={{b.UNKNOWN:'unknown',b.ON_BATTERY:'on battery',"
                                                   "b.CHARGING:'charging',b.FULLY_CHARGED:'full'}}\n"
                                                   "assert b.charging()==(s==b.CHARGING),'charging'\n"
                                                   "print(n[s],end='')",
                                                   reading->millivolts));
    return fmt::format("{} mV, {} %, {}", reading->millivolts, reading->percent, state);
}

std::string charger(Context& t)
{
    if (t.hub().transport().kind() != device::LinkKind::Bluetooth)
        Context::skip("onlyBluetooth");
    const std::string before = t.value("__import__('hub').battery.state()");
    Clock::time_point next{};
    t.waitForUser("charger", {}, [&] {
        if (Clock::now() < next)
            return false;
        next = Clock::now() + 500ms;
        return t.value("__import__('hub').battery.state()") != before;
    });
    return {};
}

// ── Buttons ──────────────────────────────────────────────────────────────────────────────

std::string buttons(Context& t)
{
    const std::optional<std::uint8_t> held =
        device::decodeButtons(t.need(t.hub().command(encodeCommand(Command::HubGetButtons))));
    t.check(held.has_value(), "the answer is too short");
    if (t.isSimulated())
        return {}; // it plays with its buttons
    t.check(*held == 0, "the hub says that a button is pressed ({:#04x})", *held);
    t.python("import hub\n"
             "b=hub.buttons\n"
             "p=[n for n in ('center','up','down','left','right') if getattr(b,n)()]\n"
             "assert not p,'pressed: '+str(p)\n");
    return {};
}

std::string press(Context& t)
{
    // While a program runs, the buttons do not work the hub's menu.
    t.startProgram("import time\n" + std::string(kStay));
    t.waitForOutput("ready");
    const Watching watching(t);
    constexpr std::array<std::string_view, 5> instructions{"pressCenter", "pressUp", "pressDown", "pressLeft",
                                                           "pressRight"};
    for (std::size_t i = 0; i < instructions.size(); ++i)
    {
        const auto bit = static_cast<std::uint8_t>(1 << i);
        std::uint8_t others = 0;
        t.forgetLive();
        t.waitForUser(instructions[i], {}, [&] {
            const device::LiveFrame live = t.live();
            if (!live.buttons)
                return false;
            others |= live.buttons->pressed & ~bit;
            return (live.buttons->pressed & bit) != 0 && live.buttons->held == 0;
        });
        // A finger may slip, but a button must not count as two.
        t.check(others == 0, "other buttons were pressed as well ({:#04x})", others);
    }
    return {};
}

std::string callback(Context& t)
{
    t.startProgram("import hub, time\n"
                   "n = 0\n"
                   "@hub.buttons.on('left')\n"
                   "def f():\n"
                   "    global n\n"
                   "    n += 1\n"
                   "    print('left', n)\n"
                   "@hub.buttons.on('right')\n"
                   "def g():\n"
                   "    print('wrong button')\n" +
                   std::string(kStay));
    t.waitForOutput("ready");
    t.waitForUser("pressTwice", {}, [&] { return t.output().contains("left 2"); });
    t.check(!t.output().contains("wrong button"), "the function of another button was called");
    return {};
}

// ── Motion ───────────────────────────────────────────────────────────────────────────────

device::Orientation orientation(Context& t)
{
    const std::optional<device::Orientation> now =
        device::decodeOrientation(t.need(t.hub().command(encodeCommand(Command::HubGetOrientation))));
    t.check(now.has_value(), "the answer is too short");
    return *now;
}

std::string motion(Context& t)
{
    const device::Orientation now = orientation(t);
    for (const float angle : {now.pitch, now.yaw, now.roll})
        t.check(std::isfinite(angle) && std::abs(angle) <= 360, "an angle of {} degrees", angle);
    if (t.isSimulated())
        return {};
    const std::string rest = t.python("import hub,time\n"
                                      "n=0\n"
                                      "for i in range(20):\n"
                                      " n+=hub.imu.acceleration.length()/20\n"
                                      " time.sleep_ms(10)\n"
                                      "assert 800<n<1200,'gravity is %d mg. Does the hub lie still?'%n\n"
                                      "g=hub.imu.gyro_rate.length()\n"
                                      "assert g<30,'it turns with %d degrees/s. Does the hub lie still?'%g\n"
                                      "a=hub.accelerometer\n"
                                      "m=(a.getX()**2+a.getY()**2+a.getZ()**2)**.5\n"
                                      "assert 800<m<1200,'hub.accelerometer says %d mg'%m\n"
                                      "print('%d mg, calibrated: %s'%(n,hub.imu.calibrated),end='')");
    return fmt::format("pitch {:.0f}, yaw {:.0f}, roll {:.0f} degrees, {}", now.pitch, now.yaw, now.roll, rest);
}

float difference(float a, float b)
{
    const float turned = std::abs(std::remainder(a - b, 360.0F));
    return turned;
}

std::string tilt(Context& t)
{
    const Watching watching(t);
    t.waitFor([&] { return t.live().orientation.has_value(); }, 2s);
    t.check(t.live().orientation.has_value(), "the hub does not report its orientation");
    const std::pair<std::string_view, float device::Orientation::*> steps[] = {
        {"tiltForward", &device::Orientation::pitch},
        {"tiltSideways", &device::Orientation::roll},
        {"turnAround", &device::Orientation::yaw},
    };
    for (const auto& [instruction, angle] : steps)
    {
        t.ready("layFlat");
        t.sleep(300ms);
        const float before = (*t.live().orientation).*angle;
        t.waitForUser(instruction, {}, [&] { return difference((*t.live().orientation).*angle, before) > 40; });
    }
    return {};
}

// ── Light ────────────────────────────────────────────────────────────────────────────────

std::string light(Context& t)
{
    for (const auto& [r, g, b] : {std::array<std::uint8_t, 3>{60, 0, 0}, {0, 60, 0}, {0, 0, 60}})
    {
        t.need(t.hub().command(encodeCommand(Command::PortSetRgb, {6, r, g, b})));
        t.sleep(120ms);
    }
    t.need(t.hub().command(encodeCommand(Command::PortSetRgbIdx, {6, 10})));
    if (!t.isSimulated())
        t.checkProgram("import hub, time\n"
                       "from lpf2 import color\n"
                       "for c in (color.RED, color.GREEN, color.BLUE):\n"
                       "    hub.led.setColorIdx(c)\n"
                       "    time.sleep_ms(120)\n"
                       "hub.led.setColor(0, 0, 0)\n");
    return {};
}

std::string lightColours(Context& t)
{
    for (const auto& [question, colour] : {std::pair<std::string_view, std::string_view>{"lightRed", "255, 0, 0"},
                                           {"lightGreen", "0, 255, 0"},
                                           {"lightBlue", "0, 0, 255"}})
        show(t, fmt::format("import hub, time\nhub.led.setColor({})\n", colour), question);
    return {};
}

// ── Screen ───────────────────────────────────────────────────────────────────────────────

std::string screen(Context& t)
{
    return t.checkProgram("import hub, time, lvgl as lv\n"
                          "for c in (0xF800, 0x07E0, 0x001F):\n"
                          "    hub.lcd.fill(c)\n"
                          "    time.sleep_ms(120)\n"
                          "for b in (40, 255, 150):\n"
                          "    hub.lcd.backlight(b)\n"
                          "    time.sleep_ms(60)\n"
                          "s = lv.screen_active()\n"
                          "bar = lv.bar(s)\n"
                          "bar.center()\n"
                          "t0 = time.ticks_ms()\n"
                          "for i in range(50):\n"
                          "    bar.set_value(2 * i, False)\n"
                          "    lv.timer_handler()\n"
                          "    time.sleep_ms(5)\n"
                          "d = time.ticks_diff(time.ticks_ms(), t0)\n"
                          "assert bar.get_value() == 98, 'the bar is at %d' % bar.get_value()\n"
                          "assert d < 5000, 'drawing is too slow: %d ms' % d\n"
                          "print('50 steps of drawing in', d, 'ms')\n");
}

std::string video(Context& t)
{
    const std::string packed = t.path("clip.gz");
    const std::string clip = t.path("clip.avi");
    t.need(t.hub().writeFile(packed, videoFileCompressed(), t.stop()));
    return t.checkProgram(fmt::format("import hub, time, deflate\n"
                                      "with open('{}', 'rb') as f, open('{}', 'wb') as g:\n"
                                      "    g.write(deflate.DeflateIO(f, deflate.GZIP).read())\n"
                                      "t0 = time.ticks_ms()\n"
                                      "hub.video.play('{}')\n"
                                      "d = time.ticks_diff(time.ticks_ms(), t0)\n"
                                      "assert 300 < d < 3000, 'a video of 0.6 s took %d ms' % d\n"
                                      "hub.video.play_av('{}', block=False)\n"
                                      "assert not hub.video.is_finished(), 'it has ended at once'\n"
                                      "hub.video.stop()\n"
                                      "assert hub.video.is_finished(), 'it does not stop'\n"
                                      "print('0.6 s took', d, 'ms')\n",
                                      packed, clip, clip, clip));
}

std::string screenColours(Context& t)
{
    for (const auto& [question, colour] : {std::pair<std::string_view, std::string_view>{"screenRed", "0xF800"},
                                           {"screenGreen", "0x07E0"},
                                           {"screenBlue", "0x001F"}})
        show(t, fmt::format("import hub, time\nhub.lcd.fill({})\n", colour), question);
    return {};
}

std::string screenText(Context& t)
{
    // Nobody can say yes without looking.
    const int number = std::uniform_int_distribution(1000, 9999)(*std::make_unique<std::random_device>());
    show(t,
         fmt::format("import time, lvgl as lv\n"
                     "l = lv.label(lv.screen_active())\n"
                     "l.set_text('{}')\n"
                     "l.center()\n"
                     "for i in range(20):\n"
                     "    lv.timer_handler()\n"
                     "    time.sleep_ms(5)\n",
                     number),
         "screenNumber", {{"number", std::to_string(number)}});
    return {};
}

std::string backlight(Context& t)
{
    t.startProgram("import hub, time\n"
                   "hub.lcd.fill(0xFFFF)\n"
                   "print('ready')\n"
                   "while True:\n"
                   "    for b in list(range(10, 250, 8)) + list(range(250, 10, -8)):\n"
                   "        hub.lcd.backlight(b)\n"
                   "        time.sleep_ms(20)\n");
    t.waitForOutput("ready");
    t.confirm("backlight");
    return {};
}

/// The buttons choose and press things on the screen.
std::string screenButtons(Context& t)
{
    t.startProgram("import time, lvgl as lv\n"
                   "g = lv.group_create()\n"
                   "g.set_default()\n"
                   "for i in range(3):\n"
                   "    b = lv.button(lv.screen_active())\n"
                   "    b.set_size(100, 30)\n"
                   "    b.set_pos(30, 8 + 40 * i)\n"
                   "    lv.label(b).set_text(str(i + 1))\n"
                   "    b.add_event_cb(lambda e, n=i: print('click', n + 1), lv.EVENT.CLICKED, None)\n"
                   "    b.add_event_cb(lambda e, n=i: print('focus', n + 1), lv.EVENT.FOCUSED, None)\n"
                   "print('ready')\n"
                   "while True:\n"
                   "    lv.timer_handler()\n"
                   "    time.sleep_ms(5)\n");
    t.waitForOutput("ready");
    t.sleep(300ms);
    (void)t.takeOutput();
    t.waitForUser("screenMove", {}, [&] { return t.output().contains("focus"); });
    t.waitForUser("screenClick", {}, [&] { return t.output().contains("click"); });
    return {};
}

// ── Sound ────────────────────────────────────────────────────────────────────────────────

std::string sound(Context& t)
{
    return t.checkProgram("import hub, time\n"
                          "a = hub.audio\n"
                          "for w in ('sine', 'square', 'sawtooth'):\n"
                          "    a.set_wave_type(w)\n"
                          "    a.beep(660, 60)\n"
                          "a.set_wave_type('sine')\n"
                          "t0 = time.ticks_ms()\n"
                          "a.beep(880, 200)\n"
                          "d = time.ticks_diff(time.ticks_ms(), t0)\n"
                          "assert 150 < d < 700, '200 ms of sound took %d ms' % d\n"
                          "a.beep(440, 2000, block=False)\n"
                          "assert not a.is_finished(), 'it has ended at once'\n"
                          "time.sleep_ms(60)\n"
                          "a.stop()\n"
                          "time.sleep_ms(60)\n"
                          "assert a.is_finished(), 'it does not stop'\n"
                          "a.set_note_speed(600)\n"
                          "a.play_melody_from_list([('C5', 1), (64, 1), ('REST', 0.5), ('G#4', 1)])\n"
                          "a.set_note_speed(120)\n"
                          "print('200 ms of sound took', d, 'ms')\n");
}

std::string soundFiles(Context& t)
{
    t.need(t.hub().writeFile(t.path("tone.wav"), toneFile(523, 250), t.stop()));
    t.need(t.hub().writeFile(t.path("notes.mid"), notesFile(), t.stop()));
    return t.checkProgram(fmt::format("import hub, time\n"
                                      "def f(g, p):\n"
                                      "    t0 = time.ticks_ms()\n"
                                      "    g(p)\n"
                                      "    return time.ticks_diff(time.ticks_ms(), t0)\n"
                                      "w = f(hub.audio.play, '{0}/tone.wav')\n"
                                      "m = f(hub.audio.play_midi, '{0}/notes.mid')\n"
                                      "assert 200 < w < 1000, 'a WAV file of 250 ms took %d ms' % w\n"
                                      "assert 600 < m < 2500, 'a MIDI file of 750 ms took %d ms' % m\n"
                                      "print('WAV', w, 'ms, MIDI', m, 'ms')\n",
                                      t.folder()));
}

std::string soundHeard(Context& t)
{
    t.startProgram("import hub, time\n"
                   "print('ready')\n"
                   "while True:\n"
                   "    hub.audio.play_melody_from_list([('C4', 1), ('E4', 1), ('G4', 1), ('C5', 2)])\n"
                   "    time.sleep_ms(700)\n");
    t.waitForOutput("ready");
    t.confirm("melody");
    return {};
}

constexpr Test kTests[] = {
    {"battery", "read", battery, {.feature = "battery"}},
    {"battery", "charger", charger, {.feature = "battery", .user = true, .python = true}},
    {"buttons", "read", buttons, {.feature = "buttons"}},
    {"buttons", "press", press, {.feature = "buttons", .user = true}},
    {"buttons", "callback", callback, {.feature = "buttons", .user = true, .python = true}},
    {"motion", "rest", motion, {.feature = "imu"}},
    {"motion", "tilt", tilt, {.feature = "imu", .user = true}},
    {"light", "set", light, {.feature = "rgb_led"}},
    {"light", "colours", lightColours, {.feature = "rgb_led", .user = true, .python = true}},
    {"screen", "draw", screen, {.feature = "lcd", .python = true}},
    {"screen", "video", video, {.feature = "lcd", .python = true}},
    {"screen", "colours", screenColours, {.feature = "lcd", .user = true, .python = true}},
    {"screen", "text", screenText, {.feature = "lcd", .user = true, .python = true}},
    {"screen", "backlight", backlight, {.feature = "lcd", .user = true, .python = true}},
    {"screen", "buttons", screenButtons, {.feature = "lcd", .user = true, .python = true}},
    {"sound", "beep", sound, {.feature = "audio", .python = true}},
    {"sound", "files", soundFiles, {.feature = "audio", .python = true}},
    {"sound", "heard", soundHeard, {.feature = "audio", .user = true, .python = true}},
};

} // namespace

std::span<const Test> partTests()
{
    return kTests;
}

} // namespace b2op::hwtest
