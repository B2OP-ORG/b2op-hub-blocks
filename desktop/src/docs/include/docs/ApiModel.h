#pragma once

#include "docs/StubParser.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The reference of the hub's Python modules, made from the stubs. Ported from
// src/docs/apiModel.ts.
namespace b2op::docs
{

struct Module
{
    /// "hub.lcd"
    std::string name;
    /// "Screen"
    std::string title;
    std::string doc;
    std::vector<Member> members;
    std::map<std::string, std::string, std::less<>> imports;
    /// Full names of the modules directly inside it, by title.
    std::vector<std::string> children;
};

/// A place in the reference: a module's page, and an entry on it.
struct Target
{
    std::string module;
    /// "port.setPower", or empty for the module itself.
    std::string member;
    friend bool operator==(const Target&, const Target&) = default;

    /// Page id: "api:hub.lcd#on".
    std::string id() const { return "api:" + module + (member.empty() ? "" : "#" + member); }
};
/// The other way round; nothing for ids of other pages.
std::optional<Target> parseTarget(std::string_view id);

struct SearchHit
{
    std::string id;
    std::string label;
    std::string detail;
};

/// Which packages are shown, and friendly names of modules (generated/docs.json).
struct ReferenceNames
{
    std::vector<std::string> roots;
    std::map<std::string, std::string, std::less<>> titles;
};

class Reference
{
  public:
    Reference() = default;
    /// `stubs`: path below the stubs folder ("hub/lcd.pyi") and content. Files of other packages
    /// are left out; a .pyi wins over the .py of the same name.
    Reference(const std::vector<std::pair<std::string, std::string>>& stubs, const ReferenceNames& names);

    const std::map<std::string, Module, std::less<>>& modules() const { return m_modules; }
    const Module* module(std::string_view name) const;
    /// The packages that exist, in their order.
    const std::vector<std::string>& roots() const { return m_roots; }

    /// From a full name: "hub.lcd.on".
    std::optional<Target> resolveQualified(std::string_view name) const;
    /// From a name as written in a module: something imported, something of its own, a full name.
    std::optional<Target> resolveName(std::string_view name, std::string_view fromModule) const;
    const Member* member(const Target& target) const;
    /// The entry that a place in a stub file defines, as a language server gives it. `file`: its
    /// path with '/', in whatever folder; `line` and `column` from 0, in bytes.
    std::optional<Target> definedAt(std::string_view file, std::string_view source, std::size_t line, std::size_t column) const;

    /// Every name in the reference, by page id.
    std::vector<SearchHit> searchIndex() const;

  private:
    std::map<std::string, Module, std::less<>> m_modules;
    std::vector<std::string> m_roots;
};

/// What the reference shows. Also classes like hub.imu._vec3: a program can't make one, but gets objects of them.
std::vector<const Member*> publicMembers(const std::vector<Member>& members);
std::vector<const Member*> classesOf(const Module& module);
/// Names as the reference shows them: "_button.isPressed" becomes "button.isPressed". The _ only says that
/// a program can't import the type. Page ids and anchors keep it.
std::string shownName(std::string_view text);
/// The first sentence of a docstring.
std::string summary(std::string_view doc);

} // namespace b2op::docs
