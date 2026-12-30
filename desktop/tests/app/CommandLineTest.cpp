#include "app/CommandLine.h"

#include <doctest/doctest.h>

using b2op::app::CommandLine;
using b2op::app::parseCommandLine;

TEST_CASE("Command line")
{
    CHECK(parseCommandLine({}).value().action == CommandLine::Action::Run);
    CHECK(parseCommandLine({"--version"}).value().action == CommandLine::Action::Version);
    CHECK(parseCommandLine({"--doctor"}).value().action == CommandLine::Action::Doctor);
    CHECK(parseCommandLine({"--help"}).value().action == CommandLine::Action::Help);
    CHECK(parseCommandLine({"-h"}).value().action == CommandLine::Action::Help);

    CHECK(parseCommandLine({}).value().renderer.empty());
    CHECK(parseCommandLine({"--renderer=software", "--widget-gallery"}).value().renderer == "software");
    CHECK(parseCommandLine({"--widget-gallery"}).value().gallery);

    CHECK_FALSE(parseCommandLine({"--renderer=fast"}));
    CHECK_FALSE(parseCommandLine({"--renderer"}));
    CHECK_FALSE(parseCommandLine({"--nonsense"}));
    CHECK_FALSE(parseCommandLine({""}));
    CHECK_FALSE(parseCommandLine({"--version", "--doctor"}));
}
