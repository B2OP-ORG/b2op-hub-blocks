#include "Markdown.h"

#include "CodeTheme.h"
#include "base/Strings.h"
#include "python/Tokenizer.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include <imgui.h>

#include <cctype>
#include <vector>

namespace b2op::ui
{

namespace
{

void escapeInto(std::string& out, char c)
{
    if (c == '<')
        out += "&lt;";
    else if (c == '>')
        out += "&gt;";
    else if (c == '&')
        out += "&amp;";
    else
        out += c;
}

/// One line of Python, coloured.
void codeLine(std::string_view line, python::LineState& state)
{
    const std::u32string points = python::toCodePoints(line);
    std::vector<python::Token> tokens(points.size());
    state = python::tokenizeLine(points, state, tokens);
    const CodeTheme& theme = codeTheme();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    ImFont* font = fonts().code;
    const float size = ImGui::GetFontSize();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    ImVec2 at = start;
    // Runs of one colour, as UTF-8.
    std::size_t byte = 0;
    for (std::size_t i = 0; i < points.size();)
    {
        std::size_t k = i;
        std::size_t end = byte;
        while (k < points.size() && tokens[k] == tokens[i])
        {
            const char32_t c = points[k];
            end += c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
            ++k;
        }
        const std::string_view run = line.substr(byte, end - byte);
        draw.AddText(font, size, at, theme.tokens[static_cast<std::size_t>(tokens[i])], run.data(), run.data() + run.size());
        at.x += font->CalcTextSizeA(size, FLT_MAX, 0, run.data(), run.data() + run.size()).x;
        byte = end;
        i = k;
    }
    // As wide as the text: a popup sized by its content would cut it off otherwise.
    ImGui::Dummy({at.x - start.x, ImGui::GetTextLineHeight()});
}

} // namespace

std::string markdownInline(std::string_view text)
{
    std::string out;
    bool bold = false;
    bool italic = false;
    for (std::size_t i = 0; i < text.size();)
    {
        const char c = text[i];
        // :role:`name` (reST) → code
        if (c == ':' && i + 1 < text.size())
        {
            const std::size_t tick = text.find(":`", i + 1);
            const std::size_t close = tick == std::string_view::npos ? tick : text.find('`', tick + 2);
            bool role = tick != std::string_view::npos && close != std::string_view::npos && tick - i < 20;
            for (std::size_t k = i + 1; role && k < tick; ++k)
                role = (text[k] >= 'a' && text[k] <= 'z') || text[k] == ':';
            if (role)
            {
                out += "<code>";
                for (std::size_t k = tick + 2; k < close; ++k)
                    escapeInto(out, text[k]);
                out += "</code>";
                i = close + 1;
                continue;
            }
        }
        if (c == '`')
        {
            const std::size_t ticks = text.substr(i, 2) == "``" ? 2 : 1;
            const std::size_t close = text.find(std::string_view("``", ticks), i + ticks);
            if (close != std::string_view::npos)
            {
                out += "<code>";
                for (std::size_t k = i + ticks; k < close; ++k)
                    escapeInto(out, text[k]);
                out += "</code>";
                i = close + ticks;
                continue;
            }
        }
        if (c == '*' && text.substr(i, 2) == "**")
        {
            bold = !bold;
            out += bold ? "<b>" : "</b>";
            i += 2;
            continue;
        }
        if (c == '*' || c == '_')
        {
            const auto isWordChar = [](char x) { return std::isalnum(static_cast<unsigned char>(x)) != 0; };
            const bool canClose = italic && i > 0 && text[i - 1] != ' ' && (i + 1 >= text.size() || !isWordChar(text[i + 1]));
            const bool canOpen = !italic && i + 1 < text.size() && text[i + 1] != ' ' &&
                                 (i == 0 || !isWordChar(text[i - 1])) && text.find(c, i + 2) != std::string_view::npos;
            if (canClose || canOpen)
            {
                italic = !italic;
                out += italic ? "<i>" : "</i>";
                ++i;
                continue;
            }
        }
        if (c == '\\' && i + 1 < text.size() && std::string_view("\\`*_{}[]()#+-.!").find(text[i + 1]) != std::string_view::npos)
        {
            escapeInto(out, text[i + 1]);
            i += 2;
            continue;
        }
        escapeInto(out, c);
        ++i;
    }
    if (bold)
        out += "</b>";
    if (italic)
        out += "</i>";
    return out;
}

void markdownView(std::string_view markdown, float width)
{
    const std::vector<std::string_view> lines = base::splitLines(markdown);
    std::string paragraph;
    const auto flush = [&] {
        if (paragraph.empty())
            return;
        richText(markdownInline(paragraph), {.width = width});
        paragraph.clear();
    };
    bool first = true;
    const auto gap = [&] {
        if (!first)
            ImGui::Dummy({0, px(4)});
        first = false;
    };
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const std::string_view raw = lines[i];
        const std::string_view line = base::trim(raw);
        if (line.starts_with("```"))
        {
            flush();
            gap();
            const std::string_view language = base::trim(line.substr(3));
            const bool python = language.empty() || language == "python" || language == "py" || language == "pycon";
            ImGui::PushFont(fonts().code, 0);
            python::LineState state = 0;
            for (++i; i < lines.size() && !base::trim(lines[i]).starts_with("```"); ++i)
            {
                if (python)
                    codeLine(lines[i], state);
                else
                    ImGui::TextUnformatted(lines[i].data(), lines[i].data() + lines[i].size());
            }
            ImGui::PopFont();
            continue;
        }
        if (line == "---" || line == "***" || line == "___")
        {
            flush();
            ImGui::Dummy({0, px(2)});
            ImGui::Separator();
            first = true;
            continue;
        }
        if (line.empty())
        {
            flush();
            continue;
        }
        if (line.starts_with('#'))
        {
            flush();
            gap();
            std::string_view title = line;
            while (!title.empty() && title.front() == '#')
                title.remove_prefix(1);
            richText("<b>" + markdownInline(base::trim(title)) + "</b>", {.width = width});
            continue;
        }
        const bool bullet = line.starts_with("- ") || line.starts_with("* ") || line.starts_with("+ ");
        // reST field lists and indented lines keep their own line.
        const bool ownLine = bullet || line.starts_with(':') || (raw.size() > line.size() && raw.starts_with("    "));
        if (bullet || ownLine)
        {
            flush();
            if (paragraph.empty())
                gap();
            richText((bullet ? "• " : "") + markdownInline(bullet ? line.substr(2) : line), {.width = width});
            continue;
        }
        if (paragraph.empty())
            gap();
        else
            paragraph += ' ';
        paragraph += line;
    }
    flush();
}

} // namespace b2op::ui
