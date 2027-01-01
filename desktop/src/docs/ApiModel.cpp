#include "docs/ApiModel.h"

#include "Text.h"

#include <algorithm>

namespace b2op::docs
{

namespace
{

const Member* findMember(const std::vector<Member>& members, std::string_view path)
{
    const std::size_t dot = path.find('.');
    const auto found = std::ranges::find(members, path.substr(0, dot), &Member::name);
    if (found == members.end())
        return nullptr;
    if (dot == std::string_view::npos)
        return &*found;
    return found->kind == Member::Kind::Class ? findMember(found->members, path.substr(dot + 1)) : nullptr;
}

std::string foldAscii(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

} // namespace

std::optional<Target> parseTarget(std::string_view id)
{
    if (!id.starts_with("api:"))
        return std::nullopt;
    id.remove_prefix(4);
    const std::size_t hash = id.find('#');
    const std::string_view module = id.substr(0, hash);
    const std::string_view member = hash == std::string_view::npos ? std::string_view() : id.substr(hash + 1);
    const auto isName = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return isWord(c) || c == '.'; }); };
    if (!isName(module) || (hash != std::string_view::npos && !isName(member)))
        return std::nullopt;
    return Target{std::string(module), std::string(member)};
}

Reference::Reference(const std::vector<std::pair<std::string, std::string>>& stubs, const ReferenceNames& names)
{
    const auto add = [&](std::string_view path, std::string_view source) {
        std::string name(path);
        replaceAll(name, "/", ".");
        const bool package = name == "__init__" || name.ends_with(".__init__");
        if (package)
            name.resize(name.size() - std::min<std::size_t>(name.size(), 9));
        if (!std::ranges::contains(names.roots, std::string_view(name).substr(0, name.find('.'))))
            return;
        ParsedModule parsed = parseStub(source, name, package);
        const auto title = names.titles.find(name);
        m_modules[name] = Module{.name = name,
                                 .title = title == names.titles.end() ? name : title->second,
                                 .doc = std::move(parsed.doc),
                                 .members = std::move(parsed.members),
                                 .imports = std::move(parsed.imports),
                                 .children = {}};
    };
    for (const std::string_view ending : {".py", ".pyi"})
    {
        for (const auto& [path, source] : stubs)
        {
            if (path.ends_with(ending))
                add(std::string_view(path).substr(0, path.size() - ending.size()), source);
        }
    }
    for (const auto& [name, module] : m_modules)
    {
        const std::size_t dot = name.rfind('.');
        if (const auto parent = m_modules.find(name.substr(0, dot)); dot != std::string::npos && parent != m_modules.end())
            parent->second.children.push_back(name);
    }
    for (auto& [name, module] : m_modules)
        std::ranges::stable_sort(module.children, {}, [&](const std::string& child) { return foldAscii(m_modules[child].title); });
    std::ranges::copy_if(names.roots, std::back_inserter(m_roots), [&](const std::string& root) { return m_modules.contains(root); });
}

const Module* Reference::module(std::string_view name) const
{
    const auto found = m_modules.find(name);
    return found == m_modules.end() ? nullptr : &found->second;
}

std::optional<Target> Reference::resolveQualified(std::string_view name) const
{
    // The longest module name that fits.
    for (std::size_t end = name.size(); end != std::string_view::npos && end > 0; end = name.rfind('.', end - 1))
    {
        const Module* found = module(name.substr(0, end));
        if (!found)
            continue;
        if (end == name.size())
            return Target{found->name, ""};
        const std::string_view rest = name.substr(end + 1);
        if (findMember(found->members, rest))
            return Target{found->name, std::string(rest)};
        // Something that the module only passes on.
        const std::size_t dot = rest.find('.');
        const auto imported = found->imports.find(rest.substr(0, dot));
        if (imported != found->imports.end() && imported->second != name)
            return resolveQualified(imported->second + (dot == std::string_view::npos ? "" : std::string(rest.substr(dot))));
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<Target> Reference::resolveName(std::string_view name, std::string_view fromModule) const
{
    if (name.starts_with('~'))
        name.remove_prefix(1);
    if (name.ends_with("()"))
        name.remove_suffix(2);
    if (const Module* from = module(fromModule))
    {
        const std::size_t dot = name.find('.');
        if (const auto imported = from->imports.find(name.substr(0, dot)); imported != from->imports.end())
            return resolveQualified(imported->second + (dot == std::string_view::npos ? "" : std::string(name.substr(dot))));
        if (const std::optional<Target> own = resolveQualified(std::string(fromModule) + "." + std::string(name)))
            return own;
    }
    return resolveQualified(name);
}

const Member* Reference::member(const Target& target) const
{
    const Module* found = module(target.module);
    return found && !target.member.empty() ? findMember(found->members, target.member) : nullptr;
}

std::optional<Target> Reference::definedAt(std::string_view file, std::string_view source, std::size_t line, std::size_t column) const
{
    if (const std::size_t dot = file.rfind('.'); dot != std::string_view::npos && dot > file.rfind('/') + 1)
        file = file.substr(0, dot);
    // The last folder or file with the name of a package.
    std::vector<std::string_view> parts = base::split(file, '/');
    const auto root = std::ranges::find_last_if(parts, [&](std::string_view part) { return std::ranges::contains(m_roots, part); }).begin();
    if (root == parts.end())
        return std::nullopt;
    parts.erase(parts.begin(), root);
    if (parts.back() == "__init__")
        parts.pop_back();
    const Module* found = module(join(parts, "."));
    if (!found)
        return std::nullopt;
    const std::vector<std::string_view> lines = base::splitLines(source);
    if (line >= lines.size())
        return std::nullopt;
    std::string_view here = lines[line];
    std::size_t begin = std::min(column, here.size());
    while (begin > 0 && isWord(here[begin - 1]))
        --begin;
    std::string name(leadingWord(here.substr(begin)));
    if (name.empty() || line == 0)
        return Target{found->name, ""}; // the module itself
    // The classes around it.
    std::size_t indent = indentOf(here);
    for (std::size_t i = line; i > 0 && indent > 0; --i)
    {
        const std::string_view above = lines[i - 1];
        const std::string_view text = trimStart(above);
        if (text.empty() || indentOf(above) >= indent || !text.starts_with("class "))
            continue;
        indent = indentOf(above);
        name = std::string(leadingWord(trimStart(text.substr(6)))) + "." + name;
    }
    return resolveQualified(found->name + "." + name);
}

std::vector<SearchHit> Reference::searchIndex() const
{
    std::vector<SearchHit> hits;
    const auto walk = [&](const auto& self, const std::string& module, const std::vector<Member>& members, const std::string& prefix) -> void {
        for (const Member* m : publicMembers(members))
        {
            const std::string path = prefix.empty() ? m->name : prefix + "." + m->name;
            hits.push_back({Target{module, path}.id(), module + "." + shownName(path) + (m->kind == Member::Kind::Function ? "()" : ""), summary(m->doc)});
            if (m->kind == Member::Kind::Class)
                self(self, module, m->members, path);
        }
    };
    for (const auto& [name, module] : m_modules)
    {
        hits.push_back({Target{name, ""}.id(), module.title == name ? name : module.title + " (" + name + ")", summary(module.doc)});
        walk(walk, name, module.members, "");
    }
    return hits;
}

std::vector<const Member*> publicMembers(const std::vector<Member>& members)
{
    std::vector<const Member*> out;
    for (const Member& m : members)
    {
        if (!m.name.starts_with('_') || m.kind == Member::Kind::Class)
            out.push_back(&m);
    }
    return out;
}

std::vector<const Member*> classesOf(const Module& module)
{
    std::vector<const Member*> out = publicMembers(module.members);
    std::erase_if(out, [](const Member* m) { return m->kind != Member::Kind::Class; });
    return out;
}

std::string shownName(std::string_view text)
{
    const auto isLetter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const bool inWord = i > 0 && (isLetter(text[i - 1]) || text[i - 1] == '_' || (text[i - 1] >= '0' && text[i - 1] <= '9'));
        if (text[i] != '_' || inWord || i + 1 == text.size() || !isLetter(text[i + 1]))
            out += text[i];
    }
    return out;
}

std::string summary(std::string_view doc)
{
    // The first paragraph in one line.
    std::string text;
    bool space = false;
    for (const std::string_view line : base::split(doc, '\n'))
    {
        if (trimBoth(line).empty() && !text.empty())
            break;
        for (const char c : line)
        {
            if (isSpace(c))
                space = true;
            else
            {
                if (space && !text.empty())
                    text += ' ';
                space = false;
                text += c;
            }
        }
        space = true;
    }
    for (std::size_t i = 1; i < text.size(); ++i)
    {
        if ((text[i] == '.' || text[i] == '!' || text[i] == '?') && (i + 1 == text.size() || text[i + 1] == ' '))
        {
            text.resize(i + 1);
            break;
        }
    }
    // Without the ticks of code.
    std::string out;
    for (std::size_t i = 0; i < text.size();)
    {
        if (text[i] == '`')
        {
            const std::size_t start = i + (std::string_view(text).substr(i).starts_with("``") ? 2 : 1);
            const std::size_t end = text.find('`', start);
            if (end != std::string::npos && end > start)
            {
                out.append(text, start, end - start);
                i = end + (std::string_view(text).substr(end).starts_with("``") ? 2 : 1);
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

} // namespace b2op::docs
