#include "docs/Rst.h"

#include "Text.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <vector>

namespace b2op::docs
{

namespace
{

/// Around the number of a literal that is put back at the end (U+E000).
constexpr std::string_view kHole = "\xEE\x80\x80";

/// ``literal`` → hole.
std::string takeLiterals(std::string_view text, std::vector<std::string>& literals)
{
    std::string out;
    for (std::size_t i = 0; i < text.size();)
    {
        if (text.substr(i, 2) == "``")
        {
            const std::size_t end = text.find("``", i + 3);
            if (end != std::string_view::npos && !text.substr(i, end - i).contains('\n'))
            {
                out.append(kHole).append(std::to_string(literals.size())).append(kHole);
                literals.emplace_back(text.substr(i + 2, end - i - 2));
                i = end + 2;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

/// `Title <target>`: title and target.
std::optional<std::pair<std::string_view, std::string_view>> titleAndTarget(std::string_view text)
{
    const std::size_t open = text.find('<');
    if (open == std::string_view::npos || !text.ends_with('>'))
        return std::nullopt;
    const std::string_view target = text.substr(open + 1, text.size() - open - 2);
    if (target.empty() || target.contains('>'))
        return std::nullopt;
    return std::pair(trimEnd(text.substr(0, open)), target);
}

/// Length of ":func:" and the like at the start, or 0.
std::size_t roleLength(std::string_view s)
{
    std::size_t at = s.starts_with(":py:") ? 4 : 1;
    for (const std::string_view role : {"func", "meth", "class", "mod", "attr", "data", "const", "obj", "exc"})
    {
        if (s.starts_with(':') && s.substr(at).starts_with(role) && s.substr(at + role.size()).starts_with(":`"))
            return at + role.size() + 1;
    }
    return 0;
}

std::string roles(std::string_view text, const LinkResolver& resolve)
{
    std::string out;
    for (std::size_t i = 0; i < text.size();)
    {
        const std::size_t start = i + roleLength(text.substr(i));
        const std::size_t end = start > i ? text.find('`', start + 1) : std::string_view::npos;
        if (end == std::string_view::npos || end == start + 1)
        {
            out += text[i++];
            continue;
        }
        const std::string_view target = text.substr(start + 1, end - start - 1);
        const auto titled = titleAndTarget(target);
        const std::string_view ref = trimBoth(titled ? titled->second : target);
        std::string_view shown = titled ? titled->first : ref;
        if (!titled && ref.starts_with('~'))
            shown = ref.substr(std::max<std::size_t>(1, ref.rfind('.') == std::string_view::npos ? 1 : ref.rfind('.') + 1));
        const std::optional<std::string> address = resolve ? resolve(ref) : std::nullopt;
        if (address)
            out.append("[`").append(shown).append("`](").append(*address).append(")");
        else
            out.append("`").append(shown).append("`");
        i = end + 1;
    }
    return out;
}

/// `Text <url>`_ → [Text](url)
std::string links(std::string_view text)
{
    std::string out;
    for (std::size_t i = 0; i < text.size();)
    {
        if (text[i] == '`')
        {
            const std::size_t open = text.find_first_of("`<", i + 1);
            const std::size_t close = open == std::string_view::npos ? open : text.find('>', open);
            if (close != std::string_view::npos && text[open] == '<' && open > i + 1 && close > open + 1 &&
                text.substr(close + 1).starts_with("`_"))
            {
                out.append("[").append(trimEnd(text.substr(i + 1, open - i - 1))).append("](");
                out.append(text.substr(open + 1, close - open - 1)).append(")");
                i = close + 3;
                if (i < text.size() && text[i] == '_')
                    ++i;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

std::string inlineText(std::string_view text, const LinkResolver& resolve)
{
    // Literals first, so that what looks like a role in them stays as it is.
    std::vector<std::string> literals;
    const std::string s = links(roles(takeLiterals(text, literals), resolve));
    std::string out;
    for (std::size_t i = 0; i < s.size();)
    {
        const std::size_t end = std::string_view(s).substr(i).starts_with(kHole) ? s.find(kHole, i + kHole.size()) : std::string::npos;
        if (end != std::string::npos)
        {
            std::size_t index = 0;
            std::from_chars(s.data() + i + kHole.size(), s.data() + end, index);
            if (index < literals.size())
                out.append("`").append(literals[index]).append("`");
            i = end + kHole.size();
            continue;
        }
        out += s[i++];
    }
    return out;
}

/// ".. name:: rest" with one of the names.
struct Directive
{
    std::string_view name, rest;
};

std::optional<Directive> directive(std::string_view t)
{
    if (!t.starts_with("..") || t.size() < 3 || !isSpace(t[2]))
        return std::nullopt;
    t = trimStart(t.substr(2));
    const std::size_t end = t.find("::");
    if (end == std::string_view::npos)
        return std::nullopt;
    return Directive{t.substr(0, end), trimStart(t.substr(end + 2))};
}

bool isSection(std::string_view name)
{
    constexpr std::array<std::string_view, 16> names{"Args",    "Arguments", "Parameters", "Params", "Keyword Args", "Returns",
                                                     "Return",  "Yields",    "Raises",     "Example", "Examples",    "Note",
                                                     "Notes",   "Warning",   "See Also",   "Attributes"};
    return std::ranges::contains(names, name);
}

/// ">>> x", "import x", "x = 1" or "a.b(".
bool looksLikeCode(std::string_view line)
{
    line = trimBoth(line);
    if (line.starts_with(">>>") || line.starts_with("import "))
        return true;
    const std::string_view word = leadingWord(line);
    if (word.empty())
        return false;
    const std::string_view rest = line.substr(word.size());
    if (trimStart(rest).starts_with('='))
        return true;
    if (!rest.starts_with('.'))
        return false;
    const std::string_view second = leadingWord(rest.substr(1));
    return !second.empty() && rest.substr(1 + second.size()).starts_with('(');
}

/// "name (type): text" as a list entry.
std::optional<std::string> namedItem(std::string_view line)
{
    std::size_t stars = 0;
    while (stars < 2 && stars < line.size() && line[stars] == '*')
        ++stars;
    const std::string_view word = leadingWord(line.substr(stars));
    if (word.empty())
        return std::nullopt;
    const std::string_view name = line.substr(0, stars + word.size());
    std::string_view rest = trimStart(line.substr(name.size()));
    std::string_view type;
    if (rest.starts_with('('))
    {
        const std::size_t close = rest.find(')');
        if (close == std::string_view::npos)
            return std::nullopt;
        type = rest.substr(1, close - 1);
        rest = trimStart(rest.substr(close + 1));
    }
    if (!rest.starts_with(':'))
        return std::nullopt;
    std::string out = "- **" + std::string(name) + "**";
    if (!type.empty())
        out.append(" (").append(type).append(")");
    return out.append(": ").append(trimStart(rest.substr(1)));
}

class Converter
{
  public:
    Converter(std::string_view doc, const LinkResolver& resolve) : m_lines(base::split(doc, '\n')), m_resolve(resolve) {}

    std::string run()
    {
        while (m_at < m_lines.size())
            line();
        std::string text = join(m_out, "\n");
        // At most one empty line.
        std::string result;
        std::size_t breaks = 0;
        for (const char c : text)
        {
            breaks = c == '\n' ? breaks + 1 : 0;
            if (breaks <= 2)
                result += c;
        }
        return std::string(trimBoth(result));
    }

  private:
    void add(std::string text) { m_out.push_back(std::move(text)); }
    std::string inl(std::string_view text) const { return inlineText(text, m_resolve); }

    /// The lines indented deeper than `base`, without their common indentation.
    std::vector<std::string> takeIndented(std::size_t base)
    {
        std::vector<std::string_view> block;
        while (m_at < m_lines.size() && (trimBoth(m_lines[m_at]).empty() || indentOf(m_lines[m_at]) > base))
            block.push_back(m_lines[m_at++]);
        while (!block.empty() && trimBoth(block.back()).empty())
            block.pop_back();
        while (!block.empty() && trimBoth(block.front()).empty())
            block.erase(block.begin());
        std::size_t margin = std::numeric_limits<std::size_t>::max();
        for (const std::string_view l : block)
        {
            if (!trimBoth(l).empty())
                margin = std::min(margin, indentOf(l));
        }
        std::vector<std::string> out;
        for (const std::string_view l : block)
            out.emplace_back(l.substr(std::min(margin, l.size())));
        return out;
    }

    void code(std::string_view language, std::size_t base)
    {
        add("```" + std::string(language));
        for (std::string& l : takeIndented(base))
            add(std::move(l));
        add("```");
        add("");
    }

    void admonition(const Directive& d, std::size_t base)
    {
        std::string label = d.name == "seealso" ? "See also" : std::string(d.name);
        label[0] = static_cast<char>(label[0] >= 'a' && label[0] <= 'z' ? label[0] - 'a' + 'A' : label[0]);
        std::vector<std::string> body = takeIndented(base);
        if (!d.rest.empty())
            body.insert(body.begin(), std::string(d.rest));
        std::string text = inl(join(body, "\n"));
        replaceAll(text, "\n", "\n> ");
        add("> **" + label + ":** " + text);
        add("");
    }

    void section(std::string_view name, std::size_t base)
    {
        const std::vector<std::string> body = takeIndented(base);
        add("**" + std::string(name) + ":**");
        add("");
        if (name.starts_with("Example"))
        {
            const bool isCode = std::ranges::any_of(body, looksLikeCode);
            if (isCode)
                add("```python");
            for (std::string_view l : body)
            {
                if (isCode && (l.starts_with(">>>") || l.starts_with("...")))
                    l.remove_prefix(l.substr(3).starts_with(' ') ? 4 : 3);
                add(isCode ? std::string(l) : inl(l));
            }
            if (isCode)
                add("```");
            add("");
            return;
        }
        // "name (type): text" at the block's own indentation; deeper lines go on with it.
        const bool named = name != "Returns" && name != "Return" && name != "Yields";
        std::vector<std::string> items;
        for (const std::string& l : body)
        {
            const std::string trimmed(trimBoth(l));
            if (trimmed.empty())
                continue;
            if (indentOf(l) > 0 && !items.empty())
            {
                items.back() += " " + trimmed;
                continue;
            }
            const std::optional<std::string> item = indentOf(l) == 0 && named ? namedItem(l) : std::nullopt;
            items.push_back(item ? *item : "- " + trimmed);
        }
        for (const std::string& item : items)
            add(inl(item));
        add("");
    }

    void line()
    {
        const std::string_view line = m_lines[m_at++];
        const std::string_view t = trimBoth(line);
        const std::size_t base = indentOf(line);

        if (const std::optional<Directive> d = directive(t))
        {
            if ((d->name == "code-block" || d->name == "code" || d->name == "sourcecode") && leadingWord(d->rest) == d->rest)
            {
                // Options such as ":linenos:".
                const auto isOption = [](std::string_view l) {
                    const std::string_view o = trimStart(l);
                    const std::string_view word = o.starts_with(':') ? leadingWord(o.substr(1)) : std::string_view();
                    return o.size() < l.size() && !word.empty() && o.substr(1 + word.size()).starts_with(':');
                };
                while (m_at < m_lines.size() && isOption(m_lines[m_at]))
                    ++m_at;
                code(d->rest.empty() ? "python" : d->rest, base);
                return;
            }
            if (std::ranges::contains(std::array<std::string_view, 6>{"note", "warning", "tip", "important", "seealso", "hint"}, d->name))
            {
                admonition(*d, base);
                return;
            }
        }
        if (t.ends_with(':') && isSection(t.substr(0, t.size() - 1)))
        {
            section(t.substr(0, t.size() - 1), base);
            return;
        }
        // A paragraph that ends in "::" comes before code.
        if (t.ends_with("::") && !t.starts_with(".."))
        {
            if (t.size() > 2)
                add(inl(t.substr(0, t.size() - 1)));
            while (m_at < m_lines.size() && trimBoth(m_lines[m_at]).empty())
                ++m_at;
            add("");
            code("python", base);
            return;
        }
        // Lists are the same in Markdown. Deep indentation goes, or it would be a code block.
        add(inl(base >= 4 ? t : line));
    }

    std::vector<std::string_view> m_lines;
    const LinkResolver& m_resolve;
    std::size_t m_at = 0;
    std::vector<std::string> m_out;
};

} // namespace

std::string rstToMarkdown(std::string_view doc, const LinkResolver& resolve)
{
    return Converter(doc, resolve).run();
}

} // namespace b2op::docs
