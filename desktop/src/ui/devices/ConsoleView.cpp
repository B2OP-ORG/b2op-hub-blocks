#include "ConsoleView.h"

#include "ui/Look.h"

#include <fmt/format.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <optional>
#include <regex>

namespace b2op::ui
{

using device::ConsoleKind;
using device::ConsoleLine;
using device::ConsoleStyle;

namespace
{

/// The colours of terminals, as in the web app (src/ui/console/ansi.tsx). Programs choose them
/// by number and count on them, so they do not belong to the palette.
constexpr ImU32 kTerminalColours[16] = {
    IM_COL32(0, 0, 0, 255),       IM_COL32(205, 49, 49, 255),   IM_COL32(13, 188, 121, 255),
    IM_COL32(229, 229, 16, 255),  IM_COL32(36, 114, 200, 255),  IM_COL32(188, 63, 188, 255),
    IM_COL32(17, 168, 205, 255),  IM_COL32(229, 229, 229, 255), IM_COL32(102, 102, 102, 255),
    IM_COL32(241, 76, 76, 255),   IM_COL32(35, 209, 139, 255),  IM_COL32(245, 245, 67, 255),
    IM_COL32(59, 142, 234, 255),  IM_COL32(214, 112, 214, 255), IM_COL32(41, 184, 219, 255),
    IM_COL32(255, 255, 255, 255),
};

ImU32 styleColour(std::uint32_t colour, ImU32 normal)
{
    if (colour == 0)
        return normal;
    if ((colour & ConsoleStyle::kRgb) == ConsoleStyle::kRgb)
        return IM_COL32(colour >> 16 & 0xFF, colour >> 8 & 0xFF, colour & 0xFF, 255);
    const ImU32 plain = kTerminalColours[colour - 1];
    // Yellow and white cannot be read on white, nor black on black.
    return mix(plain, palette().text, isDark() ? (colour == 1 ? 0.5f : 0.0f) : 0.3f);
}

bool isContinuation(char c)
{
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

int countColumns(std::string_view text)
{
    return static_cast<int>(std::ranges::count_if(text, [](char c) { return !isContinuation(c); }));
}

/// Position of a character in bytes.
std::size_t byteAt(std::string_view text, int column)
{
    std::size_t at = 0;
    while (at < text.size() && column > 0)
    {
        ++at;
        while (at < text.size() && isContinuation(text[at]))
            ++at;
        --column;
    }
    return at;
}

std::string formatTime(std::chrono::system_clock::time_point time)
{
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count() % 1000;
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    return fmt::format("{:02}:{:02}:{:02}.{:03} ", local.tm_hour, local.tm_min, local.tm_sec, milliseconds);
}

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
}

} // namespace

// ── Layout ───────────────────────────────────────────────────────────────────────────────

std::string ConsoleView::prefix(const ConsoleLine& line) const
{
    std::string text;
    if (m_options.times)
        text += formatTime(line.time);
    if (m_options.name && !line.device.empty())
        text += "[" + m_options.name(line.device) + "] ";
    return text;
}

void ConsoleView::layout(const Options& options, int columns)
{
    const std::string key = fmt::format("{}/{}/{}/{}", options.device, options.times, options.name != nullptr, columns);
    m_options = options;
    if (key == m_optionsKey && m_revision == m_log.revision())
        return;
    m_optionsKey = key;
    m_revision = m_log.revision();
    m_columns = columns;
    m_items.clear();
    m_rows = 0;
    const std::deque<ConsoleLine>& lines = m_log.lines();
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const ConsoleLine& line = lines[i];
        if (!options.device.empty() && !line.device.empty() && line.device != options.device)
            continue;
        Item item{.line = i,
                  .number = line.number,
                  .columns = countColumns(line.text),
                  .prefix = options.times || options.name ? countColumns(prefix(line)) : 0,
                  .row = m_rows};
        m_items.push_back(item);
        m_rows += std::max(1, (item.prefix + item.columns + columns - 1) / columns);
    }
    search();
}

// ── Search ───────────────────────────────────────────────────────────────────────────────

void ConsoleView::setQuery(const std::string& query)
{
    if (query == m_query)
        return;
    m_query = query;
    m_matches.clear();
    search();
    m_current = m_matches.empty() ? 0 : m_matches.size() - 1; // the newest one first
    m_showMatch = !m_matches.empty();
}

void ConsoleView::search()
{
    const std::optional<Match> current =
        m_current < m_matches.size() ? std::optional(m_matches[m_current]) : std::nullopt;
    m_matches.clear();
    if (m_query.empty())
        return;
    const auto same = [](char a, char b) { return lower(a) == lower(b); };
    const int length = countColumns(m_query);
    for (const Item& item : m_items)
    {
        const std::string& text = m_log.lines()[item.line].text;
        for (auto from = text.begin(); from != text.end();)
        {
            const auto at = std::search(from, text.end(), m_query.begin(), m_query.end(), same);
            if (at == text.end())
                break;
            m_matches.push_back(
                {item.number,
                 countColumns(std::string_view(text).substr(0, static_cast<std::size_t>(at - text.begin()))), length});
            from = at + static_cast<std::ptrdiff_t>(m_query.size());
        }
    }
    // Stays where it was when new lines come.
    const auto again = current ? std::ranges::find(m_matches, *current) : m_matches.end();
    m_current = again == m_matches.end() ? std::min(m_current, m_matches.empty() ? 0 : m_matches.size() - 1)
                                         : static_cast<std::size_t>(again - m_matches.begin());
}

void ConsoleView::showMatch(int direction)
{
    if (m_matches.empty())
        return;
    const auto count = static_cast<std::ptrdiff_t>(m_matches.size());
    m_current = static_cast<std::size_t>((static_cast<std::ptrdiff_t>(m_current) + direction + count) % count);
    m_showMatch = true;
}

// ── Text ─────────────────────────────────────────────────────────────────────────────────

std::pair<ConsoleView::Place, ConsoleView::Place> ConsoleView::selected() const
{
    return std::minmax(m_anchor, m_caret);
}

std::string ConsoleView::selection() const
{
    const auto [from, to] = selected();
    if (from == to)
        return {};
    std::string text;
    for (const Item& item : m_items)
    {
        if (item.number < from.line || item.number > to.line)
            continue;
        const std::string& line = m_log.lines()[item.line].text;
        const std::size_t begin = item.number == from.line ? byteAt(line, from.column) : 0;
        const std::size_t end = item.number == to.line ? byteAt(line, to.column) : line.size();
        if (item.number != from.line && !text.empty())
            text += '\n';
        text += line.substr(begin, end - std::min(begin, end));
    }
    return text;
}

std::string ConsoleView::text() const
{
    std::string text;
    for (const Item& item : m_items)
    {
        const ConsoleLine& line = m_log.lines()[item.line];
        text.append(prefix(line)).append(line.text) += '\n';
    }
    return text;
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────

bool ConsoleView::draw(const Options& options)
{
    ImGui::PushFont(fonts().code, kSmallTextSize);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, palette().inputBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(8), px(4)});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0);
    ImGui::BeginChild("log", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_AlwaysVerticalScrollbar);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    const float advance = ImGui::CalcTextSize("M").x;
    const float height = std::ceil(ImGui::GetFontSize() * 1.25f);
    const float width = ImGui::GetContentRegionAvail().x;
    layout(options, std::max(10, static_cast<int>(width / advance)));

    // The user has moved away from the end, or back to it.
    const float scroll = ImGui::GetScrollY();
    if (scroll < m_lastScroll - height)
        m_follow = false;
    else if (scroll >= ImGui::GetScrollMaxY() - 1 && ImGui::GetScrollMaxY() > 0)
        m_follow = true;
    m_lastScroll = scroll;

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size(width, std::max(static_cast<float>(m_rows) * height, ImGui::GetContentRegionAvail().y));
    ImGui::InvisibleButton("text", size);
    const float view = ImGui::GetWindowHeight();
    if (m_showMatch && m_current < m_matches.size())
    {
        const Match& match = m_matches[m_current];
        const auto item = std::ranges::find(m_items, match.line, &Item::number);
        if (item != m_items.end())
        {
            const int row = item->row + (item->prefix + match.column) / m_columns;
            ImGui::SetScrollY(std::max(0.0f, static_cast<float>(row) * height - view * 0.4f));
            m_follow = false;
            m_lastScroll = 0; // whatever it was, this is no move of the user
        }
        m_showMatch = false;
    }
    else if (m_follow)
    {
        const float end = std::max(0.0f, static_cast<float>(m_rows) * height + px(8) - view);
        ImGui::SetScrollY(end);
        m_lastScroll = end;
    }

    bool clicked = false;
    handleMouse(origin, advance, height, clicked);

    const ImRect clip = ImGui::GetCurrentWindow()->InnerClipRect;
    const int first = std::max(0, static_cast<int>((clip.Min.y - origin.y) / height));
    const int last = std::min(m_rows - 1, static_cast<int>((clip.Max.y - origin.y) / height));
    auto item = std::ranges::upper_bound(m_items, first, {}, &Item::row);
    if (item != m_items.begin())
        --item;
    for (int row = first; row <= last && item != m_items.end(); ++row)
    {
        while (std::next(item) != m_items.end() && std::next(item)->row <= row)
            ++item;
        drawRow(*item, row - item->row, {origin.x, origin.y + static_cast<float>(row) * height}, advance, height);
    }
    ImGui::EndChild();
    ImGui::PopFont();
    return clicked;
}

void ConsoleView::drawRow(const Item& item, int row, ImVec2 at, float advance, float height)
{
    const Palette& p = palette();
    const ConsoleLine& line = m_log.lines()[item.line];
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const float textY = at.y + std::floor((height - ImGui::GetFontSize()) / 2);

    // Columns of this row, counted from the beginning of the line's text. Negative ones belong
    // to what is shown before it.
    const int from = row * m_columns - item.prefix;
    const int to = std::min(from + m_columns, item.columns);
    const auto x = [&](int column) { return at.x + static_cast<float>(column - from) * advance; };
    const auto mark = [&](int begin, int end, ImU32 colour) {
        begin = std::max(begin, std::max(from, 0));
        end = std::min(end, from + m_columns);
        if (begin < end)
            draw.AddRectFilled({x(begin), at.y}, {x(end), at.y + height}, colour);
    };

    if (from < 0)
    {
        const std::string before = prefix(line);
        const std::size_t begin = byteAt(before, from + item.prefix);
        const std::size_t end = byteAt(before, from + item.prefix + m_columns);
        draw.AddText({at.x, textY}, p.dimText, before.data() + begin, before.data() + end);
    }

    // A traceback's place, underlined: a click opens it.
    if (m_options.openSource)
        if (const std::optional<SourceLink> link = sourceLink(line.text))
        {
            const int begin = std::max(link->begin, std::max(from, 0));
            const int end = std::min(link->end, to);
            if (begin < end)
                draw.AddLine({x(begin), at.y + height - px(2)}, {x(end), at.y + height - px(2)}, withAlpha(p.accent, 0.8f), px(1));
        }

    const auto [selectedFrom, selectedTo] = selected();
    if (selectedFrom != selectedTo && item.number >= selectedFrom.line && item.number <= selectedTo.line)
        mark(item.number == selectedFrom.line ? selectedFrom.column : 0,
             item.number == selectedTo.line ? selectedTo.column : item.columns + 1, withAlpha(p.accent, 0.35f));
    const auto match = std::ranges::lower_bound(m_matches, item.number, {}, &Match::line);
    for (auto m = match; m != m_matches.end() && m->line == item.number; ++m)
        mark(m->column, m->column + m->length,
             withAlpha(p.warnText, static_cast<std::size_t>(m - m_matches.begin()) == m_current ? 0.5f : 0.22f));

    ImU32 normal = p.text;
    if (line.kind == ConsoleKind::Error)
        normal = p.danger;
    else if (line.kind == ConsoleKind::Info)
        normal = mix(p.accent, p.text, isDark() ? 0.45f : 0);
    else if (line.kind == ConsoleKind::Input)
        normal = p.dimText;

    const std::string_view text = line.text;
    std::size_t byte = byteAt(text, std::max(from, 0));
    int column = std::max(from, 0);
    std::size_t span = 0;
    while (column < to)
    {
        while (span < line.spans.size() && line.spans[span].begin <= byte)
            ++span;
        const ConsoleStyle style = span == 0 ? ConsoleStyle{} : line.spans[span - 1].style;
        const std::size_t limit = span < line.spans.size() ? line.spans[span].begin : text.size();
        // Letters of other alphabets may have another width, so each of them is placed alone.
        std::size_t end = byte;
        int count = 0;
        do
        {
            ++end;
            while (end < text.size() && isContinuation(text[end]))
                ++end;
            ++count;
        } while (column + count < to && end < limit && static_cast<unsigned char>(text[byte]) < 0x80 &&
                 static_cast<unsigned char>(text[end]) < 0x80);
        if (style.background)
            draw.AddRectFilled({x(column), at.y}, {x(column + count), at.y + height}, styleColour(style.background, 0));
        const ImU32 colour = styleColour(style.colour, normal);
        draw.AddText({x(column), textY}, colour, text.data() + byte, text.data() + end);
        if (style.bold) // the code font has one weight only
            draw.AddText({x(column) + px(0.6f), textY}, colour, text.data() + byte, text.data() + end);
        byte = end;
        column += count;
    }
}

// ── Mouse ────────────────────────────────────────────────────────────────────────────────

ConsoleView::Place ConsoleView::placeAt(ImVec2 position, ImVec2 origin, float advance, float height) const
{
    if (m_items.empty())
        return {};
    const int row = static_cast<int>(std::floor((position.y - origin.y) / height));
    if (row < 0)
        return {m_items.front().number, 0};
    if (row >= m_rows)
        return {m_items.back().number, m_items.back().columns};
    const auto item = std::prev(std::ranges::upper_bound(m_items, row, {}, &Item::row));
    const int column = (row - item->row) * m_columns - item->prefix +
                       std::clamp(static_cast<int>(std::lround((position.x - origin.x) / advance)), 0, m_columns);
    return {item->number, std::clamp(column, 0, item->columns)};
}

std::optional<ConsoleView::SourceLink> ConsoleView::sourceLink(std::string_view text)
{
    static const std::regex pattern(R"re(File "([^"]+)", line (\d+))re");
    std::match_results<std::string_view::const_iterator> m;
    if (!std::regex_search(text.begin(), text.end(), m, pattern))
        return std::nullopt;
    const auto offset = static_cast<std::size_t>(m.position(0));
    SourceLink link;
    link.begin = countColumns(text.substr(0, offset));
    link.end = link.begin + countColumns(text.substr(offset, static_cast<std::size_t>(m.length(0))));
    link.file = m[1].str();
    link.line = std::atoi(m[2].str().c_str());
    return link;
}

std::optional<std::pair<const device::ConsoleLine*, ConsoleView::SourceLink>> ConsoleView::linkAt(const Place& place) const
{
    if (!m_options.openSource)
        return std::nullopt;
    const auto item = std::ranges::find(m_items, place.line, &Item::number);
    if (item == m_items.end())
        return std::nullopt;
    const ConsoleLine& line = m_log.lines()[item->line];
    const std::optional<SourceLink> link = sourceLink(line.text);
    if (!link || place.column < link->begin || place.column >= link->end)
        return std::nullopt;
    return std::pair{&line, *link};
}

void ConsoleView::handleMouse(ImVec2 origin, float advance, float height, bool& clicked)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsItemHovered())
    {
        // The place of a column is its left edge: a link takes the character under the mouse.
        Place under = placeAt({io.MousePos.x - advance / 2, io.MousePos.y}, origin, advance, height);
        ImGui::SetMouseCursor(linkAt(under) ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_TextInput);
    }
    if (ImGui::IsItemActivated() && io.MouseClicked[0])
    {
        const Place place = placeAt(io.MousePos, origin, advance, height);
        if (!io.KeyShift)
            m_anchor = place;
        m_caret = place;
        m_selecting = true;
        if (io.MouseClickedCount[0] >= 2)
        {
            // A word, then the whole line.
            const auto item = std::ranges::find(m_items, place.line, &Item::number);
            if (item != m_items.end())
            {
                const std::string_view text = m_log.lines()[item->line].text;
                const auto isWord = [&](int column) {
                    const std::size_t at = byteAt(text, column);
                    const auto c = static_cast<unsigned char>(at < text.size() ? text[at] : ' ');
                    return std::isalnum(c) || c == '_' || c >= 0x80;
                };
                int begin = place.column;
                int end = place.column;
                const bool whole = io.MouseClickedCount[0] >= 3;
                while (begin > 0 && (whole || isWord(begin - 1)))
                    --begin;
                while (end < item->columns && (whole || isWord(end)))
                    ++end;
                m_anchor = {place.line, begin};
                m_caret = {place.line, end};
                m_selecting = false;
            }
        }
    }
    if (m_selecting && ImGui::IsItemActive())
    {
        m_caret = placeAt(io.MousePos, origin, advance, height);
        // Beyond the edge the text moves on.
        const ImRect view = ImGui::GetCurrentWindow()->InnerRect;
        const float beyond = io.MousePos.y < view.Min.y   ? io.MousePos.y - view.Min.y
                             : io.MousePos.y > view.Max.y ? io.MousePos.y - view.Max.y
                                                          : 0;
        if (beyond != 0)
            ImGui::SetScrollY(ImGui::GetScrollY() + beyond * 0.3f);
    }
    if (ImGui::IsItemDeactivated())
    {
        clicked = m_selecting && m_anchor == m_caret;
        m_selecting = false;
        if (clicked)
        {
            const Place under = placeAt({io.MousePos.x - advance / 2, io.MousePos.y}, origin, advance, height);
            if (const auto link = linkAt(under); link && m_options.openSource(link->first->device, link->second.file, link->second.line))
                clicked = false;
        }
    }
    if (ImGui::IsWindowFocused() && !io.WantTextInput)
    {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_A) && !m_items.empty())
        {
            m_anchor = {m_items.front().number, 0};
            m_caret = {m_items.back().number, m_items.back().columns};
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C))
        {
            if (const std::string text = selection(); !text.empty())
                ImGui::SetClipboardText(text.c_str());
        }
    }
}

} // namespace b2op::ui
