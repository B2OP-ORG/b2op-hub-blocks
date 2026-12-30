#include "settings/Settings.h"

#include "base/Strings.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace b2op::settings
{

using base::Json;

namespace
{

constexpr std::string_view kTools = "tools";
constexpr std::string_view kShortcuts = "shortcuts";

double clamped(const NumberSetting& setting, double value)
{
    return std::isfinite(value) ? std::clamp(value, setting.min, setting.max) : setting.fallback;
}

/// Whole numbers without ".0", as a person or the web app would write them.
Json numberJson(double value)
{
    if (value == std::floor(value) && std::abs(value) < 1e15)
        return static_cast<long long>(value);
    return std::round(value * 1e6) / 1e6;
}

} // namespace

Settings::Settings(Json json) : m_json(std::move(json))
{
    if (!m_json.is_object())
        m_json = Json::object();
}

const Json* Settings::find(std::string_view path) const
{
    const Json* node = &m_json;
    for (const std::string_view name : base::split(path, '.'))
    {
        if (!node->is_object())
            return nullptr;
        const auto next = node->find(name);
        if (next == node->end())
            return nullptr;
        node = &*next;
    }
    return node;
}

bool Settings::get(const BoolSetting& setting) const
{
    const Json* value = find(setting.path);
    return value && value->is_boolean() ? value->get<bool>() : setting.fallback;
}

double Settings::get(const NumberSetting& setting) const
{
    const Json* value = find(setting.path);
    return value && value->is_number() ? clamped(setting, value->get<double>()) : setting.fallback;
}

int Settings::getInt(const NumberSetting& setting) const
{
    return static_cast<int>(std::lround(get(setting)));
}

std::string_view Settings::get(const ChoiceSetting& setting) const
{
    const Json* value = find(setting.path);
    if (value && value->is_string())
    {
        const auto known = std::ranges::find(setting.values, value->get_ref<const std::string&>());
        if (known != setting.values.end())
            return *known;
    }
    return setting.fallback;
}

std::string Settings::get(const TextSetting& setting) const
{
    const Json* value = find(setting.path);
    return value && value->is_string() ? value->get<std::string>() : std::string(setting.fallback);
}

void Settings::store(std::string_view path, Json value)
{
    Json* node = &m_json;
    for (const std::string_view name : base::split(path, '.'))
    {
        // Something else where a group belongs was ignored so far. It goes now.
        if (!node->is_object())
            *node = Json::object();
        node = &(*node)[std::string(name)];
    }
    if (*node == value)
        return;
    *node = std::move(value);
    ++m_revision;
}

void Settings::set(const BoolSetting& setting, bool value)
{
    store(setting.path, value);
}

void Settings::set(const NumberSetting& setting, double value)
{
    store(setting.path, numberJson(clamped(setting, value)));
}

void Settings::set(const ChoiceSetting& setting, std::string_view value)
{
    if (std::ranges::find(setting.values, value) != setting.values.end())
        store(setting.path, std::string(value));
}

void Settings::set(const TextSetting& setting, std::string_view value)
{
    store(setting.path, std::string(value));
}

bool Settings::isSet(std::string_view path) const
{
    return find(path) != nullptr;
}

void Settings::reset(std::string_view path)
{
    if (!isSet(path))
        return;
    // A group that is empty now goes as well, so that nothing tells of a setting that is gone.
    while (true)
    {
        const std::size_t dot = path.rfind('.');
        Json* parent = dot == std::string_view::npos ? &m_json : const_cast<Json*>(find(path.substr(0, dot)));
        parent->erase(std::string(dot == std::string_view::npos ? path : path.substr(dot + 1)));
        if (dot == std::string_view::npos || !parent->empty())
            break;
        path = path.substr(0, dot);
    }
    ++m_revision;
}

// Command ids contain dots, so these two groups are not addressed by a path.

void Settings::storeIn(std::string_view group, std::string_view name, Json value)
{
    Json& entries = m_json[std::string(group)];
    if (!entries.is_object())
        entries = Json::object();
    entries[std::string(name)] = std::move(value);
    ++m_revision;
}

void Settings::eraseIn(std::string_view group, std::string_view name)
{
    const auto entries = m_json.find(group);
    if (entries == m_json.end() || !entries->is_object())
        return;
    if (entries->erase(std::string(name)) > 0)
        ++m_revision;
}

std::map<base::Tool, std::filesystem::path> Settings::tools() const
{
    std::map<base::Tool, std::filesystem::path> result;
    const Json* entries = find(kTools);
    if (!entries || !entries->is_object())
        return result;
    for (const base::Tool tool : base::allTools())
    {
        const auto entry = entries->find(base::toolName(tool));
        if (entry != entries->end() && entry->is_string() && !entry->get_ref<const std::string&>().empty())
            result.emplace(tool, base::pathFromUtf8(entry->get_ref<const std::string&>()));
    }
    return result;
}

void Settings::setTool(base::Tool tool, const std::filesystem::path& program)
{
    storeIn(kTools, base::toolName(tool), base::pathToUtf8(program));
}

void Settings::resetTool(base::Tool tool)
{
    eraseIn(kTools, base::toolName(tool));
}

std::map<std::string, std::string> Settings::shortcuts() const
{
    std::map<std::string, std::string> result;
    const Json* entries = find(kShortcuts);
    if (!entries || !entries->is_object())
        return result;
    for (const auto& [command, shortcut] : entries->items())
    {
        if (shortcut.is_string())
            result.emplace(command, shortcut.get<std::string>());
    }
    return result;
}

void Settings::setShortcut(std::string_view command, std::string_view shortcut)
{
    storeIn(kShortcuts, command, std::string(shortcut));
}

void Settings::resetShortcut(std::string_view command)
{
    eraseIn(kShortcuts, command);
}

} // namespace b2op::settings
