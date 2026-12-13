#include "TextSearch.h"

#include "base/Strings.h"

#include <algorithm>
#include <regex>

namespace b2op::ui
{

namespace
{

constexpr const char* kBadPattern = "desktop.search.badPattern";

std::string escapeRegex(std::string_view text)
{
    std::string out;
    for (const char c : text)
    {
        if (std::string_view("\\^$.|?*+()[]{}").find(c) != std::string_view::npos)
            out += '\\';
        out += c;
    }
    return out;
}

/// Lines with their byte offsets.
struct LineView
{
    std::size_t start;
    std::string_view text;
};

std::vector<LineView> linesOf(std::string_view text)
{
    std::vector<LineView> lines;
    std::size_t start = 0;
    while (true)
    {
        std::size_t end = text.find('\n', start);
        const bool last = end == std::string_view::npos;
        if (last)
            end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        lines.push_back({start, line});
        if (last)
            break;
        start = end + 1;
    }
    return lines;
}

bool isAsciiLetter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

char lowerAscii(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

char upperAscii(char c)
{
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

/// Parts between the commas that are not in braces.
std::vector<std::string_view> splitOutsideBraces(std::string_view text)
{
    std::vector<std::string_view> parts;
    int depth = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '{')
            ++depth;
        else if (text[i] == '}' && depth > 0)
            --depth;
        else if (text[i] == ',' && depth == 0)
        {
            parts.push_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(text.substr(start));
    return parts;
}

/// One code point of `s`, which is not empty.
std::size_t codePointLength(std::string_view s)
{
    std::size_t n = 1;
    while (n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80)
        ++n;
    return n;
}

bool globMatch(std::string_view pattern, std::string_view path)
{
    while (!pattern.empty())
    {
        if (pattern.starts_with("**"))
        {
            pattern.remove_prefix(2);
            if (pattern.starts_with('/'))
            {
                // No folder, or any number of them.
                const std::string_view rest = pattern.substr(1);
                if (globMatch(rest, path))
                    return true;
                for (std::size_t i = 0; i < path.size(); ++i)
                {
                    if (path[i] == '/' && globMatch(rest, path.substr(i + 1)))
                        return true;
                }
                return false;
            }
            for (std::size_t i = 0; i <= path.size(); ++i)
            {
                if (globMatch(pattern, path.substr(i)))
                    return true;
            }
            return false;
        }
        const char c = pattern.front();
        if (c == '*')
        {
            pattern.remove_prefix(1);
            for (std::size_t i = 0; i <= path.size(); ++i)
            {
                if (globMatch(pattern, path.substr(i)))
                    return true;
                if (i < path.size() && path[i] == '/')
                    break;
            }
            return false;
        }
        if (c == '{')
        {
            int depth = 0;
            std::size_t close = 0;
            for (std::size_t i = 0; i < pattern.size() && close == 0; ++i)
            {
                if (pattern[i] == '{')
                    ++depth;
                else if (pattern[i] == '}' && --depth == 0)
                    close = i;
            }
            if (close != 0)
            {
                const std::string_view rest = pattern.substr(close + 1);
                for (const std::string_view choice : splitOutsideBraces(pattern.substr(1, close - 1)))
                {
                    if (globMatch(std::string(choice) + std::string(rest), path))
                        return true;
                }
                return false;
            }
            // Without its closing brace, it is an ordinary character.
        }
        if (path.empty())
            return false;
        if (c == '?')
        {
            if (path.front() == '/')
                return false;
            pattern.remove_prefix(1);
            path.remove_prefix(codePointLength(path));
            continue;
        }
        if (c == '[')
        {
            const std::size_t close = pattern.find(']', 2);
            if (close != std::string_view::npos)
            {
                std::string_view set = pattern.substr(1, close - 1);
                const bool negated = set.starts_with('!') || set.starts_with('^');
                if (negated)
                    set.remove_prefix(1);
                const char got = lowerAscii(path.front());
                bool found = false;
                for (std::size_t i = 0; i < set.size(); ++i)
                {
                    if (i + 2 < set.size() && set[i + 1] == '-')
                    {
                        found = found || (got >= lowerAscii(set[i]) && got <= lowerAscii(set[i + 2]));
                        i += 2;
                    }
                    else
                        found = found || got == lowerAscii(set[i]);
                }
                if (found == negated || path.front() == '/')
                    return false;
                pattern.remove_prefix(close + 1);
                path.remove_prefix(1);
                continue;
            }
        }
        if (lowerAscii(c) != lowerAscii(path.front()))
            return false;
        pattern.remove_prefix(1);
        path.remove_prefix(1);
    }
    return path.empty();
}

} // namespace

std::string withCaseOf(std::string replacement, std::string_view matched)
{
    const bool letters = std::ranges::any_of(matched, isAsciiLetter);
    if (!letters || replacement.empty())
        return replacement;
    const bool hasLower = std::ranges::any_of(matched, [](char c) { return c >= 'a' && c <= 'z'; });
    const bool hasUpper = std::ranges::any_of(matched, [](char c) { return c >= 'A' && c <= 'Z'; });
    if (!hasLower)
    {
        std::ranges::transform(replacement, replacement.begin(), upperAscii);
        return replacement;
    }
    if (!hasUpper)
    {
        std::ranges::transform(replacement, replacement.begin(), lowerAscii);
        return replacement;
    }
    // Mixed: only the first letter counts.
    if (isAsciiLetter(matched.front()))
        replacement.front() = matched.front() == upperAscii(matched.front()) ? upperAscii(replacement.front())
                                                                               : lowerAscii(replacement.front());
    return replacement;
}

bool matchesGlobs(std::string_view path, std::string_view patterns)
{
    for (std::string_view pattern : splitOutsideBraces(patterns))
    {
        pattern = base::trim(pattern);
        while (pattern.ends_with('/'))
            pattern.remove_suffix(1);
        if (pattern.empty())
            continue;
        std::string anchored;
        if (pattern.starts_with("./"))
            anchored = pattern.substr(2);
        else if (pattern.starts_with('/'))
            anchored = pattern.substr(1);
        else
            anchored = pattern.starts_with("**/") ? std::string(pattern) : "**/" + std::string(pattern);
        if (globMatch(anchored, path) || globMatch(anchored + "/**", path))
            return true;
    }
    return false;
}

base::Result<std::vector<SearchMatch>> findMatches(std::string_view text, const SearchQuery& query,
                                                   std::string_view replacement, std::size_t limit)
{
    std::vector<SearchMatch> matches;
    if (query.text.empty())
        return matches;
    std::string pattern = query.regex ? query.text : escapeRegex(query.text);
    if (query.wholeWord)
        pattern = "\\b(?:" + pattern + ")\\b";
    std::regex re;
    try
    {
        auto flags = std::regex::ECMAScript;
        if (!query.matchCase)
            flags |= std::regex::icase;
        re = std::regex(pattern, flags);
    }
    catch (const std::regex_error& e)
    {
        return base::fail(kBadPattern, e.what());
    }
    const std::string replace(replacement);
    std::size_t lineNumber = 0;
    for (const LineView& line : linesOf(text))
    {
        for (auto it = std::cregex_iterator(line.text.data(), line.text.data() + line.text.size(), re);
             it != std::cregex_iterator(); ++it)
        {
            const std::cmatch& m = *it;
            if (m.length(0) == 0)
                continue;
            const std::size_t from = static_cast<std::size_t>(m.position(0));
            const std::size_t to = from + static_cast<std::size_t>(m.length(0));
            SearchMatch match;
            match.range = {{lineNumber, lsp::codePointCount(line.text.substr(0, from))},
                           {lineNumber, lsp::codePointCount(line.text.substr(0, to))}};
            match.replacement = query.regex ? m.format(replace) : replace;
            if (query.preserveCase)
                match.replacement = withCaseOf(std::move(match.replacement), {m[0].first, m[0].second});
            matches.push_back(std::move(match));
            if (matches.size() >= limit)
                return matches;
        }
        ++lineNumber;
    }
    return matches;
}

std::string replaceMatches(std::string_view text, const std::vector<SearchMatch>& matches)
{
    std::vector<const SearchMatch*> sorted;
    for (const SearchMatch& m : matches)
        sorted.push_back(&m);
    std::ranges::sort(sorted, [](const SearchMatch* a, const SearchMatch* b) { return a->range.start < b->range.start; });
    std::string out;
    std::size_t done = 0;
    for (const SearchMatch* m : sorted)
    {
        const std::size_t from = lsp::offsetOf(text, m->range.start);
        const std::size_t to = lsp::offsetOf(text, m->range.end);
        if (from < done)
            continue; // overlapping
        out.append(text.substr(done, from - done));
        out += m->replacement;
        done = to;
    }
    out.append(text.substr(done));
    return out;
}

} // namespace b2op::ui
