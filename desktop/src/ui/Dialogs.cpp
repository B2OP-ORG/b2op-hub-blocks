#include "ui/Dialogs.h"

#include "base/Strings.h"
#include "i18n/Translations.h"
#include "ui/Look.h"
#include "ui/RichText.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <utility>

namespace b2op::ui
{

using i18n::tr;

namespace
{

constexpr const char* kOk = "ok";
constexpr const char* kCancel = "\1cancel"; // no value of a list

} // namespace

void Dialogs::push(Dialog dialog)
{
    dialog.number = m_nextNumber++;
    m_new.push_back(std::make_unique<Dialog>(std::move(dialog)));
}

void Dialogs::message(std::string title, std::string body, std::function<void()> closed)
{
    push({.title = std::move(title),
          .body = std::move(body),
          .buttons = {{kOk, tr("common.ok"), ButtonKind::Primary}},
          .cancelValue = kOk,
          .answer = [closed = std::move(closed)](const std::string&, const std::string&) {
              if (closed)
                  closed();
          }});
}

void Dialogs::confirm(Confirm spec, std::function<void(bool)> answer)
{
    push({.title = std::move(spec.title),
          .body = std::move(spec.body),
          .buttons = {{kCancel, tr("common.cancel")},
                      {kOk, spec.confirm.empty() ? tr("common.ok") : spec.confirm,
                       spec.danger ? ButtonKind::Danger : ButtonKind::Primary}},
          .cancelValue = kCancel,
          .answer = [answer = std::move(answer)](const std::string& value, const std::string&) {
              answer(value == kOk);
          }});
}

void Dialogs::prompt(Prompt spec, std::function<void(std::optional<std::string>)> answer)
{
    const std::string confirm = spec.confirm.empty() ? tr("common.ok") : spec.confirm;
    push({.title = spec.title,
          .body = spec.body,
          .buttons = {{kCancel, tr("common.cancel")}, {kOk, confirm, ButtonKind::Primary}},
          .cancelValue = kCancel,
          .answer =
              [answer = std::move(answer)](const std::string& value, const std::string& text) {
                  answer(value == kOk ? std::optional(text) : std::nullopt);
              },
          .prompt = std::move(spec)});
}

void Dialogs::list(std::string title, std::string body, std::vector<ListItem> items,
                   std::function<void(std::optional<std::string>)> answer)
{
    push({.title = std::move(title),
          .body = std::move(body),
          .buttons = {{kCancel, tr("common.cancel")}},
          .cancelValue = kCancel,
          .answer =
              [answer = std::move(answer)](const std::string& value, const std::string&) {
                  answer(value == kCancel ? std::nullopt : std::optional(value));
              },
          .items = std::move(items)});
}

void Dialogs::choose(std::string title, std::string body, std::vector<Choice> buttons, std::string cancelValue,
                     std::function<void(std::string)> answer)
{
    push({.title = std::move(title),
          .body = std::move(body),
          .buttons = std::move(buttons),
          .cancelValue = std::move(cancelValue),
          .answer = [answer = std::move(answer)](const std::string& value, const std::string&) { answer(value); }});
}

void Dialogs::custom(std::string title, float width, std::function<bool()> content, std::function<void()> closed)
{
    push({.title = std::move(title),
          .cancelValue = kCancel,
          .answer =
              [closed = std::move(closed)](const std::string&, const std::string&) {
                  if (closed)
                      closed();
              },
          .custom = std::move(content),
          .width = width});
}

void Dialogs::draw()
{
    for (std::unique_ptr<Dialog>& dialog : m_new)
        m_stack.push_back(std::move(dialog));
    m_new.clear();
    if (!m_stack.empty())
        drawLevel(0);
}

void Dialogs::drawLevel(std::size_t level)
{
    Dialog& dialog = *m_stack[level];
    const std::string id = visibleLabel(dialog.title).data() + std::string("###dialog") + std::to_string(dialog.number);
    if (!dialog.opened)
    {
        ImGui::OpenPopup(id.c_str());
        dialog.opened = true;
    }
    const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
    const float width = std::min(px(dialog.width), screen.x - px(40));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetWorkCenter(), ImGuiCond_Always, {0.5f, 0.5f});
    ImGui::SetNextWindowSizeConstraints({width, 0}, {width, screen.y - px(40)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(20), px(18)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(12));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, palette().surface);
    const bool open = ImGui::BeginPopupModal(id.c_str(), nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    const bool top = level + 1 == m_stack.size();
    std::optional<std::string> value;
    if (open)
    {
        value = drawContent(dialog, top);
        if (!top)
            drawLevel(level + 1);
        if (value)
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    else
    {
        // ImGui closed it because a window took the focus (an editor that just opened): a
        // question is answered only by the user.
        dialog.opened = false;
        return;
    }
    if (!value)
        return;

    // Taken off first: the answer may open the next dialog.
    const std::unique_ptr<Dialog> finished = std::move(m_stack[level]);
    m_stack.erase(m_stack.begin() + static_cast<std::ptrdiff_t>(level));
    if (finished->answer)
        finished->answer(*value, finished->prompt ? std::string(base::trim(finished->prompt->text)) : std::string());
}

std::optional<std::string> Dialogs::drawContent(Dialog& dialog, bool top)
{
    const bool appearing = ImGui::IsWindowAppearing();
    // A search field takes the first Escape for itself, to clear its text.
    const ImGuiInputTextState& input = ImGui::GetCurrentContext()->InputTextState;
    const bool clears = input.ID != 0 && input.ID == ImGui::GetActiveID() && input.TextLen > 0 &&
                        (input.Flags & ImGuiInputTextFlags_EscapeClearsAll);
    const bool escape = top && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !appearing && !clears && !dialog.hadPopup;
    ImGui::PushFont(fonts().bold, kTitleSize);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(dialog.title.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopFont();
    ImGui::Dummy({0, px(2)});

    if (dialog.custom)
    {
        const bool goOn = dialog.custom();
        const ImGuiContext& context = *ImGui::GetCurrentContext();
        dialog.hadPopup = context.OpenPopupStack.Size > context.BeginPopupStack.Size;
        return goOn && !escape ? std::nullopt : std::optional(dialog.cancelValue);
    }

    std::optional<std::string> value;
    if (!dialog.body.empty())
    {
        richText(dialog.body);
        ImGui::Dummy({0, px(4)});
    }
    if (!dialog.items.empty())
    {
        const float rowHeight = px(46);
        const float height = std::min(static_cast<float>(dialog.items.size()) * rowHeight, px(320));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
        ImGui::BeginChild("items", {0, height}, ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
        for (const ListItem& item : dialog.items)
        {
            RowLook look;
            look.detail = item.detail;
            look.selected = item.current;
            if (listRow(item.value.c_str(), item.label, look).clicked)
                value = item.value;
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::Dummy({0, px(4)});
    }

    std::string error;
    bool entered = false;
    if (dialog.prompt)
    {
        Prompt& prompt = *dialog.prompt;
        if (prompt.validate)
            error = prompt.validate(std::string(base::trim(prompt.text)));
        ImGui::PushStyleColor(ImGuiCol_Border, error.empty() ? palette().border : palette().danger);
        ImGui::SetNextItemWidth(-1);
        if (appearing)
            ImGui::SetKeyboardFocusHere();
        entered =
            ImGui::InputTextWithHint("##text", prompt.hint.c_str(), &prompt.text, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopStyleColor();
        if (ImGui::IsItemActivated())
        {
            if (ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetItemID()))
            {
                const std::size_t dot = prompt.selectStem ? prompt.text.rfind('.') : std::string::npos;
                state->SetSelection(0,
                                    static_cast<int>(dot == std::string::npos || dot == 0 ? prompt.text.size() : dot));
            }
        }
        fieldError(error);
        ImGui::Dummy({0, px(4)});
    }

    const Choice* focused = nullptr;
    float width = 0;
    for (const Choice& choice : dialog.buttons)
        width += buttonWidth(choice.label) + (width > 0 ? ImGui::GetStyle().ItemSpacing.x : 0);
    const float start = ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - width);
    float x = start;
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    for (const Choice& choice : dialog.buttons)
    {
        const float own = buttonWidth(choice.label);
        // Long labels may need a second line.
        if (x > start && x + own <= right + 1)
            ImGui::SameLine(x);
        else
            x = std::max(ImGui::GetStyle().WindowPadding.x, std::min(x, right - own));
        ImGui::SetCursorPosX(x);
        const bool last = &choice == &dialog.buttons.back();
        const bool enabled = error.empty() || choice.value == dialog.cancelValue;
        ImGui::PushID(choice.value.c_str());
        if (button(choice.label, {.kind = choice.kind, .enabled = enabled}))
            value = choice.value;
        if (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible)
            focused = &choice;
        ImGui::PopID();
        if (last && appearing && !dialog.prompt)
            ImGui::SetItemDefaultFocus();
        x += own + ImGui::GetStyle().ItemSpacing.x;
    }
    // ImGui presses a button with Enter only after the user has moved there with the keyboard.
    // The usual answer should need nothing but Enter.
    const bool enter = top && !appearing && !value && dialog.items.empty() && !ImGui::IsAnyItemActive() &&
                       (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    if ((entered || enter) && error.empty())
        value = enter && focused ? focused->value : dialog.buttons.back().value;
    if (escape)
        value = dialog.cancelValue;
    return value;
}

} // namespace b2op::ui
