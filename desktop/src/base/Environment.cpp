#include "base/Environment.h"

#include "base/Strings.h"

#include <algorithm>

namespace b2op::base
{

bool Environment::NameLess::operator()(std::string_view a, std::string_view b) const
{
#ifdef _WIN32
    const auto upper = [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; };
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                        [&](char x, char y) { return upper(x) < upper(y); });
#else
    return a < b;
#endif
}

Environment Environment::forExternalPrograms()
{
    Environment environment = current();
    environment.removeAppImage();
    return environment;
}

void Environment::removeAppImage()
{
    const std::optional<std::string> appDir = get("APPDIR");
    if (!appDir || appDir->empty())
        return;

    const auto isInside = [&](std::string_view entry) {
        return entry == *appDir || (entry.starts_with(*appDir) && entry.substr(appDir->size()).starts_with('/'));
    };
    // Lists of folders: drop the AppImage's entries and keep the user's.
    for (const char* name : {"PATH", "LD_LIBRARY_PATH", "LD_PRELOAD", "PYTHONPATH", "XDG_DATA_DIRS"})
    {
        const std::optional<std::string> value = get(name);
        if (!value)
            continue;
        std::string kept;
        bool removed = false;
        for (const std::string_view entry : split(*value, ':'))
        {
            if (isInside(entry))
            {
                removed = true;
                continue;
            }
            if (!kept.empty())
                kept += ':';
            kept += entry;
        }
        if (!removed)
            continue;
        if (kept.empty())
            unset(name);
        else
            set(name, kept);
    }
    if (const std::optional<std::string> pythonHome = get("PYTHONHOME"); pythonHome && isInside(*pythonHome))
        unset("PYTHONHOME");
    for (const char* name : {"APPDIR", "APPIMAGE", "ARGV0", "OWD"})
        unset(name);
}

std::optional<std::string> Environment::get(std::string_view name) const
{
    const auto found = m_variables.find(name);
    if (found == m_variables.end())
        return std::nullopt;
    return found->second;
}

void Environment::set(std::string_view name, std::string_view value)
{
    m_variables.insert_or_assign(std::string(name), std::string(value));
}

void Environment::unset(std::string_view name)
{
    if (const auto found = m_variables.find(name); found != m_variables.end())
        m_variables.erase(found);
}

} // namespace b2op::base
