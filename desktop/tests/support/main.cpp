#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "TestSupport.h"

#include <cstdlib>

int main(int argc, char** argv)
{
#ifndef _WIN32
    // Tests delete files: into a trash of their own, not the user's.
    const b2op::test::TemporaryDirectory data;
    setenv("XDG_DATA_HOME", data.path().c_str(), 1);
#endif
    return doctest::Context(argc, argv).run();
}
