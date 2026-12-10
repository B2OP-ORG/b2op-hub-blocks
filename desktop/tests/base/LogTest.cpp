#include "base/Log.h"

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

#include <thread>
#include <vector>

using namespace b2op::base;
namespace fs = std::filesystem;

TEST_CASE("The log file records its level and above")
{
    const b2op::test::TemporaryDirectory directory;
    log::Options options;
    options.file = directory.path() / "logs" / "app.log";
    options.stderrLevel = log::Level::Off;
    log::start(options);
    CHECK_FALSE(log::enabled(log::Level::Debug));
    log::debug("device {}", "name");
    log::info("value {}", 42);
    log::error("bad");
    log::stop();
    CHECK_FALSE(log::enabled(log::Level::Error));

    const std::string text = readFile(options.file).value();
    const auto lines = splitLines(text);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].ends_with(" [info] value 42"));
    CHECK(lines[1].ends_with(" [error] bad"));
}

TEST_CASE("A full log file is renamed, and old ones are deleted")
{
    const b2op::test::TemporaryDirectory directory;
    log::Options options;
    options.file = directory.path() / "app.log";
    options.stderrLevel = log::Level::Off;
    options.maxFileSize = 2000;
    options.oldFiles = 2;
    log::start(options);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([] {
            for (int i = 0; i < 100; ++i)
                log::info("{}", std::string(50, 'x'));
        });
    for (std::thread& thread : threads)
        thread.join();
    log::stop();

    int files = 0;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory.path()))
    {
        ++files;
        CHECK(entry.file_size() <= options.maxFileSize);
        for (const std::string content = readFile(entry.path()).value();
             const std::string_view line : splitLines(content))
            CHECK(line.ends_with(std::string(50, 'x')));
    }
    CHECK(files == 3);
}
