#include "TextSearch.h"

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

} // namespace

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
