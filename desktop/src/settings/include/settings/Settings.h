#pragma once

#include "base/Json.h"
#include "base/ToolLocator.h"

#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>

namespace b2op::settings
{

// A setting is a constant that says where its value is in the file, what it is by default and
// what values make sense (see Schema.h). Settings::get() checks the file against that, so a
// missing, misspelt or outdated entry is the same as none.

struct BoolSetting
{
    std::string_view path;
    bool fallback;
};

struct NumberSetting
{
    std::string_view path;
    double fallback;
    double min;
    double max;
    double step = 1;
};

/// One of a few words.
struct ChoiceSetting
{
    std::string_view path;
    std::string_view fallback;
    std::span<const std::string_view> values;
};

struct TextSetting
{
    std::string_view path;
    std::string_view fallback;
};

/// The content of settings.json. Entries this version does not know stay in it, so that an
/// older version does not delete the settings of a newer one.
class Settings
{
  public:
    Settings() = default;
    explicit Settings(base::Json json);

    bool get(const BoolSetting& setting) const;
    double get(const NumberSetting& setting) const;
    int getInt(const NumberSetting& setting) const;
    /// One of setting.values.
    std::string_view get(const ChoiceSetting& setting) const;
    std::string get(const TextSetting& setting) const;

    void set(const BoolSetting& setting, bool value);
    /// Clamped to the allowed range.
    void set(const NumberSetting& setting, double value);
    void set(const ChoiceSetting& setting, std::string_view value);
    void set(const TextSetting& setting, std::string_view value);
    /// Back to the default: takes the entry out of the file.
    void reset(std::string_view path);
    bool isSet(std::string_view path) const;

    /// Paths of external programs, chosen by the user.
    std::map<base::Tool, std::filesystem::path> tools() const;
    void setTool(base::Tool tool, const std::filesystem::path& program);
    void resetTool(base::Tool tool);

    /// Changed keyboard shortcuts by command id. An empty text means no shortcut.
    std::map<std::string, std::string> shortcuts() const;
    void setShortcut(std::string_view command, std::string_view shortcut);
    void resetShortcut(std::string_view command);

    /// Grows with every change.
    unsigned revision() const { return m_revision; }
    const base::Json& json() const { return m_json; }

  private:
    const base::Json* find(std::string_view path) const;
    void store(std::string_view path, base::Json value);
    void storeIn(std::string_view group, std::string_view name, base::Json value);
    void eraseIn(std::string_view group, std::string_view name);

    base::Json m_json = base::Json::object();
    unsigned m_revision = 0;
};

} // namespace b2op::settings
