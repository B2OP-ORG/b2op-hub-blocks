#include "app/Application.h"

#include "TestSupport.h"
#include "app/Doctor.h"
#include "base/BuildInfo.h"
#include "base/Process.h"
#include "base/Strings.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace std::chrono_literals;

TEST_CASE("Paths of tools in the settings")
{
    const auto settings = [](const char* text) { return app::toolSettings(base::parseJson(text).value()); };
    const auto tools = settings(R"({"tools": {"python3": "/opt/Saját/python", "ty": "", "esptool": 5, "other": "x"}})");
    CHECK(tools.size() == 1);
    CHECK(tools.at(base::Tool::Python) == base::pathFromUtf8("/opt/Saját/python"));
    CHECK(settings("{}").empty());
    CHECK(settings("[]").empty());
    CHECK(settings(R"({"tools": []})").empty());
}

TEST_CASE("The exported version matches the build")
{
    const base::Paths paths = base::locatePaths().value();
    REQUIRE(paths.resources.has_value());
    const base::Json version = base::readJsonFile(*paths.resources / "generated" / "version.json").value();
    CHECK(version["version"] == base::appVersion());
}

TEST_CASE("The doctor's report names everything")
{
    const test::TemporaryDirectory directory;
    test::makeFakeProgram(directory.path(), "python3", "Python 3.13.1");
    test::makeFakeProgram(directory.path(), "esptool", "esptool.py v3.0");
    base::ToolLocator::Options options;
    options.searchWellKnown = false;
    options.environment = test::environmentWithPath({directory.path()});

    const std::string report = app::doctorReport(base::locatePaths().value(), base::ToolLocator(options));
    CAPTURE(report);
    for (const std::string_view part :
         {base::appVersion(), base::buildType(), std::string_view("SDL 3."), std::string_view("python3      3.13.1"),
          std::string_view("esptool      not usable"), std::string_view("too old: version 3.0.0, needed 4.7"),
          std::string_view("ty           not found")})
        CHECK(report.find(part) != std::string::npos);
    CHECK(report.find("MISSING") == std::string::npos);
}

TEST_CASE("The program itself")
{
    const std::filesystem::path program =
        test::programFile(base::locatePaths().value().executable.parent_path(), "b2op-hub-editor");
    const auto run = [&](const char* argument) {
        base::ProcessOptions options;
        options.program = program;
        options.arguments = {argument};
        return base::runProcess(std::move(options), 120s).value();
    };
    const base::ProcessOutput doctor = run("--doctor");
    CHECK(doctor.exitCode == 0);
    CHECK(doctor.output.find("External programs") != std::string::npos);
    const base::ProcessOutput wrong = run("--nonsense");
    CHECK(wrong.exitCode == 2);
    CHECK(wrong.error.find("Unknown argument: --nonsense") != std::string::npos);
}
