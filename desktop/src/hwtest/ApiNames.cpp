#include "hwtest/ApiNames.h"

#include <algorithm>
#include <array>
#include <set>
#include <string_view>
#include <utility>

namespace b2op::hwtest
{

namespace
{

using docs::Member;

/// Different on every board: the first says so itself, the second has the pins of the board.
constexpr std::array<std::string_view, 2> kNotCompared{"hub.board", "machine.Pin.board"};

/// The words may be on two lines.
bool saysMissing(std::string_view doc)
{
    for (std::size_t at = doc.find("Missing"); at != std::string_view::npos; at = doc.find("Missing", at + 1))
    {
        const std::string_view rest = doc.substr(at + 7);
        const std::size_t next = rest.find_first_not_of(" \n");
        if (next != std::string_view::npos && next > 0 && rest.substr(next).starts_with("on "))
            return true;
    }
    return false;
}

class Checker
{
  public:
    Checker(const docs::Reference& stubs, const std::function<std::vector<std::string>(const std::string&)>& dir)
        : m_stubs(stubs), m_dir(dir)
    {
    }

    NameCheck run()
    {
        for (const std::string& root : m_stubs.roots())
            module(*m_stubs.module(root));
        return std::move(m_result);
    }

  private:
    void module(const docs::Module& module)
    {
        std::set<std::string, std::less<>> there = names(module.name);
        for (const std::string& child : module.children)
        {
            const docs::Module& inner = *m_stubs.module(child);
            if (expect(there, child, saysMissing(inner.doc)) && !std::ranges::contains(kNotCompared, child))
                this->module(inner);
        }
        for (const Member& member : module.members)
        {
            const std::string path = module.name + "." + member.name;
            // "Name = Union[...]" exists only for annotations.
            const bool alias = member.kind == Member::Kind::Attribute && !member.type;
            if (member.name.starts_with('_') || alias)
                there.erase(member.name);
            else if (expect(there, path, saysMissing(member.doc)) && member.kind == Member::Kind::Class)
                type(member, path, module.name);
        }
        extra(module.name, there);
    }

    void type(const Member& type, const std::string& path, const std::string& module)
    {
        if (std::ranges::contains(kNotCompared, path))
            return;
        std::set<std::string, std::less<>> there = names(path);
        for (const Member& member : type.members)
        {
            const std::string inner = path + "." + member.name;
            const bool isMethod = member.kind == Member::Kind::Function && member.decorators.empty();
            const bool isStatic = std::ranges::contains(member.decorators, "staticmethod") ||
                                  std::ranges::contains(member.decorators, "classmethod");
            if (member.name.starts_with('_') || (member.kind != Member::Kind::Class && !isMethod && !isStatic))
                m_result.found += static_cast<int>(there.erase(member.name));
            else if (expect(there, inner, saysMissing(member.doc)) && member.kind == Member::Kind::Class)
                this->type(member, inner, module);
        }
        inherited(type, module, there);
        extra(path, there);
    }

    /// Takes the names of the base classes away.
    void inherited(const Member& type, const std::string& module, std::set<std::string, std::less<>>& there) const
    {
        for (const std::string& base : type.bases)
        {
            const std::optional<docs::Target> target = m_stubs.resolveName(base, module);
            const Member* parent = target ? m_stubs.member(*target) : nullptr;
            if (!parent || parent == &type)
                continue;
            for (const Member& member : parent->members)
                there.erase(member.name);
            inherited(*parent, target->module, there);
        }
    }

    std::set<std::string, std::less<>> names(const std::string& path) const
    {
        std::set<std::string, std::less<>> names;
        for (std::string& name : m_dir(path))
        {
            // Python's own, such as __class__.
            if (!name.starts_with("__"))
                names.insert(std::move(name));
        }
        return names;
    }

    /// Whether the hub has it. Takes it out of the names.
    bool expect(std::set<std::string, std::less<>>& there, const std::string& path, bool mayBeMissing)
    {
        if (there.erase(path.substr(path.rfind('.') + 1)))
        {
            ++m_result.found;
            return true;
        }
        (mayBeMissing ? m_result.missingHere : m_result.notOnHub).push_back(path);
        return false;
    }

    void extra(const std::string& path, const std::set<std::string, std::less<>>& left)
    {
        for (const std::string& name : left)
            if (!name.starts_with('_')) // the inner parts of a class written in Python
                m_result.notInStubs.push_back(path + "." + name);
    }

    const docs::Reference& m_stubs;
    const std::function<std::vector<std::string>(const std::string&)>& m_dir;
    NameCheck m_result;
};

} // namespace

NameCheck checkNames(const docs::Reference& stubs,
                     const std::function<std::vector<std::string>(const std::string& path)>& dir)
{
    return Checker(stubs, dir).run();
}

} // namespace b2op::hwtest
