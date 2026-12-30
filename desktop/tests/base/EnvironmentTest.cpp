#include "base/Environment.h"

#include <doctest/doctest.h>

using b2op::base::Environment;

TEST_CASE("Environment reads, changes and removes variables")
{
    Environment environment = Environment::current();
    CHECK(environment.get("PATH").has_value());
    environment.set("B2OP_TEST", "első=második");
    CHECK(environment.get("B2OP_TEST") == "első=második");
    environment.unset("B2OP_TEST");
    CHECK_FALSE(environment.get("B2OP_TEST").has_value());
    environment.unset("B2OP_TEST");
}

#ifdef _WIN32
TEST_CASE("Names ignore case on Windows")
{
    Environment environment;
    environment.set("Path", "x");
    environment.set("PATH", "y");
    CHECK(environment.variables().size() == 1);
    CHECK(environment.get("path") == "y");
}
#else
TEST_CASE("External programs do not see the AppImage")
{
    Environment environment;
    environment.set("APPDIR", "/tmp/.mount_b2opXYZ");
    environment.set("APPIMAGE", "/home/me/editor.AppImage");
    environment.set("ARGV0", "editor.AppImage");
    environment.set("OWD", "/home/me");
    environment.set("PATH", "/tmp/.mount_b2opXYZ/usr/bin:/usr/bin:/tmp/.mount_b2opXYZ-other:/bin");
    environment.set("LD_LIBRARY_PATH", "/tmp/.mount_b2opXYZ/usr/lib");
    environment.set("PYTHONHOME", "/tmp/.mount_b2opXYZ/usr");
    environment.set("XDG_DATA_DIRS", "/usr/share::");
    environment.set("HOME", "/home/me");
    environment.removeAppImage();

    CHECK(environment.variables() == Environment::Variables{
                                         {"HOME", "/home/me"},
                                         {"PATH", "/usr/bin:/tmp/.mount_b2opXYZ-other:/bin"},
                                         {"XDG_DATA_DIRS", "/usr/share::"},
                                     });
}

TEST_CASE("Outside an AppImage nothing changes")
{
    Environment environment;
    environment.set("LD_LIBRARY_PATH", "/opt/lib");
    environment.set("OWD", "mine");
    const Environment::Variables before = environment.variables();
    environment.removeAppImage();
    CHECK(environment.variables() == before);
}
#endif
