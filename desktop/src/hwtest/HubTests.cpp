#include "TestList.h"

#include "base/Strings.h"
#include "device/Messages.h"

#include <algorithm>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::Command;

namespace
{

std::string board(Context& t)
{
    const device::Hello& hello = t.hub().hello();
    const std::string text =
        t.python("import hub\nprint(hub.board.BOARD_NAME,hub.board.BOARD_VERSION,hub.fw_version,sep='|',end='')");
    const std::string wanted = hello.boardName + "|" + hello.boardVersion + "|" + hello.firmware;
    t.check(text == wanted, "Python says \"{}\", HELLO says \"{}\"", text, wanted);
    return {};
}

std::string features(Context& t)
{
    const std::string text =
        t.python("import hub\n"
                 "b=hub.board\n"
                 "def h(n): return bool(getattr(b,'HAS_'+n,0))\n"
                 "f=[n for n,k in (('lcd','LCD'),('buttons','BUTTONS'),('imu','IMU'),('rgb_led','RGB_LED'),"
                 "('power','POWER'),('battery','BATTERY_MONITOR'),('sd','SD_CARD'),('audio','AUDIO')) if h(k)]\n"
                 "if any(h('PORT_'+p) for p in 'ABCDEF'): f.append('lpf2')\n"
                 "if hasattr(hub,'net'): f.append('net')\n"
                 "print(','.join(f),end='')");
    std::vector<std::string> there = device::parseFeatureList(text);
    std::vector<std::string> told = t.board().features;
    std::erase(told, "live");
    std::ranges::sort(there);
    std::ranges::sort(told);
    t.check(there == told, "Python has {}, HELLO says {}", device::formatFeatureList(there),
            device::formatFeatureList(told));
    return device::formatFeatureList(told);
}

base::Result<device::Bytes> setName(Context& t, std::string_view name)
{
    device::Bytes command = device::encodeCommand(Command::HubSetName);
    device::append(command, device::asBytes(name));
    return t.hub().command(command);
}

std::string rename(Context& t)
{
    const std::string before = t.need(t.hub().requestHello()).deviceName;
    if (before.empty() || !t.hub().supports(Command::HubSetName))
        Context::skip("oldFirmware");
    /// Gives the hub its name back, whatever happens.
    struct Restorer
    {
        ~Restorer()
        {
            // Without a name of its own, the hub makes one from its model and chip id.
            const base::Result<device::Bytes> standard = setName(t, "");
            if (!standard || device::asText(*standard) != name)
                (void)setName(t, name);
        }
        Context& t;
        const std::string& name;
    };
    {
        const Restorer restorer{t, before};
        const std::string name = "Tesztelő 12345";
        const std::string used(device::asText(t.need(setName(t, "  " + name + " "))));
        t.check(used == name, "the hub calls itself \"{}\"", used);
        const std::string told = t.need(t.hub().requestHello()).deviceName;
        t.check(told == name, "HELLO says \"{}\"", told);
        t.refused(setName(t, std::string(40, 'x')), "a name that is too long", "invalid name");
        t.refused(setName(t, "a\nb"), "a name with two lines", "invalid name");
    }
    const std::string after = t.need(t.hub().requestHello()).deviceName;
    t.check(after == before, "the name is now \"{}\" instead of \"{}\"", after, before);
    return before;
}

std::string logLevel(Context& t)
{
    t.python("import hub\n"
             "l=hub.log.getLevel()\n"
             "try:\n"
             " for n in (0,2,1):\n"
             "  hub.log.setLevel(n)\n"
             "  assert hub.log.getLevel()==n,'level %d'%hub.log.getLevel()\n"
             "finally:\n"
             " hub.log.setLevel(l)\n");
    return {};
}

std::string grove(Context& t)
{
    if (!t.has("hub", "i2c"))
        Context::skip("noPart");
    return t.python("import hub,machine\n"
                    "n=getattr(hub.board,'HUB_I2C_MODULE_BUS',0)&255\n"
                    "assert hub.i2c is machine.I2C(n),'two objects'\n"
                    "a=hub.i2c.scan()\n"
                    "assert a==hub.i2c.scan(),'two scans differ'\n"
                    "print('devices:',' '.join(hex(x) for x in a) or 'none',end='')");
}

std::string storage(Context& t)
{
    const std::string place = t.board().has("sd") ? "/sd" : "/";
    if (place == "/sd")
        t.python("import hub\n"
                 "assert hub.sd_card() is not None,'no card'\n");
    const std::string space =
        t.python(fmt::format("import os\n"
                             "s=os.statvfs('{0}')\n"
                             "assert s[2]>0 and 0<=s[3]<=s[2],str(s)\n"
                             "print('{0}:',s[0]*s[3]//1024,'of',s[0]*s[2]//1024,'kB free',end='')",
                             place));
    // The hub's own memory, where programs without a card live.
    const std::string file = "/b2op-test.tmp";
    const std::string content(6000, 'f');
    t.need(t.hub().writeFile(file, device::asBytes(content), t.stop()));
    const base::Result<device::Bytes> back = t.hub().readFile(file, t.stop());
    t.need(t.hub().remove(file));
    t.check(device::asText(t.need(back)) == content, "the file in the flash memory is damaged");
    return space;
}

std::string remount(Context& t)
{
    if (t.has("hub", "usb_msc_mode") && t.value("__import__('hub').usb_msc_mode()") == "True")
        Context::skip("usbDrive");
    const std::string content = "still here";
    t.need(t.hub().writeFile(t.path("remount.txt"), device::asBytes(content)));
    t.python("import hub\nhub.sd_remount()\n");
    t.check(device::asText(t.need(t.hub().readFile(t.path("remount.txt")))) == content, "the file is damaged");
    return {};
}

// ── Radio ────────────────────────────────────────────────────────────────────────────────

std::string sendMessage(Context& t)
{
    const std::string name = t.hub().hello().deviceName;
    const std::string printed = t.checkProgram("import hub\n"
                                               "print('name:', hub.net.name())\n"
                                               "hub.net.send('hwtest', 5)\n"
                                               "hub.net.send('hwtest', 'Árvíz', to='Nobody')\n"
                                               "hub.net.send('hwtest')\n"
                                               "assert hub.net.last('hwtest') is None, 'its own message'\n"
                                               "assert not hub.net.wait('hwtest', 100), 'its own message'\n"
                                               "try:\n"
                                               "    hub.net.send('x' * 33)\n"
                                               "    assert False, 'the name is too long'\n"
                                               "except ValueError:\n"
                                               "    pass\n");
    t.check(printed.contains("name: " + name), "\"{}\" instead of \"{}\"", printed, name);
    t.waitFor([&] { return t.netEvents().size() >= 3; }, 1s);
    std::vector<device::NetEvent> sent = t.netEvents();
    std::erase_if(sent, [](const device::NetEvent& event) { return event.received || event.name != "hwtest"; });
    t.check(sent.size() == 3, "{} of 3 messages were reported", sent.size());
    t.check(sent[0].value == device::RemoteValue(std::int32_t{5}) && sent[0].peer.empty(), "the first one is wrong");
    t.check(sent[1].value == device::RemoteValue(std::string("Árvíz")) && sent[1].peer == "Nobody",
            "the second one is wrong");
    t.check(!sent[2].value, "the third one is wrong");
    return {};
}

std::string wifi(Context& t)
{
    // Internal memory, which sounds, videos and Bluetooth need as well.
    const auto memory = [&] {
        return std::stoi(t.python("import esp32\nprint(sum(h[1] for h in esp32.idf_heap_info(1<<11)))\n"));
    };
    const int before = memory();
    const std::string printed = t.checkProgram("import network\n"
                                               "w = network.WLAN(network.STA_IF)\n"
                                               "w.active(True)\n"
                                               "n = w.scan()\n"
                                               "w.active(False)\n"
                                               "print(len(n), 'networks, strongest',"
                                               " max([x[3] for x in n]) if n else '-', 'dBm')\n",
                                               25s);
    const int after = memory();
    t.check(after > before - 20'000, "Wi-Fi keeps {} kB of memory after the program", (before - after) / 1000);
    return printed;
}

constexpr Test kTests[] = {
    {"hub", "board", board, {.python = true}},
    {"hub", "features", features, {.python = true}},
    {"hub", "rename", rename},
    {"hub", "logLevel", logLevel, {.python = true}},
    {"hub", "storage", storage, {.python = true}},
    {"hub", "remount", remount, {.feature = "sd", .python = true}},
    {"hub", "grove", grove, {.python = true}},
};

// Last: the radio needs a lot of memory, and a small board may not survive that.
constexpr Test kRadioTests[] = {
    {"network", "sendMessage", sendMessage, {.feature = "net", .python = true}},
    {"network", "wifi", wifi, {.feature = "net", .python = true}},
};

} // namespace

std::span<const Test> hubTests()
{
    return kTests;
}

std::span<const Test> radioTests()
{
    return kRadioTests;
}

} // namespace b2op::hwtest
