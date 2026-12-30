#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace b2op::base
{

/// Environment variables as a value, in UTF-8. Names ignore case on Windows.
class Environment
{
  public:
    /// A copy of this process's environment.
    static Environment current();

    /// The environment for programs outside our package. An AppImage adds its own folders
    /// and variables; the system's Python must not load libraries from there.
    static Environment forExternalPrograms();
    /// Removes what an AppImage added.
    void removeAppImage();

    std::optional<std::string> get(std::string_view name) const;
    void set(std::string_view name, std::string_view value);
    void unset(std::string_view name);

    struct NameLess
    {
        using is_transparent = void;
        bool operator()(std::string_view a, std::string_view b) const;
    };
    using Variables = std::map<std::string, std::string, NameLess>;
    const Variables& variables() const { return m_variables; }

  private:
    Variables m_variables;
};

} // namespace b2op::base
