#include "docs/Snippets.h"

#include "base/Strings.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <string_view>

namespace b2op::docs
{

namespace
{

/// What every page takes for granted: the modules, and a motor in the short examples of the
/// reference. What a guide leaves out besides stands in its "::: setup".
constexpr std::string_view kImports = "import hub, lpf2, machine, remote, time\n";
constexpr std::string_view kMotor = "motor = hub.ports.A.device(lpf2.devices.encoder_motor)\n";
/// Lines a page hands on at most; long pages of the reference have many examples.
constexpr std::size_t kMaxCarried = 40;

bool isNameCharacter(char c)
{
    return c == '_' || std::isalnum(static_cast<unsigned char>(c)) != 0;
}

/// An import or "name = …" at the start of a line that is complete by itself.
bool isCarried(std::string_view line)
{
    if (line.empty() || line.ends_with('\\') || line.contains("\"\"\"") || line.contains("'''"))
        return false;
    int open = 0;
    char quote = 0;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (quote != 0)
        {
            if (c == '\\')
                ++i;
            else if (c == quote)
                quote = 0;
        }
        else if (c == '"' || c == '\'')
            quote = c;
        else if (c == '#')
            break;
        else if (c == '(' || c == '[' || c == '{')
            ++open;
        else if (c == ')' || c == ']' || c == '}')
            --open;
    }
    if (open != 0 || quote != 0)
        return false;
    if (line.starts_with("import ") || line.starts_with("from "))
        return true;
    if (std::isdigit(static_cast<unsigned char>(line.front())) != 0)
        return false;
    std::size_t at = 0;
    while (at < line.size() && isNameCharacter(line[at]))
        ++at;
    if (at == 0)
        return false;
    while (at < line.size() && line[at] == ' ')
        ++at;
    return at + 1 < line.size() && line[at] == '=' && line[at + 1] != '=';
}

bool isSignature(std::string_view code)
{
    const std::string_view line = code.substr(0, code.find('\n'));
    return line.contains(") -> ") && !line.starts_with("def ") && !line.starts_with("async ") && !line.ends_with(':');
}

void collect(const std::vector<Block>& blocks, std::vector<const Block*>& codes)
{
    for (const Block& block : blocks)
    {
        if (block.kind == Block::Kind::Code && (block.language == "python" || block.language == "py"))
            codes.push_back(&block);
        collect(block.children, codes);
    }
}

} // namespace

std::vector<Snippet> pythonSnippets(const Document& document)
{
    struct Line
    {
        std::string_view text;
        std::uint32_t origin;
    };
    std::vector<const Block*> codes;
    collect(document.blocks, codes);
    std::deque<Line> carried;
    std::vector<Snippet> out;
    for (const Block* block : codes)
    {
        const Range& range = block->range;
        const std::string_view code = std::string_view(document.text).substr(range.begin, range.end - range.begin);
        if (base::trim(code).empty() || isSignature(code))
            continue;
        Snippet snippet{.range = range, .source = std::string(kImports), .origins = {}};
        // Types it gives to names have to stand before the assignments.
        snippet.source += block->setup;
        if (!snippet.source.ends_with('\n'))
            snippet.source += '\n';
        snippet.source += kMotor;
        snippet.origins.resize(static_cast<std::size_t>(std::ranges::count(snippet.source, '\n')));
        for (const Line& line : carried)
        {
            snippet.source += std::string(line.text) + "\n";
            snippet.origins.emplace_back(line.origin);
        }
        snippet.headerLines = snippet.origins.size();
        snippet.source += std::string(code) + "\n";
        out.push_back(std::move(snippet));

        for (std::size_t at = 0; at <= code.size();)
        {
            const std::size_t end = std::min(code.find('\n', at), code.size());
            const std::string_view line = code.substr(at, end - at);
            if (isCarried(line))
            {
                std::erase_if(carried, [&](const Line& l) { return l.text == line; });
                carried.push_back({line, range.begin + static_cast<std::uint32_t>(at)});
                if (carried.size() > kMaxCarried)
                    carried.pop_front();
            }
            at = end + 1;
        }
    }
    return out;
}

} // namespace b2op::docs
