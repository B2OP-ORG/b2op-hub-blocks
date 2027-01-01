#include "docs/Pages.h"

#include "Text.h"
#include "docs/Rst.h"

#include <algorithm>
#include <array>

namespace b2op::docs
{

namespace
{

using Kind = Member::Kind;

std::string link(const Target& target)
{
    return "doc:" + target.id();
}

std::string lastPart(const Target& target)
{
    const std::string& name = target.member.empty() ? target.module : target.member;
    return target.member.empty() ? name : name.substr(name.rfind('.') + 1);
}

class Writer
{
  public:
    explicit Writer(const Reference& reference) : m_reference(reference) {}

    std::string module(const Module& mod) const
    {
        std::vector<std::string> out{
            "# " + mod.title,
            "<span class=\"doc-meta\">`import " + mod.name.substr(0, mod.name.find('.')) + "` · `" + mod.name + "`</span>",
            body(mod.doc, mod.name),
        };
        std::vector<const Member*> functions, attributes;
        for (const Member* m : publicMembers(mod.members))
        {
            if (m->kind == Kind::Function)
                functions.push_back(m);
            else if (m->kind == Kind::Attribute)
                attributes.push_back(m);
        }
        const std::vector<const Member*> classes = classesOf(mod);
        if (!mod.children.empty())
        {
            std::vector<std::string> rows;
            for (const std::string& name : mod.children)
            {
                const Module& child = *m_reference.module(name);
                rows.push_back("- [" + child.title + "](doc:api:" + name + ") — " + summary(child.doc));
            }
            out.emplace_back("## Sections");
            out.push_back(join(rows, "\n"));
        }
        if (!attributes.empty())
        {
            // Modules with constants only read best as a table.
            const bool constants = std::ranges::all_of(attributes, [](const Member* a) {
                return std::ranges::all_of(a->name, [](char c) { return isWord(c) && (c < 'a' || c > 'z'); });
            });
            if (constants && attributes.size() > 3)
            {
                out.emplace_back("## Values");
                out.push_back(table(attributes, mod.name));
            }
            else
            {
                out.emplace_back("## Things you can use");
                for (const Member* a : attributes)
                    out.push_back(attribute(*a, mod.name, mod.name, a->name, 3));
            }
        }
        if (!functions.empty())
        {
            out.emplace_back("## Functions");
            for (const Member* f : functions)
                out.push_back(function(*f, mod.name, mod.name, f->name, 3));
        }
        if (!classes.empty())
        {
            out.emplace_back("## Types");
            for (const Member* c : classes)
                out.push_back(classSection(*c, mod.name, 3));
        }
        return join(out, "\n\n");
    }

    /// The card of one entry inside a guide.
    std::string card(std::string_view name) const
    {
        const std::string unknown = "> Unknown reference: `" + std::string(name) + "`";
        const std::optional<Target> target = m_reference.resolveQualified(name);
        const Member* found = target ? m_reference.member(*target) : nullptr;
        if (!found)
            return unknown;
        const std::size_t dot = target->member.rfind('.');
        std::string owner = target->module;
        if (dot != std::string::npos)
        {
            const std::string parents = target->member.substr(0, dot);
            owner = parents.substr(parents.rfind('.') + 1);
        }
        std::string text;
        if (found->kind == Kind::Function)
            text = function(*found, target->module, owner, target->member, 4);
        else if (found->kind == Kind::Attribute)
            text = attribute(*found, target->module, owner, target->member, 4);
        else
            text = "#### " + shownName(found->name) + "\n\n" + body(found->doc, target->module);
        // Without the anchor, which belongs to the reference's page.
        replaceAll(text, "<a id=\"" + anchorFor(target->member) + "\"></a>\n\n", "");
        return "<div class=\"doc-card\">\n\n" + text + "\n[More in the reference →](" + link(*target) + ")\n\n</div>";
    }

  private:
    /// For names in docstrings; in a class also those of its other members.
    std::string markdown(std::string_view doc, const std::string& module, const std::string& cls = {}) const
    {
        return rstToMarkdown(doc, [&](std::string_view name) -> std::optional<std::string> {
            if (name.starts_with('~'))
                name.remove_prefix(1);
            std::optional<Target> target;
            if (!cls.empty() && !name.contains('.'))
                target = m_reference.resolveName(cls + "." + std::string(name), module);
            if (!target)
                target = m_reference.resolveName(name, module);
            return target ? std::optional(link(*target)) : std::nullopt;
        });
    }

    std::string body(std::string_view doc, const std::string& module, const std::string& cls = {}) const
    {
        return doc.empty() ? "_No description yet._" : markdown(doc, module, cls);
    }

    /// An annotation, with links to what the reference has.
    std::string typeText(std::string_view type, const std::string& module) const
    {
        constexpr std::array<std::string_view, 15> known{"int",   "float", "str",      "bool",  "bytes",    "None",     "list", "tuple",
                                                         "dict",  "Optional", "Union", "Sequence", "Callable", "Any", "NoReturn"};
        std::string out;
        for (std::size_t i = 0; i < type.size();)
        {
            if (!isWord(type[i]) || (type[i] >= '0' && type[i] <= '9'))
            {
                out += type[i++];
                continue;
            }
            std::size_t end = i;
            while (end < type.size() && (isWord(type[end]) || type[end] == '.'))
                ++end;
            const std::string_view name = type.substr(i, end - i);
            i = end;
            const std::optional<Target> target = std::ranges::contains(known, name) ? std::nullopt : m_reference.resolveName(name, module);
            if (std::ranges::contains(known, name))
                out += name;
            else if (target)
                out += "[" + shownName(lastPart(*target)) + "](" + link(*target) + ")";
            else
                out += shownName(name);
        }
        return out;
    }

    static std::string heading(const std::string& anchorPath, int level, const std::string& text)
    {
        return "<a id=\"" + anchorFor(anchorPath) + "\"></a>\n\n" + std::string(static_cast<std::size_t>(level), '#') + " " + text + "\n\n";
    }

    std::string function(const Member& f, const std::string& module, const std::string& owner, const std::string& anchorPath, int level) const
    {
        const bool init = f.name == "__init__";
        const std::string call = init ? owner : shownName(owner) + "." + f.name;
        std::string code = call + shownName(f.signature);
        for (const std::string& overload : f.overloads)
            code += "\n" + call + shownName(overload);
        return heading(anchorPath, level, init ? "Create a " + owner : f.name + "()") + "```python\n" + code + "\n```\n\n" +
               body(f.doc, module, owner == module ? "" : owner) + "\n";
    }

    std::string attribute(const Member& a, const std::string& module, const std::string& owner, const std::string& anchorPath, int level) const
    {
        const std::string type = a.type && !a.type->empty() ? " — " + typeText(*a.type, module) : "";
        const std::string value = a.value ? "value = `" + *a.value + "`" : "";
        return heading(anchorPath, level, shownName(owner) + "." + a.name) + "<span class=\"doc-meta\">" + value + type + "</span>\n\n" +
               (a.doc.empty() ? "" : markdown(a.doc, module, owner == module ? "" : owner)) + "\n";
    }

    std::string table(const std::vector<const Member*>& attributes, const std::string& module) const
    {
        std::string out = "| Name | Value | Meaning |\n|---|---|---|\n";
        bool first = true;
        for (const Member* a : attributes)
        {
            out += std::string(first ? "" : "\n") + "| <a id=\"" + anchorFor(a->name) + "\"></a>`" + module + "." + a->name + "` | " +
                   a->value.value_or("") + " | " + (a->doc.empty() ? "" : markdown(summary(a->doc), module)) + " |";
            first = false;
        }
        return out + "\n";
    }

    std::string classSection(const Member& cls, const std::string& module, int level) const
    {
        std::vector<std::string> parts{heading(cls.name, level, shownName(cls.name)) + body(cls.doc, module, cls.name) + "\n"};
        std::vector<std::string> bases;
        for (const std::string& base : cls.bases)
        {
            if (const std::optional<Target> target = m_reference.resolveName(base, module))
                bases.push_back("[" + shownName(target->member.empty() ? target->module : target->member) + "](" + link(*target) + ")");
        }
        if (!bases.empty())
            parts.push_back("_Also has everything from " + join(bases, ", ") + "._\n");
        std::vector<const Member*> members;
        for (const Member& m : cls.members)
        {
            if (m.name == "__init__" && !cls.name.starts_with('_')) // a program can't create those
                members.push_back(&m);
        }
        std::ranges::copy(publicMembers(cls.members), std::back_inserter(members));
        for (const Member* m : members)
        {
            const std::string path = cls.name + "." + m->name;
            if (m->kind == Kind::Function)
                parts.push_back(function(*m, module, cls.name, path, level + 1));
            else if (m->kind == Kind::Attribute)
                parts.push_back(attribute(*m, module, cls.name, path, level + 1));
            else
                parts.push_back(classSection(*m, module, level + 1));
        }
        return join(parts, "\n");
    }

    const Reference& m_reference;
};

/// The words of a ":::" line; nothing for other lines.
std::optional<std::vector<std::string_view>> marker(std::string_view line)
{
    if (!line.starts_with(":::"))
        return std::nullopt;
    std::vector<std::string_view> words;
    line = trimBoth(line.substr(3));
    while (!line.empty())
    {
        const std::string_view word = line.substr(0, std::ranges::find_if(line, isSpace) - line.begin());
        words.push_back(word);
        line = trimStart(line.substr(word.size()));
    }
    return words;
}

} // namespace

std::string anchorFor(std::string_view member)
{
    std::string out = "api-" + std::string(member);
    replaceAll(out, ".", "-");
    return out;
}

std::string modulePage(const Module& module, const Reference& reference)
{
    return Writer(reference).module(module);
}

std::string withoutWebParts(std::string_view markdown)
{
    std::vector<std::string_view> out;
    std::optional<std::string_view> section;
    for (const std::string_view line : base::split(markdown, '\n'))
    {
        const auto words = marker(line);
        if (words && words->size() == 2 && words->front() == "only")
            section = words->back();
        else if (words && words->size() == 1 && words->front() == "setup")
        {
            section = "setup";
            out.emplace_back("<!-- setup");
        }
        else if (section && words && words->empty())
        {
            if (*section == "setup")
                out.emplace_back("-->");
            section.reset();
        }
        else if (!section || *section == "desktop" || *section == "setup")
            out.push_back(line);
    }
    return join(out, "\n");
}

std::string expandGuide(std::string_view markdown, const Reference& reference)
{
    const Writer writer(reference);
    std::vector<std::string> out;
    for (const std::string_view line : base::split(markdown, '\n'))
    {
        const auto words = marker(line);
        const bool api = words && words->size() == 2 && words->front() == "api";
        out.push_back(api ? writer.card(words->back()) : std::string(line));
    }
    return join(out, "\n");
}

std::string titleOf(std::string_view markdown, std::string_view fallback)
{
    for (const std::string_view line : base::split(markdown, '\n'))
    {
        if (line.starts_with("# "))
            return std::string(trimBoth(line.substr(2)));
    }
    return std::string(fallback);
}

} // namespace b2op::docs
