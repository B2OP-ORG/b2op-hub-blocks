#include "base/Environment.h"

#include "base/Strings.h"

#include <windows.h>

namespace b2op::base
{

Environment Environment::current()
{
    Environment environment;
    wchar_t* const block = GetEnvironmentStringsW();
    if (!block)
        return environment;
    for (const wchar_t* entry = block; *entry;)
    {
        const std::wstring_view text = entry;
        // From the second character on: "=C:=C:\folder" remembers a drive's current directory.
        if (const std::size_t equals = text.find(L'=', 1); equals != std::wstring_view::npos)
            environment.set(fromWide(text.substr(0, equals)), fromWide(text.substr(equals + 1)));
        entry += text.size() + 1;
    }
    FreeEnvironmentStringsW(block);
    return environment;
}

} // namespace b2op::base
