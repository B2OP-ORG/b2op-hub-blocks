#include "base/Process.h"

#include "TestSupport.h"
#include "base/ErrorKeys.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace b2op::base;
using namespace std::chrono_literals;
using Stream = Process::Stream;
namespace fs = std::filesystem;

namespace
{

ProcessOptions helper(std::vector<std::string> arguments)
{
    ProcessOptions options;
    options.program = b2op::test::helperProgram();
    options.arguments = std::move(arguments);
    return options;
}

std::string outputOf(ProcessOptions options)
{
    const Result<ProcessOutput> result = runProcess(std::move(options), 30s);
    REQUIRE(result);
    CHECK(result->exitCode == 0);
    return result->output;
}

/// Reads until the stream has given `size` bytes or ends.
std::string readSome(Process& process, Stream stream, std::size_t size)
{
    std::string text;
    while (text.size() < size && process.waitForData(stream, 30s))
        text += process.take(stream);
    return text;
}

} // namespace

TEST_CASE("Exit codes")
{
    CHECK(runProcess(helper({"exit", "0"}), 30s).value().exitCode == 0);
    CHECK(runProcess(helper({"exit", "7"}), 30s).value().exitCode == 7);
#ifndef _WIN32
    CHECK(runProcess(helper({"signal", "9"}), 30s).value().exitCode == 128 + 9);
#endif
}

TEST_CASE("Arguments arrive unchanged")
{
    const std::vector<std::string> arguments = {"plain",      "two words",      "",       "\"quoted\"", "back\\slash\\",
                                                "a\\\"b\\\\", "$HOME %PATH% *", "Ő és ű", "line\nbreak"};
    std::vector<std::string> all = {"echo-arguments"};
    all.insert(all.end(), arguments.begin(), arguments.end());
    std::string expected;
    for (const std::string& argument : arguments)
        expected += "[" + argument + "]\n";
    CHECK(outputOf(helper(all)) == expected);
}

TEST_CASE("Large output on both pipes does not stall the program")
{
    constexpr std::size_t size = 5'000'000;
    const Result<ProcessOutput> result = runProcess(helper({"flood", std::to_string(size)}), 60s);
    REQUIRE(result);
    CHECK(result->output == std::string(size, 'o'));
    CHECK(result->error == std::string(size, 'e'));
}

TEST_CASE("Standard input makes a round trip")
{
    std::string input;
    for (int i = 0; input.size() < 3'000'000; ++i)
        input += std::to_string(i) + (i % 3 ? "\n" : "\r\n");
    input += '\0';
    const Result<ProcessOutput> result = runProcess(helper({"echo-input"}), 60s, input);
    REQUIRE(result);
    CHECK(result->output == input);
}

TEST_CASE("A conversation over open pipes")
{
    Process process = Process::start(helper({"answer-lines"})).value();
    CHECK(readSome(process, Stream::Output, 6) == "ready\n");
    for (int i = 0; i < 50; ++i)
    {
        const std::string line = "message " + std::to_string(i) + "\n";
        process.write(line);
        CHECK(readSome(process, Stream::Output, 4 + line.size()) == "got " + line);
    }
    CHECK_FALSE(process.exitCode().has_value());
    CHECK_FALSE(process.waitForData(Stream::Output, 20ms));

    process.closeInput();
    CHECK(process.waitForExit(30s) == 0);
    CHECK_FALSE(process.waitForData(Stream::Output, 30s));
    CHECK(process.atEnd(Stream::Output));
}

TEST_CASE("Messages go over pipes of their own, stdout stays free")
{
    ProcessOptions options = helper({"echo-messages", std::string(kMessagesInArgument), std::string(kMessagesOutArgument)});
    options.messages = true;
    Process process = Process::start(std::move(options)).value();
    CHECK(readSome(process, Stream::Output, 6) == "ready\n");
    process.send("one");
    CHECK(readSome(process, Stream::Messages, 7) == "got one");
    // Large ones too, in pieces.
    const std::string big(200000, 'x');
    process.send(big);
    std::string back;
    while (back.size() < big.size() && process.waitForData(Stream::Messages, 30s))
        back += process.take(Stream::Messages);
    CHECK(back.size() >= big.size());
    CHECK(back.find("got ") == 0);
    // Only the messages are ours here: the program is ended by killing it.
    process.kill();
    CHECK(process.waitForExit(30s).has_value());
}

TEST_CASE("Without messages, the stream is at its end and sending is ignored")
{
    Process process = Process::start(helper({"exit", "0"})).value();
    process.send("nobody");
    CHECK(process.waitForExit(30s) == 0);
    CHECK(process.atEnd(Stream::Messages));
}

TEST_CASE("onActivity announces output and the end")
{
    std::atomic<int> calls = 0;
    ProcessOptions options = helper({"exit", "3"});
    options.onActivity = [&] { ++calls; };
    Process process = Process::start(std::move(options)).value();
    CHECK(process.waitForExit(30s) == 3);
    while (!process.atEnd(Stream::Output) || !process.atEnd(Stream::Error))
        process.waitForData(Stream::Output, 10ms);
    CHECK(calls >= 1);
}

TEST_CASE("Writing to a program that does not listen is harmless")
{
    Process process = Process::start(helper({"close-input"})).value();
    CHECK(readSome(process, Stream::Output, 6) == "closed");
    process.write(std::string(1'000'000, 'x'));
    process.write("more");
    std::this_thread::sleep_for(50ms);
    process.write("even more");
    CHECK_FALSE(process.exitCode().has_value());
    process.kill();
    CHECK(process.waitForExit(30s).has_value());
}

TEST_CASE("Killing ends the program's children too")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path marker = directory.path() / "marker";
    SUBCASE("kill()")
    {
        Process process = Process::start(helper({"parent", pathToUtf8(marker)})).value();
        CHECK(readSome(process, Stream::Output, 7) == "started");
        process.kill();
        CHECK(process.waitForExit(30s).has_value());
        std::this_thread::sleep_for(2500ms);
    }
    SUBCASE("destructor")
    {
        {
            Process process = Process::start(helper({"parent", pathToUtf8(marker)})).value();
            CHECK(readSome(process, Stream::Output, 7) == "started");
        }
        std::this_thread::sleep_for(2500ms);
    }
    SUBCASE("child left behind by a program that has ended")
    {
        // runProcess() must not wait for the pipes the child still holds.
        const auto start = std::chrono::steady_clock::now();
        CHECK(outputOf(helper({"parent-leaves", pathToUtf8(marker)})) == "started");
        CHECK(std::chrono::steady_clock::now() - start < 1400ms);
        std::this_thread::sleep_for(2500ms);
    }
    CHECK_FALSE(fs::exists(marker));
}

TEST_CASE("The marker of the test above works")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path marker = directory.path() / "marker";
    Process process = Process::start(helper({"parent", pathToUtf8(marker)})).value();
    std::this_thread::sleep_for(3500ms);
    CHECK(fs::exists(marker));
}

TEST_CASE("A program that takes too long is ended")
{
    const auto start = std::chrono::steady_clock::now();
    const Result<ProcessOutput> result = runProcess(helper({"sleep", "60000"}), 200ms);
    REQUIRE_FALSE(result);
    CHECK(result.error().key == errors::kProgramTimeout);
    CHECK(std::chrono::steady_clock::now() - start < 20s);
}

TEST_CASE("A stop request ends the program at once")
{
    std::stop_source stop;
    std::thread stopper([&] {
        std::this_thread::sleep_for(200ms);
        stop.request_stop();
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(runProcess(helper({"sleep", "60000"}), 60s, {}, stop.get_token()));
    CHECK(std::chrono::steady_clock::now() - start < 20s);
    stopper.join();
    // Also when it came before the start.
    CHECK_FALSE(runProcess(helper({"sleep", "60000"}), 60s, {}, stop.get_token()));
}

TEST_CASE("Programs that cannot be started")
{
    const b2op::test::TemporaryDirectory directory;
    ProcessOptions options;
    options.program = "b2op-no-such-program";
    CHECK(Process::start(options).error().key == errors::kProgramNotFound);
    options.program = directory.path() / "missing.exe";
    CHECK(Process::start(options).error().key == errors::kProgramNotFound);
    options.program = directory.path();
    CHECK(Process::start(options).error().key == errors::kProgramNotFound);

    // Runnable by name and permission, but not a program.
    options.program = b2op::test::programFile(directory.path(), "broken");
    REQUIRE(writeFile(options.program, "\x7f"
                                       "ELF nonsense"));
    fs::permissions(options.program, fs::perms::owner_all);
    const Result<Process> broken = Process::start(options);
    REQUIRE_FALSE(broken);
    CHECK(broken.error().key == errors::kProgramStart);
    CHECK_FALSE(broken.error().detail.empty());

    options = helper({"exit", "0"});
    options.workingDirectory = directory.path() / "missing";
    CHECK(Process::start(options).error().key == errors::kProgramStart);
}

TEST_CASE("Working directory and environment")
{
    const b2op::test::TemporaryDirectory directory;
    ProcessOptions options = helper({"directory"});
    options.workingDirectory = directory.path();
    CHECK(fs::equivalent(pathFromUtf8(outputOf(std::move(options))), directory.path()));

    options = helper({"variable", "B2OP_TEST"});
    CHECK(outputOf(options) == "(unset)");
    options.environment.set("B2OP_TEST", "érték = 1");
    CHECK(outputOf(std::move(options)) == "érték = 1");
}

TEST_CASE("Programs are found in the PATH")
{
    const b2op::test::TemporaryDirectory directory;
    const fs::path first = b2op::test::makeFakeProgram(directory.path() / "1", "tool", "first");
    const fs::path second = b2op::test::makeFakeProgram(directory.path() / "2", "tool", "second");
    const Environment environment = b2op::test::environmentWithPath(
        {"relative", directory.path() / "missing", first.parent_path(), second.parent_path()});

    CHECK(findPrograms("tool", environment) == std::vector{first, second});
    CHECK(findPrograms("other", environment).empty());

    ProcessOptions options;
    options.program = "tool";
    options.environment = environment;
    CHECK(outputOf(std::move(options)) == "first");
}
