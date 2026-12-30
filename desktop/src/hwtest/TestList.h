#pragma once

#include "Context.h"

#include <span>

namespace b2op::hwtest
{

struct Needs
{
    /// Part of the board, as in HELLO.
    const char* feature = nullptr;
    /// Somebody at the hub.
    bool user = false;
    /// Breaks the connection.
    bool restart = false;
    /// A Python interpreter, which simulated hubs do not have.
    bool python = false;
    /// The test of the same group that prepares this one. It always runs first.
    const char* after = nullptr;
};

struct Test
{
    const char* group;
    const char* name;
    /// Returns a note about the result. Throws Failure when something is wrong, or when the test
    /// makes no sense here.
    std::string (*run)(Context& context);
    Needs needs{};
};

// In the order in which they run. Each file has its part.
std::span<const Test> connectionTests();
std::span<const Test> fileTests();
std::span<const Test> projectTests();
std::span<const Test> programTests();
std::span<const Test> pythonTests();
std::span<const Test> liveTests();
std::span<const Test> hubTests();
std::span<const Test> partTests();
std::span<const Test> portTests();
std::span<const Test> pinTests();
std::span<const Test> restartTests();
std::span<const Test> radioTests();

} // namespace b2op::hwtest
