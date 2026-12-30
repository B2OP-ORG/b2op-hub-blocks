#include "base/Version.h"

#include <doctest/doctest.h>

using b2op::base::Version;

TEST_CASE("Version::parse accepts whole versions only")
{
    CHECK(Version::parse("2.19.3") == Version{2, 19, 3, {}});
    CHECK(Version::parse("3.12") == Version{3, 12, 0, {}});
    CHECK(Version::parse("7") == Version{7, 0, 0, {}});
    CHECK(Version::parse("2.0.0-beta.1") == Version{2, 0, 0, "beta.1"});

    for (const char* text :
         {"", "x", "v1.2.3", "1.2.3 ", "1..2", "1.", ".1", "1.2.3.4", "-1.2", "1.2.3-", "99999999999.1"})
    {
        CAPTURE(text);
        CHECK_FALSE(Version::parse(text).has_value());
    }
}

TEST_CASE("Version::find reads program output")
{
    CHECK(Version::find("Python 3.12.3\n") == Version{3, 12, 3, {}});
    CHECK(Version::find("esptool.py v4.7.0\n4.7.0\n") == Version{4, 7, 0, {}});
    CHECK(Version::find("esptool v5.1.0") == Version{5, 1, 0, {}});
    CHECK(Version::find("ty 0.0.1-alpha.8 (b1a2 2025-05-01)") == Version{0, 0, 1, "alpha.8"});
    CHECK(Version::find("Python 3.15.0rc1") == Version{3, 15, 0, {}});
    CHECK_FALSE(Version::find("no number").has_value());
    CHECK_FALSE(Version::find("build 42").has_value());
    CHECK_FALSE(Version::find("").has_value());
}

TEST_CASE("Versions are ordered like in the web app")
{
    const auto version = [](const char* text) { return Version::parse(text).value(); };
    CHECK(version("2.10.0") > version("2.9.1"));
    CHECK(version("2.10.0") == version("2.10"));
    CHECK(version("3.0.0") > version("2.99.99"));
    CHECK(version("2.0.0-beta") < version("2.0.0"));
    CHECK(version("2.0.0") > version("2.0.0-beta"));
    CHECK(version("2.0.0-alpha") < version("2.0.0-beta"));
    CHECK(version("2.0.0-beta") > version("1.9.9"));
}

TEST_CASE("Version::toString gives the text back")
{
    CHECK(Version{2, 19, 0, {}}.toString() == "2.19.0");
    CHECK(Version{2, 19, 0, "beta.1"}.toString() == "2.19.0-beta.1");
}
