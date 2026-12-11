// Tries everything with a real hub and prints how long it took:
//
//   b2op_hardware_check                list serial ports, look for hubs over Bluetooth
//   b2op_hardware_check <address>      "/dev/ttyACM0", "COM3" or "AA:BB:CC:DD:EE:FF"
//   b2op_hardware_check <address> live <seconds>
//   b2op_hardware_check <address> again <times>      connect and disconnect
//   b2op_hardware_check <address> return <seconds>   switch the hub off and on meanwhile; with
//                                                    0 seconds it restarts by itself
//
// Writes to the folder "b2op-test" on the hub and deletes it at the end.

#include "base/Log.h"
#include "base/Paths.h"
#include "base/Strings.h"
#include "device/Board.h"
#include "device/DeviceManager.h"
#include "device/ErrorKeys.h"
#include "device/HubClient.h"
#include "device/Links.h"
#include "i18n/Translations.h"

#include <fmt/format.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

using namespace b2op;
using namespace b2op::device;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace
{

int failures = 0;

/// Colours only where somebody sees them: not in a file, and not if NO_COLOR is set.
bool wantsColours()
{
    if (const char* no = std::getenv("NO_COLOR"); no && *no)
        return false;
#ifdef _WIN32
    const HANDLE output = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    return ::GetConsoleMode(output, &mode) && ::SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    const char* const terminal = std::getenv("TERM");
    return ::isatty(STDOUT_FILENO) && terminal && std::string_view(terminal) != "dumb";
#endif
}

/// Good things green, bad ones red, warnings yellow, and details (indented) grey.
std::string coloured(const std::string& line)
{
    static const bool colours = wantsColours();
    if (!colours)
        return line;
    const auto paint = [](std::string_view text, const char* code) {
        return fmt::format("\x1B[{}m{}\x1B[0m", code, text);
    };
    if (line.starts_with("ok "))
        return paint("ok", "32") + line.substr(2);
    if (line.starts_with("FAILED"))
        return paint("FAILED", "1;31") + line.substr(6);
    if (line == "Everything works.")
        return paint(line, "1;32");
    if (line.ends_with(" FAILED"))
        return paint(line, "1;31");
    if (line.contains("link lost") || line.contains("THE HUB HAS RESTARTED"))
        return paint(line, "33");
    return line.starts_with("        ") ? paint(line, "90") : line;
}

template <class... Args>
void say(fmt::format_string<Args...> format, Args&&... args)
{
    std::fputs((coloured(fmt::format(format, std::forward<Args>(args)...)) + "\n").c_str(), stdout);
    std::fflush(stdout);
}

/// A Python error without the traceback before it.
std::string lastLine(std::string_view text)
{
    const std::vector<std::string_view> lines = base::splitLines(base::trim(text));
    return lines.empty() ? std::string() : std::string(lines.back());
}

double secondsSince(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

template <class T>
bool check(const char* what, const base::Result<T>& result, Clock::time_point start)
{
    if (result)
    {
        say("ok      {:<28} {:8.3f} s", what, secondsSince(start));
        return true;
    }
    ++failures;
    say("FAILED  {:<28} {:8.3f} s  {} ({})", what, secondsSince(start), i18n::tr(result.error()),
        result.error().detail);
    return false;
}

void expect(const char* what, bool good)
{
    say("{}  {}", good ? "ok    " : "FAILED", what);
    failures += !good;
}

class Listener final : public HubListener
{
  public:
    void onOutput(OutputStream, std::string_view text) override
    {
        const std::lock_guard lock(mutex);
        output += text;
    }
    void onProgramStart(const std::string& path) override
    {
        say("        program started: {}", path);
        const std::lock_guard lock(mutex);
        program = path;
    }
    void onProgramEnd(bool ok, const std::string& message) override
    {
        say("        program ended: {} {}", ok, message);
        ++ended;
    }
    void onLive(const LiveFrame& frame) override
    {
        ++live;
        const std::lock_guard lock(mutex);
        state.merge(frame);
    }
    void onRestart() override { say("        THE HUB HAS RESTARTED"); }
    void onLost() override
    {
        say("        link lost");
        lost = true;
    }
    std::string takeOutput()
    {
        const std::lock_guard lock(mutex);
        return std::exchange(output, {});
    }
    std::mutex mutex;
    std::string output;
    std::string program;
    LiveFrame state;
    std::atomic<int> live = 0;
    std::atomic<int> ended = 0;
    std::atomic<bool> lost = false;
};

void transferFiles(HubClient& client, const std::string& folder)
{
    std::string content;
    for (int i = 0; content.size() < 100'000; ++i)
        content += fmt::format("line {} Árvíztűrő\n", i);
    const std::string file = folder + "/big.txt";
    auto start = Clock::now();
    int reports = 0;
    if (check("upload 100 kB",
              client.writeFile(file, asBytes(content), {}, [&](std::size_t, std::size_t) { ++reports; }), start))
        say("        {:.1f} kB/s, {} reports", 100 / secondsSince(start), reports);
    start = Clock::now();
    const base::Result<Bytes> back = client.readFile(file);
    if (check("download 100 kB", back, start))
    {
        say("        {:.1f} kB/s", 100 / secondsSince(start));
        expect("the same content", asText(*back) == content);
    }
    start = Clock::now();
    check("copy on the hub", client.copy(file, folder + "/copy.txt"), start);

    std::stop_source stop;
    start = Clock::now();
    const base::Result<> cancelled =
        client.writeFile(folder + "/cancelled", asBytes(content), stop.get_token(), [&](std::size_t done, std::size_t) {
            if (done > 20'000)
                stop.request_stop();
        });
    expect("a cancelled upload ends", !cancelled && errors::isCancelled(cancelled.error()));
    say("        after {:.3f} s", secondsSince(start));
    start = Clock::now();
    const base::Result<std::vector<DirEntry>> entries = client.listFolder(folder);
    if (check("list folder", entries, start))
        expect("and leaves no file", entries->size() == 2);
    for (const char* name : {"/copy.txt", "/big.txt"})
        check("delete", client.remove(folder + name), Clock::now());
}

void runPrograms(HubClient& client, Listener& listener, const std::string& folder)
{
    const std::string program = folder + "/main.py";
    check("upload program",
          client.writeFile(program, asBytes("import time\nprint('started')\nwhile True:\n    time.sleep(0.1)\n")),
          Clock::now());
    auto start = Clock::now();
    if (check("run", client.run(program), start))
    {
        std::this_thread::sleep_for(700ms);
        expect("its output arrives", listener.takeOutput().contains("started"));
        expect("it is running", client.isProgramRunning());
        start = Clock::now();
        check("stop", client.stopProgram(), start);
        expect("it has ended", !client.isProgramRunning());
    }
    std::this_thread::sleep_for(500ms);
    check("delete program", client.remove(program), Clock::now());

    start = Clock::now();
    check("console: print(1+1)", client.execute("print(1+1)"), start);
    std::this_thread::sleep_for(200ms);
    const std::string output = listener.takeOutput();
    expect("prints 2", output.contains("2"));
    const base::Result<> wrong = client.execute("1/0");
    expect("an error is an error", !wrong || listener.takeOutput().contains("ZeroDivision"));
    if (!wrong)
        say("        {}", lastLine(wrong.error().detail));
    start = Clock::now();
    const base::Result<std::string> value = client.evaluate("6*7");
    if (check("evaluate 6*7", value, start))
        expect("is 42", *value == "42");
    // Longer than a Bluetooth value may be. Firmware before protocol 1.7.1 sends too much at once,
    // which Windows drops.
    const base::Result<std::string> large = client.evaluate("'x' * 600");
    expect("a long answer arrives", large && large->size() == 602);
    start = Clock::now();
    if (check("console: 2000 lines", client.execute("for i in range(2000): print('line', i)"), start))
    {
        std::this_thread::sleep_for(300ms);
        const std::string lines = listener.takeOutput();
        say("        {} bytes, {:.1f} kB/s", lines.size(),
            static_cast<double>(lines.size()) / 1000 / secondsSince(start));
        expect("complete", lines.contains("line 1999"));
    }
}

/// The whole device manager at work: the hub may come and go.
int waitForReturn(const std::string& address, int seconds)
{
    base::MainQueue queue;
    DeviceManager manager({.queue = queue, .serial = systemSerialPorts(), .bluetooth = systemBluetooth()});
    const auto start = Clock::now();
    std::size_t lines = 0;
    const auto run = [&] {
        queue.run();
        const auto& log = manager.console().lines();
        for (; lines < log.size(); ++lines)
            say("{:6.1f} s  {}", secondsSince(start), log[lines].text);
        std::this_thread::sleep_for(5ms);
    };
    manager.startScan();
    bool connecting = false;
    bool restarted = seconds > 0;
    while (secondsSince(start) < (seconds > 0 ? seconds : 25))
    {
        run();
        if (Session* session = manager.active(); session && !restarted && secondsSince(start) > 5)
        {
            restarted = true;
            say("{:6.1f} s  restarting the hub", secondsSince(start));
            session->run<void>([](HubClient& client, const std::stop_token&) {
                (void)client.stopProgram();
                std::this_thread::sleep_for(300ms);
                return client.execute("import machine; machine.reset()");
            });
        }
        for (const DeviceManager::Found& device : manager.found())
        {
            if (device.address != address || connecting)
                continue;
            connecting = true;
            manager.stopScan();
            manager.connect(device);
            break;
        }
    }
    const bool connected = manager.active() != nullptr;
    expect("connected at the end", connected);
    return !connected;
}

int list()
{
    for (const SerialPort& port : systemSerialPorts()->list())
        say("{}  {}  {}", port.path, port.product, port.id());
    say("Looking for hubs over Bluetooth…");
    std::stop_source stop;
    const std::jthread timer([&] {
        std::this_thread::sleep_for(8s);
        stop.request_stop();
    });
    std::mutex mutex;
    std::map<std::string, BleDevice> seen;
    const base::Result<> scanned = systemBluetooth()->scan(
        [&](const BleDevice& device) {
            const std::lock_guard lock(mutex);
            if (!seen.contains(device.address))
                say("{}  {}  {} dBm", device.address, device.name, device.signal.value_or(0));
            seen[device.address] = device;
        },
        stop.get_token());
    if (!scanned)
        say("{} ({})", i18n::tr(scanned.error()), scanned.error().detail);
    stop.request_stop();
    std::quick_exit(scanned ? 0 : 1); // without waiting for the timer
}

} // namespace

int main(int argc, char** argv)
{
    base::log::start({.stderrLevel = std::getenv("B2OP_DEBUG") ? base::log::Level::Debug : base::log::Level::Warning});
    i18n::setTranslations(
        i18n::Translations::load(base::locatePaths().value().resources.value() / "generated" / "i18n").value());
    if (argc < 2)
        return list();

    const std::string address = argv[1];
    const bool ble = address.size() == 17 && address[2] == ':';
    const std::unique_ptr<SerialPorts> ports = systemSerialPorts();
    const std::unique_ptr<Bluetooth> bluetooth = systemBluetooth();
    if (argc > 3 && std::string_view(argv[2]) == "again")
    {
        for (int i = 0; i < std::atoi(argv[3]); ++i)
        {
            Listener quiet;
            HubClient client(ble ? bluetooth->transport(address, address) : ports->transport({.path = address}), quiet);
            const auto begin = Clock::now();
            if (check("connect", client.connect(), begin))
            {
                std::this_thread::sleep_for(1500ms);
                expect("and it stays connected", client.ping().has_value());
            }
        }
        return failures != 0;
    }

    if (argc > 3 && std::string_view(argv[2]) == "return")
        return waitForReturn(address, std::atoi(argv[3]));

    Listener listener;
    HubClient client(ble ? bluetooth->transport(address, address) : ports->transport({.path = address}), listener);

    auto start = Clock::now();
    if (!check("connect", client.connect(), start))
        return 1;
    const Hello& hello = client.hello();
    say("        {} {}, firmware {}, protocol {}, \"{}\", {}", hello.boardName, hello.boardVersion, hello.firmware,
        hello.version.toString(), hello.deviceName, hello.chipId);
    say("        features: {}", formatFeatureList(hello.caps->features));
    say("        largest fast write: {}", client.transport().maxPayload());

    start = Clock::now();
    for (int i = 0; i < 50; ++i)
        failures += !client.ping();
    say("        ping: {:.1f} ms", secondsSince(start) * 1000 / 50);

    if (argc > 3 && std::string_view(argv[2]) == "live")
    {
        check("watch", client.watchLive(true), Clock::now());
        const int seconds = std::atoi(argv[3]);
        for (int i = 1; i <= seconds && !listener.lost; ++i)
        {
            std::this_thread::sleep_for(1s);
            if (i % 60 == 0 || i == seconds)
                say("        {} s: {} messages, ping {}", i, listener.live.load(), client.ping().has_value());
        }
        expect("the link is still there", !listener.lost);
        client.close();
        return failures != 0;
    }

    const bool card = boardProfile(hello.boardName, *hello.caps).has("sd");
    const std::string folder = card ? "/sd/b2op-test" : "/b2op-test";
    // A program of the user is started again at the end.
    std::this_thread::sleep_for(300ms);
    const std::string before = client.isProgramRunning() ? listener.program : "";
    if (!before.empty())
        check("stop the program", client.stopProgram(), Clock::now());
    std::this_thread::sleep_for(500ms);
    listener.takeOutput();
    check("make folder", client.makeFolder(folder), Clock::now());
    transferFiles(client, folder);
    runPrograms(client, listener, folder);
    check("watch live state", client.watchLive(true), Clock::now());
    std::this_thread::sleep_for(500ms);
    say("        {} messages", listener.live.load());
    if (!boardProfile(hello.boardName, *hello.caps).liveSections.empty())
        expect("the hub reports its state", listener.live > 0);
    check("stop watching", client.watchLive(false), Clock::now());
    check("delete folder", client.remove(folder), Clock::now());
    if (!before.empty())
        check("start the program again", client.run(before), Clock::now());
    start = Clock::now();
    client.close();
    say("ok      {:<28} {:8.3f} s", "close", secondsSince(start));
    say("{}", failures ? fmt::format("{} FAILED", failures) : "Everything works.");
    // BlueZ ends the connection two seconds later. The next run would still find it and then lose it.
    if (ble)
        std::this_thread::sleep_for(3s);
    return failures != 0;
}
