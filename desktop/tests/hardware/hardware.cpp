// Tries everything with a real hub and prints how long it took:
//
//   b2op_hardware_check                list serial ports, look for hubs over Bluetooth
//   b2op_hardware_check <address>      "/dev/ttyACM0", "COM3" or "AA:BB:CC:DD:EE:FF"
//       --interactive                  also tests that need somebody at the hub
//       --restart                      also tests that break the connection and restart the hub
//       --only=<group>,<group>.<test>  e.g. --only=files,screen.video
//       --language=<code>
//   b2op_hardware_check <address> live <seconds>
//   b2op_hardware_check <address> again <times>      connect and disconnect
//   b2op_hardware_check <address> return <seconds>   switch the hub off and on meanwhile; with
//                                                    0 seconds it restarts by itself
//
// The tests are those of the app ("Run hardware tests" in the menu of a device), in src/hwtest/.
// They write to the folder "b2op-test" on the hub and delete it at the end.

#include "base/Log.h"
#include "base/Paths.h"
#include "base/Strings.h"
#include "device/DeviceManager.h"
#include "device/HubClient.h"
#include "device/Links.h"
#include "hwtest/HardwareTests.h"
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
#include <functional>
#include <map>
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
    if (line.starts_with(">>"))
        return paint(line, "1;36");
    if (line.starts_with("- "))
        return paint(line, "90");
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
    void onLive(const LiveFrame&) override { ++live; }
    void onRestart() override { say("        THE HUB HAS RESTARTED"); }
    void onLost() override
    {
        say("        link lost");
        lost = true;
    }
    std::atomic<int> live = 0;
    std::atomic<bool> lost = false;
};

/// "<b>Press</b>" without the tags, which are for the app.
std::string plain(const std::string& text)
{
    std::string result;
    bool inside = false;
    for (const char c : text)
    {
        inside = inside || c == '<';
        if (!inside)
            result += c;
        inside = inside && c != '>';
    }
    return result;
}

/// Prints the results as they come, and asks the questions of the tests.
class Screen
{
  public:
    explicit Screen(hwtest::HardwareTests& tests) : m_tests(tests)
    {
        tests.changed = [this] { update(); };
        // Never joined: nobody can interrupt the reading. main() leaves without it.
        std::thread([&tests] {
            for (int c = 0; (c = std::getchar()) != EOF;)
            {
                const std::optional<hwtest::Question> question = tests.question();
                const bool waits = question && question->kind == hwtest::Question::Kind::Wait;
                if (!question || (c == '\n' && question->kind != hwtest::Question::Kind::Continue))
                    continue;
                if (c == 's')
                    tests.answer(question->number, hwtest::Answer::Skip);
                else if (!waits && (c == 'y' || c == '\n'))
                    tests.answer(question->number, hwtest::Answer::Yes);
                else if (!waits && c == 'n')
                    tests.answer(question->number, hwtest::Answer::No);
            }
        }).detach();
    }

  private:
    void update()
    {
        const std::vector<hwtest::Entry> entries = m_tests.entries();
        for (; m_printed < entries.size(); ++m_printed)
        {
            const hwtest::Entry& entry = entries[m_printed];
            if (entry.state == hwtest::State::Waiting || entry.state == hwtest::State::Running)
                break;
            const std::string name = entry.group + "." + entry.name;
            const std::string text = entry.problem ? plain(hwtest::describe(*entry.problem)) : entry.note;
            const char* const state = entry.state == hwtest::State::Passed   ? "ok"
                                      : entry.state == hwtest::State::Failed ? "FAILED"
                                                                             : "-";
            say("{:<7} {:<24} {:8.3f} s  {}", state, name, entry.seconds, text);
        }
        const std::optional<hwtest::Question> question = m_tests.question();
        if (!question || question->number == m_asked)
            return;
        m_asked = question->number;
        constexpr const char* keys[] = {"y/n/s(kip)", "Enter/s(kip)", "s(kip)"};
        say(">>      {}  [{}]", plain(i18n::tr(question->text)), keys[static_cast<int>(question->kind)]);
    }

    hwtest::HardwareTests& m_tests;
    std::size_t m_printed = 0;
    int m_asked = 0;
};

/// All tests of the app. `connect` makes a new link.
int runTests(const hwtest::Options& options, const std::function<std::unique_ptr<Transport>()>& link, bool ble)
{
    hwtest::HardwareTests tests(options);
    Screen screen(tests);
    Listener listener;
    auto next = hwtest::HardwareTests::Next::Reconnect;
    bool first = true;
    while (next != hwtest::HardwareTests::Next::Finished)
    {
        const auto start = Clock::now();
        std::unique_ptr<HubClient> client;
        base::Result<> connected;
        do
        {
            // The hub needs a moment to start, and BlueZ ends a connection two seconds later. A
            // new one would still find it and then lose it.
            if (!first)
                std::this_thread::sleep_for(ble ? 3s : 1s);
            client = std::make_unique<HubClient>(link(), listener);
            connected = client->connect();
        } while (!connected && !first && secondsSince(start) < 60);
        if (!check("connect", connected, start))
        {
            tests.giveUp(connected.error());
            break;
        }
        first = false;
        next = tests.run(*client, {});
        client->close();
    }
    if (const std::optional<base::Error> ending = tests.ending())
    {
        ++failures;
        say("FAILED  ended early: {}", hwtest::describe(*ending));
    }
    const int failed = tests.count(hwtest::State::Failed) + failures;
    say("{} passed, {} failed, {} skipped", tests.count(hwtest::State::Passed), tests.count(hwtest::State::Failed),
        tests.count(hwtest::State::Skipped));
    say("{}", failed ? fmt::format("{} FAILED", failed) : "Everything works.");
    // The next run would still find the old connection.
    if (ble)
        std::this_thread::sleep_for(3s);
    return failed != 0;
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

/// Whether a connection lasts.
int watchLive(std::unique_ptr<Transport> link, int seconds)
{
    Listener listener;
    HubClient client(std::move(link), listener);
    if (!check("connect", client.connect(), Clock::now()))
        return 1;
    check("watch", client.watchLive(true), Clock::now());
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

    const auto link = [&] {
        return ble ? bluetooth->transport(address, address) : ports->transport({.path = address});
    };
    if (argc > 3 && std::string_view(argv[2]) == "live")
        return watchLive(link(), std::atoi(argv[3]));

    hwtest::Options options;
    for (int i = 2; i < argc; ++i)
    {
        const std::string_view argument = argv[i];
        if (argument == "--interactive")
            options.interactive = true;
        else if (argument == "--restart")
            options.restart = true;
        else if (argument.starts_with("--only="))
        {
            for (const std::string_view name : base::split(argument.substr(7), ','))
                options.only.emplace(name);
        }
        else if (argument.starts_with("--language="))
            i18n::translations().setLanguage(argument.substr(11));
        else
        {
            say("Unknown argument: {}", argument);
            return 2;
        }
    }
    const int result = runTests(options, link, ble);
    std::quick_exit(result); // without waiting for the keyboard
}
