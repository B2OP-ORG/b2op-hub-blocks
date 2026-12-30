#include "TestList.h"

#include "base/Strings.h"

#include <algorithm>

namespace b2op::hwtest
{

using namespace std::chrono_literals;
using device::asBytes;
using device::asText;

namespace
{

constexpr std::string_view kEndless = "import time\nprint(\"started\")\nwhile True:\n    time.sleep_ms(10)\n";

std::string run(Context& t)
{
    const auto start = Clock::now();
    t.startProgram(kEndless);
    t.waitForOutput("started");
    const double time = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    t.check(t.hub().isProgramRunning(), "the program does not run");
    t.check(t.started() == std::vector<std::string>{t.path("test.py")}, "the start was not reported once");
    t.need(t.hub().ping());
    t.stopProgram();
    t.check(!t.hub().isProgramRunning() && t.ended().size() == 1, "the program has not ended");
    return fmt::format("first output after {:.0f} ms", time);
}

std::string ends(Context& t)
{
    const Context::Ending ending = t.runProgram("print(\"one\")\nprint(\"two\")\n");
    t.check(ending.ok, "it ended with an error: {}", ending.message);
    t.check(ending.output == "one\ntwo\n", "output \"{}\"", ending.output);
    return {};
}

std::string error(Context& t)
{
    const Context::Ending ending = t.runProgram("def f():\n    return 1 / 0\nf()\n");
    t.check(!ending.ok, "it ended without an error");
    const std::string all = ending.message + ending.output;
    t.check(all.contains("ZeroDivisionError") && all.contains("line 2"), "no traceback: \"{}\"", ending.message);

    const Context::Ending syntax = t.runProgram("print(\"x\"\nnext line\n");
    t.check(!syntax.ok && (syntax.message + syntax.output).contains("SyntaxError"), "no SyntaxError: \"{}\"",
            syntax.message);
    return {};
}

std::string exits(Context& t)
{
    const Context::Ending ending = t.runProgram("import hub\nprint('a')\nhub.exit()\nprint('b')\n");
    t.check(ending.ok && ending.output == "a\n", "ok: {}, output \"{}\"", ending.ok, ending.output);
    const Context::Ending system = t.runProgram("raise SystemExit\n");
    t.check(system.ok, "SystemExit is an error: {}", system.message);
    return {};
}

/// A project consists of several files, and the hub must not keep the old ones.
std::string modules(Context& t)
{
    const std::string module = t.path("hwtest_part.py");
    for (const int number : {1, 2})
    {
        t.need(t.hub().writeFile(module, asBytes(fmt::format("NUMBER = {}\n", number))));
        const Context::Ending ending = t.runProgram("import hwtest_part\nprint(hwtest_part.NUMBER)\n");
        t.check(ending.ok && ending.output == fmt::format("{}\n", number), "version {}: \"{}\" {}", number,
                ending.output, ending.message);
    }
    t.need(t.hub().remove(module));
    return {};
}

std::string output(Context& t)
{
    constexpr int count = 1000;
    const auto start = Clock::now();
    const Context::Ending ending =
        t.runProgram(fmt::format("for i in range({}):\n    print('line', i, 'Árvíztűrő')\n", count), 30s);
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    t.check(ending.ok, "it ended with an error: {}", ending.message);
    const std::vector<std::string_view> lines = base::splitLines(ending.output);
    for (int i = 0; i < count; ++i)
    {
        const std::string wanted = fmt::format("line {} Árvíztűrő", i);
        t.check(static_cast<std::size_t>(i) < lines.size(), "{} of {} lines arrived", lines.size(), count);
        t.check(lines[static_cast<std::size_t>(i)] == wanted, "\"{}\" instead of \"{}\"",
                lines[static_cast<std::size_t>(i)], wanted);
    }
    return fmt::format("{:.1f} kB/s", static_cast<double>(ending.output.size()) / 1000 / seconds);
}

std::string busy(Context& t)
{
    t.startProgram(kEndless);
    t.waitForOutput("started");
    t.refused(t.execute("print(1)"), "Python while a program runs", "program running");
    t.refused(t.hub().run(t.path("test.py")), "a second program", "busy");
    t.need(t.hub().writeFile(t.path("during.txt"), asBytes("during")));
    t.check(asText(t.need(t.hub().readFile(t.path("during.txt")))) == "during", "the file is wrong");
    t.check(t.hub().isProgramRunning() && t.ended().empty(), "the program has ended");
    t.stopProgram();
    return {};
}

std::string tightLoop(Context& t)
{
    t.startProgram("print(\"started\")\nwhile True:\n    pass\n");
    t.waitForOutput("started");
    t.need(t.hub().ping());
    const auto start = Clock::now();
    t.stopProgram();
    return fmt::format("stopped within {:.0f} ms",
                       std::chrono::duration<double, std::milli>(Clock::now() - start).count());
}

std::string threads(Context& t)
{
    t.checkProgram("import _thread, time\n"
                   "n = 0\n"
                   "def work():\n"
                   "    global n\n"
                   "    while True:\n"
                   "        n += 1\n"
                   "        time.sleep_ms(20)\n"
                   "        if n > 20:\n"
                   "            print('tick')\n"
                   "_thread.start_new_thread(work, ())\n"
                   "time.sleep_ms(300)\n"
                   "assert n > 5, 'the thread does not run: %d' % n\n");
    (void)t.takeOutput();
    t.sleep(400ms);
    t.check(!t.output().contains("tick"), "the thread goes on after the end of the program");
    return {};
}

std::string again(Context& t)
{
    constexpr int count = 15;
    const auto start = Clock::now();
    for (int i = 0; i < count; ++i)
    {
        const Context::Ending ending = t.runProgram(fmt::format("print(\"{}\")\n", i));
        t.check(ending.ok && ending.output == fmt::format("{}\n", i), "run {}: \"{}\" {}", i + 1, ending.output,
                ending.message);
    }
    return fmt::format("{:.0f} ms for upload, start and end",
                       std::chrono::duration<double, std::milli>(Clock::now() - start).count() / count);
}

constexpr Test kTests[] = {
    {"programs", "run", run},
    {"programs", "ends", ends},
    {"programs", "again", again},
    {"programs", "error", error, {.python = true}},
    {"programs", "exits", exits, {.python = true}},
    {"programs", "modules", modules, {.python = true}},
    {"programs", "output", output, {.python = true}},
    {"programs", "busy", busy, {.python = true}},
    {"programs", "tightLoop", tightLoop, {.python = true}},
    {"programs", "threads", threads, {.python = true}},
};

} // namespace

std::span<const Test> programTests()
{
    return kTests;
}

} // namespace b2op::hwtest
