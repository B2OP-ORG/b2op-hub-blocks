#include "ui/CommandPalette.h"

#include "i18n/Translations.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace b2op::ui
{

namespace
{

/// Lower case without Hungarian and other common accents, so that "nagyitas" finds
/// "Nagyítás".
std::string simplified(std::string_view text)
{
    static constexpr std::array<std::pair<std::string_view, char>, 20> accents{{
        {"á", 'a'}, {"Á", 'a'}, {"ä", 'a'}, {"Ä", 'a'}, {"é", 'e'}, {"É", 'e'}, {"í", 'i'},
        {"Í", 'i'}, {"ó", 'o'}, {"Ó", 'o'}, {"ö", 'o'}, {"Ö", 'o'}, {"ő", 'o'}, {"Ő", 'o'},
        {"ú", 'u'}, {"Ú", 'u'}, {"ü", 'u'}, {"Ü", 'u'}, {"ű", 'u'}, {"Ű", 'u'},
    }};
    std::string result;
    while (!text.empty())
    {
        const auto accent = std::ranges::find_if(accents, [&](const auto& a) { return text.starts_with(a.first); });
        if (accent != accents.end())
        {
            result += accent->second;
            text.remove_prefix(accent->first.size());
            continue;
        }
        const char c = text.front();
        result += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        text.remove_prefix(1);
    }
    return result;
}

} // namespace

int matchScore(std::string_view query, std::string_view title)
{
    const std::string wanted = simplified(query);
    const std::string text = simplified(title);
    int score = 1;
    std::size_t at = 0;
    bool previousMatched = false;
    for (const char c : wanted)
    {
        if (c == ' ')
        {
            previousMatched = false;
            continue;
        }
        const std::size_t found = text.find(c, at);
        if (found == std::string::npos)
            return 0;
        const bool startsWord = found == 0 || text[found - 1] == ' ';
        score += startsWord ? 8 : previousMatched && found == at ? 5 : 1;
        previousMatched = true;
        at = found + 1;
    }
    return score;
}

bool containsText(std::string_view text, std::string_view part)
{
    return simplified(text).find(simplified(part)) != std::string::npos;
}

void CommandPalette::open()
{
    m_open = m_opening = true;
    m_query.clear();
    m_selected = 0;
}

void CommandPalette::draw()
{
    if (!m_open)
        return;
    constexpr const char* name = "###palette";
    if (m_opening)
        ImGui::OpenPopup(name);
    const ImGuiViewport& screen = *ImGui::GetMainViewport();
    const float width = std::min(px(520), screen.WorkSize.x - px(40));
    ImGui::SetNextWindowPos({screen.GetWorkCenter().x, screen.WorkPos.y + px(40)}, ImGuiCond_Always, {0.5f, 0});
    ImGui::SetNextWindowSize({width, 0});
    if (!ImGui::BeginPopup(name, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
    {
        m_open = false;
        return;
    }

    if (searchField("query", m_query, i18n::tr("desktop.palette.placeholder"), m_opening))
        m_selected = 0;
    m_opening = false;

    struct Match
    {
        const Command* command;
        std::string title;
        int score;
    };
    std::vector<Match> matches;
    for (const Command& command : m_commands.all())
    {
        if (command.hidden || !command.isEnabled())
            continue;
        std::string title = command.title();
        if (const int score = matchScore(m_query, title))
            matches.push_back({&command, std::move(title), score});
    }
    std::ranges::stable_sort(matches, std::greater{}, &Match::score);

    const int count = static_cast<int>(matches.size());
    const bool moved = ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    if (count > 0)
    {
        m_selected += ImGui::IsKeyPressed(ImGuiKey_DownArrow) - ImGui::IsKeyPressed(ImGuiKey_UpArrow);
        m_selected = (m_selected + count) % count;
    }
    const Command* chosen = nullptr;
    if (count > 0 && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
        chosen = matches[static_cast<std::size_t>(m_selected)].command;

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
    const float rowHeight = ImGui::GetTextLineHeight() + px(6);
    ImGui::BeginChild("matches", {0, std::min(static_cast<float>(std::max(count, 1)) * rowHeight, px(340))},
                      ImGuiChildFlags_None, ImGuiWindowFlags_NoNav);
    if (count == 0)
        ImGui::TextDisabled("%s", i18n::tr("desktop.palette.noMatch").c_str());
    for (int i = 0; i < count; ++i)
    {
        const Match& match = matches[static_cast<std::size_t>(i)];
        RowLook look;
        look.icon = match.command->icon ? match.command->icon : " ";
        look.hint = toString(m_commands.shortcut(*match.command));
        look.selected = i == m_selected;
        if (listRow(match.command->id.c_str(), match.title, look).clicked)
            chosen = match.command;
        if (look.selected && moved)
            ImGui::SetScrollHereY();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (chosen)
    {
        ImGui::CloseCurrentPopup();
        m_open = false;
    }
    ImGui::EndPopup();
    if (chosen)
        chosen->run();
}

} // namespace b2op::ui
