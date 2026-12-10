#include "base/Environment.h"

#include <unistd.h>

namespace b2op::base
{

Environment Environment::current()
{
    Environment environment;
    for (char** entry = environ; entry && *entry; ++entry)
    {
        const std::string_view text = *entry;
        if (const std::size_t equals = text.find('='); equals != std::string_view::npos)
            environment.set(text.substr(0, equals), text.substr(equals + 1));
    }
    return environment;
}

} // namespace b2op::base
