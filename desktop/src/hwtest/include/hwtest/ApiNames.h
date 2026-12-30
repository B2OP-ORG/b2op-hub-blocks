#pragma once

#include "docs/ApiModel.h"

#include <functional>
#include <string>
#include <vector>

namespace b2op::hwtest
{

/// The names that a hub's Python modules have, against those in the stubs.
struct NameCheck
{
    /// How many names were found on both sides.
    int found = 0;
    /// Full names ("machine.TouchPad") that the hub lacks, and the stubs say that some boards do:
    /// their docstring has "Missing on ...".
    std::vector<std::string> missingHere;
    /// The hub lacks them, and the stubs do not mention it.
    std::vector<std::string> notOnHub;
    /// The hub has them, the stubs do not.
    std::vector<std::string> notInStubs;
};

/// `dir`: the names in a module or class on the hub (dir() in Python), given its full name. It
/// is called only for those that exist there.
///
/// dir() of a class knows its methods and constants, but not what only objects have. So
/// attributes of classes are not expected, but what the hub has must be in the stubs.
NameCheck checkNames(const docs::Reference& stubs,
                     const std::function<std::vector<std::string>(const std::string& path)>& dir);

} // namespace b2op::hwtest
