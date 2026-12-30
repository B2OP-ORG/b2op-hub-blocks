#include "docs/StubParser.h"

#include "Text.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace b2op::docs
{

namespace
{

constexpr std::string_view kDocQuote = "\"\"\"";

/// Without a trailing # comment outside of strings.
std::string_view stripComment(std::string_view line)
{
    std::string_view quote;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (!quote.empty())
        {
            if (c == '\\')
                ++i;
            else if (line.substr(i).starts_with(quote))
            {
                i += quote.size() - 1;
                quote = {};
            }
            continue;
        }
        if (c == '#')
            return trimEnd(line.substr(0, i));
        if (c == '"' || c == '\'')
        {
            const std::string_view triple = c == '"' ? "\"\"\"" : "'''";
            quote = line.substr(i).starts_with(triple) ? triple : triple.substr(0, 1);
            i += quote.size() - 1;
        }
    }
    return line;
}

/// Brackets opened minus closed, without those in strings.
int depthDelta(std::string_view line)
{
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (quote)
        {
            if (c == '\\')
                ++i;
            else if (c == quote)
                quote = 0;
        }
        else if (c == '"' || c == '\'')
            quote = c;
        else if (c == '(' || c == '[' || c == '{')
            ++depth;
        else if (c == ')' || c == ']' || c == '}')
            --depth;
    }
    return depth;
}

/// Where the text of a triple-quoted string starts in a trimmed line, or npos.
std::size_t tripleStart(std::string_view line)
{
    const std::size_t at = !line.empty() && std::string_view("rRuUbB").contains(line.front()) ? 1 : 0;
    const std::string_view rest = line.substr(at);
    return rest.starts_with("\"\"\"") || rest.starts_with("'''") ? at + 3 : std::string_view::npos;
}

bool isDoc(const LogicalLine& line)
{
    return line.text.starts_with(kDocQuote);
}

std::string docOf(const LogicalLine& line)
{
    return cleanDoc(std::string_view(line.text).substr(kDocQuote.size()));
}

struct Def
{
    std::string_view name, params, result, body;
};

/// "def name(params) -> result: body"
std::optional<Def> matchDef(std::string_view t)
{
    if (t.starts_with("async") && t.size() > 5 && isSpace(t[5]))
        t = trimStart(t.substr(5));
    if (!t.starts_with("def") || t.size() < 4 || !isSpace(t[3]))
        return std::nullopt;
    t = trimStart(t.substr(3));
    Def def;
    def.name = leadingWord(t);
    t = trimStart(t.substr(def.name.size()));
    if (def.name.empty() || !t.starts_with('('))
        return std::nullopt;
    // The last bracket that something fitting follows.
    for (std::size_t close = t.rfind(')'); close != std::string_view::npos; close = close ? t.rfind(')', close - 1) : std::string_view::npos)
    {
        std::string_view rest = trimStart(t.substr(close + 1));
        def.params = t.substr(0, close + 1);
        def.result = {};
        if (rest.starts_with("->"))
        {
            rest = trimStart(rest.substr(2));
            const std::size_t colon = rest.find(':', 1);
            if (rest.empty() || colon == std::string_view::npos)
                continue;
            def.result = trimBoth(rest.substr(0, colon));
            rest = rest.substr(colon);
        }
        if (!rest.starts_with(':'))
            continue;
        def.body = trimStart(rest.substr(1));
        return def;
    }
    return std::nullopt;
}

struct ClassLine
{
    std::string_view name, bases, body;
};

std::optional<ClassLine> matchClass(std::string_view t)
{
    if (!t.starts_with("class") || t.size() < 6 || !isSpace(t[5]))
        return std::nullopt;
    t = trimStart(t.substr(5));
    ClassLine line;
    line.name = leadingWord(t);
    t = trimStart(t.substr(line.name.size()));
    if (line.name.empty())
        return std::nullopt;
    if (t.starts_with('('))
    {
        for (std::size_t close = t.rfind(')'); close != std::string_view::npos && close > 0; close = t.rfind(')', close - 1))
        {
            const std::string_view rest = trimStart(t.substr(close + 1));
            if (!rest.starts_with(':'))
                continue;
            line.bases = t.substr(1, close - 1);
            line.body = trimStart(rest.substr(1));
            return line;
        }
        return std::nullopt;
    }
    if (!t.starts_with(':'))
        return std::nullopt;
    line.body = trimStart(t.substr(1));
    return line;
}

/// "name: type = value", type and value optional.
std::optional<Member> matchAttribute(std::string_view t)
{
    Member member{.kind = Member::Kind::Attribute, .name = std::string(leadingWord(t))};
    if (member.name.empty())
        return std::nullopt;
    t = trimStart(t.substr(member.name.size()));
    if (t.starts_with(':'))
    {
        t = trimStart(t.substr(1));
        const std::string_view type = t.substr(0, t.find('='));
        if (type.empty())
            return std::nullopt;
        member.type = std::string(trimBoth(type));
        t = t.substr(type.size());
    }
    if (t.empty())
        return member;
    if (!t.starts_with('='))
        return std::nullopt;
    const std::string_view value = trimBoth(t.substr(1));
    if (value.empty())
        return std::nullopt;
    member.value = std::string(value);
    return member;
}

/// Statements without anything for the reference.
bool isOther(std::string_view t)
{
    if (t.starts_with(kDocQuote))
        return true;
    constexpr std::array<std::string_view, 10> words{"import", "if",      "else", "elif",   "try",
                                                     "except", "finally", "pass", "return", "raise"};
    return std::ranges::contains(words, leadingWord(t));
}

std::string withoutSelf(std::string_view params)
{
    std::string_view rest = trimStart(params.substr(1));
    const std::string_view word = leadingWord(rest);
    if (word == "self" || word == "cls")
    {
        rest = trimStart(rest.substr(word.size()));
        if (rest.starts_with(','))
            return "(" + std::string(trimStart(rest.substr(1)));
        if (rest.starts_with(')'))
            return "(" + std::string(rest);
    }
    return std::string(params);
}

std::string resolveRelative(std::string_view module, std::string_view package)
{
    if (!module.starts_with('.'))
        return std::string(module);
    std::size_t dots = 0;
    while (dots < module.size() && module[dots] == '.')
        ++dots;
    std::vector<std::string_view> parts = base::split(package, '.');
    parts.resize(parts.size() - std::min(parts.size(), dots - 1));
    const std::string base = join(parts, ".");
    const std::string_view rest = module.substr(dots);
    return rest.empty() ? base : base + "." + std::string(rest);
}

class Parser
{
  public:
    Parser(std::vector<LogicalLine> lines, std::string package) : m_lines(std::move(lines)), m_package(std::move(package)) {}

    ParsedModule module()
    {
        ParsedModule result;
        if (!m_lines.empty() && isDoc(m_lines[0]) && m_lines[0].indent == 0)
        {
            result.doc = docOf(m_lines[0]);
            m_at = 1;
        }
        result.members = block(0, false);
        result.imports = std::move(m_imports);
        return result;
    }

  private:
    const LogicalLine* next() const { return m_at < m_lines.size() ? &m_lines[m_at] : nullptr; }
    void skipDeeper(std::size_t indent)
    {
        while (next() && next()->indent > indent)
            ++m_at;
    }

    void addImports(std::string_view t)
    {
        t = trimStart(t.substr(4));
        std::size_t n = 0;
        while (n < t.size() && (isWord(t[n]) || t[n] == '.'))
            ++n;
        const std::string module = resolveRelative(t.substr(0, n), m_package);
        t = trimStart(t.substr(n));
        t = trimStart(t.substr(6)); // "import"
        if (t.starts_with('('))
            t.remove_prefix(1);
        if (t.ends_with(')'))
            t.remove_suffix(1);
        for (std::string_view part : base::split(t, ','))
        {
            part = trimBoth(part);
            const std::string_view name = part.substr(0, std::ranges::find_if(part, isSpace) - part.begin());
            std::string_view alias = trimStart(part.substr(name.size()));
            alias = alias.starts_with("as") ? trimBoth(alias.substr(2)) : std::string_view();
            if (!name.empty() && name != "*")
                m_imports[std::string(alias.empty() ? name : alias)] = module + "." + std::string(name);
        }
    }

    static bool isFromImport(std::string_view t)
    {
        if (!t.starts_with("from") || t.size() < 5 || !isSpace(t[4]))
            return false;
        t = trimStart(t.substr(4));
        std::size_t n = 0;
        while (n < t.size() && (isWord(t[n]) || t[n] == '.'))
            ++n;
        const std::string_view rest = trimStart(t.substr(n));
        return n > 0 && rest.starts_with("import") && rest.size() > 7 && isSpace(rest[6]);
    }

    void function(const Def& def, std::size_t indent, bool inClass, const std::vector<std::string>& decorators,
                  std::vector<Member>& members)
    {
        const bool overload = std::ranges::contains(decorators, "overload") || std::ranges::contains(decorators, "typing.overload");
        std::string signature = inClass && !std::ranges::contains(decorators, "staticmethod") ? withoutSelf(def.params) : std::string(def.params);
        if (!def.result.empty())
            signature += " -> " + std::string(def.result);
        const std::string name(def.name);
        std::string doc;
        if (def.body.empty() && next() && next()->indent > indent)
        {
            if (isDoc(*next()))
                doc = docOf(*next());
            skipDeeper(indent);
        }
        const auto existing = std::ranges::find_if(members, [&](const Member& m) {
            return m.kind == Member::Kind::Function && m.name == name && std::ranges::contains(m.decorators, "overload");
        });
        if (existing != members.end())
        {
            // Further variants add signatures; an implementation after them only its docstring.
            if (overload)
                existing->overloads.push_back(std::move(signature));
            if (existing->doc.empty())
                existing->doc = std::move(doc);
            return;
        }
        Member member{.kind = Member::Kind::Function, .name = name, .doc = std::move(doc), .signature = std::move(signature)};
        std::ranges::copy_if(decorators, std::back_inserter(member.decorators), [](const std::string& d) { return d != "overload"; });
        if (overload)
            member.decorators.emplace_back("overload");
        members.push_back(std::move(member));
    }

    std::vector<Member> block(std::size_t indent, bool inClass)
    {
        std::vector<Member> members;
        std::vector<std::string> decorators;
        while (next() && next()->indent >= indent)
        {
            const std::size_t lineIndent = next()->indent;
            const std::string t = next()->text;
            ++m_at;
            if (lineIndent > indent)
                continue; // the body of something skipped
            if (t.starts_with('@'))
            {
                decorators.emplace_back(trimBoth(std::string_view(t).substr(1)));
                continue;
            }
            if (isFromImport(t))
            {
                addImports(t);
                continue;
            }
            if (isOther(t))
            {
                if (t.ends_with(':'))
                    skipDeeper(indent);
            }
            else if (const std::optional<Def> def = matchDef(t))
            {
                function(*def, indent, inClass, decorators, members);
            }
            else if (const std::optional<ClassLine> line = matchClass(t))
            {
                Member cls{.kind = Member::Kind::Class, .name = std::string(line->name)};
                for (std::string_view base : base::split(line->bases, ','))
                {
                    base = trimBoth(base);
                    if (!base.empty() && !base.contains('='))
                        cls.bases.emplace_back(base);
                }
                if (line->body.empty() && next() && next()->indent > indent)
                {
                    const std::size_t bodyIndent = next()->indent;
                    if (isDoc(*next()))
                    {
                        cls.doc = docOf(*next());
                        ++m_at;
                    }
                    cls.members = block(bodyIndent, true);
                }
                members.push_back(std::move(cls));
            }
            else if (std::optional<Member> attribute = matchAttribute(t))
            {
                if (next() && isDoc(*next()) && next()->indent == indent)
                {
                    attribute->doc = docOf(*next());
                    ++m_at;
                }
                members.push_back(std::move(*attribute));
            }
            decorators.clear();
        }
        for (Member& member : members)
        {
            if (member.kind == Member::Kind::Function)
                std::erase(member.decorators, "overload");
        }
        return members;
    }

    std::vector<LogicalLine> m_lines;
    std::string m_package;
    std::size_t m_at = 0;
    std::map<std::string, std::string, std::less<>> m_imports;
};

} // namespace

std::vector<LogicalLine> logicalLines(std::string_view source)
{
    const std::vector<std::string_view> lines = base::splitLines(source);
    std::vector<LogicalLine> out;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string_view trimmed = trimBoth(lines[i]);
        if (trimmed.empty() || trimmed.starts_with('#'))
            continue;
        const std::size_t indent = indentOf(lines[i]);

        // A docstring, possibly over several lines.
        if (const std::size_t start = tripleStart(trimmed); start != std::string_view::npos)
        {
            const std::string_view quote = trimmed.substr(start - 3, 3);
            std::string text(kDocQuote);
            std::string_view rest = trimmed.substr(start);
            for (;;)
            {
                const std::size_t end = rest.find(quote);
                text += rest.substr(0, end);
                if (end != std::string_view::npos || ++i >= lines.size())
                    break;
                text += '\n';
                rest = lines[i];
            }
            out.push_back({indent, std::move(text)});
            continue;
        }

        std::string text(stripComment(trimmed));
        int depth = depthDelta(text);
        while (depth > 0 && i + 1 < lines.size())
        {
            const std::string_view next = stripComment(trimBoth(lines[++i]));
            if (!text.ends_with('(') && !text.ends_with('[') && !next.starts_with(')') && !next.starts_with(']'))
                text += ' ';
            text += next;
            depth += depthDelta(next);
        }
        if (!text.empty())
            out.push_back({indent, std::move(text)});
    }
    return out;
}

std::string cleanDoc(std::string_view doc)
{
    std::string spaces(doc);
    replaceAll(spaces, "\t", "    ");
    const std::vector<std::string_view> lines = base::split(spaces, '\n');
    std::size_t margin = std::numeric_limits<std::size_t>::max();
    for (std::size_t i = 1; i < lines.size(); ++i)
    {
        if (!trimStart(lines[i]).empty())
            margin = std::min(margin, indentOf(lines[i]));
    }
    std::vector<std::string_view> out{trimBoth(lines[0])};
    for (std::size_t i = 1; i < lines.size(); ++i)
        out.push_back(trimEnd(lines[i].size() > margin ? lines[i].substr(margin) : trimStart(lines[i])));
    while (!out.empty() && out.front().empty())
        out.erase(out.begin());
    while (!out.empty() && out.back().empty())
        out.pop_back();
    return join(out, "\n");
}

ParsedModule parseStub(std::string_view source, std::string_view moduleName, bool isPackage)
{
    const std::size_t dot = moduleName.rfind('.');
    const std::string_view package = isPackage ? moduleName : dot == std::string_view::npos ? std::string_view() : moduleName.substr(0, dot);
    return Parser(logicalLines(source), std::string(package)).module();
}

} // namespace b2op::docs
