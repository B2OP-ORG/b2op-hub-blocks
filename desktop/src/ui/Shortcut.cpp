#include "ui/Shortcut.h"

#include "base/Strings.h"

#include <array>
#include <utility>

namespace b2op::ui
{

namespace
{

struct KeyName
{
    ImGuiKey key;
    std::string_view name;
};

/// Where ImGui's names are longer than what is printed on the key.
constexpr std::array<KeyName, 17> kNames{{
    {ImGuiKey_Equal, "="},
    {ImGuiKey_Minus, "-"},
    {ImGuiKey_Comma, ","},
    {ImGuiKey_Period, "."},
    {ImGuiKey_Slash, "/"},
    {ImGuiKey_Semicolon, ";"},
    {ImGuiKey_Apostrophe, "'"},
    {ImGuiKey_LeftBracket, "["},
    {ImGuiKey_RightBracket, "]"},
    {ImGuiKey_Backslash, "\\"},
    {ImGuiKey_GraveAccent, "`"},
    {ImGuiKey_LeftArrow, "Left"},
    {ImGuiKey_RightArrow, "Right"},
    {ImGuiKey_UpArrow, "Up"},
    {ImGuiKey_DownArrow, "Down"},
    {ImGuiKey_KeypadAdd, "Num+"},
    {ImGuiKey_KeypadSubtract, "Num-"},
}};

constexpr std::array<std::pair<ImGuiKey, std::string_view>, 4> kModifiers{{
    {ImGuiMod_Ctrl, "Ctrl"},
    {ImGuiMod_Alt, "Alt"},
    {ImGuiMod_Shift, "Shift"},
    {ImGuiMod_Super, "Super"},
}};

std::string_view keyName(ImGuiKey key)
{
    for (const KeyName& entry : kNames)
    {
        if (entry.key == key)
            return entry.name;
    }
    return ImGui::GetKeyName(key);
}

bool isModifierKey(ImGuiKey key)
{
    return key >= ImGuiKey_LeftCtrl && key <= ImGuiKey_RightSuper;
}

/// Keys of a keyboard; the mouse and gamepads follow them in ImGui's list.
constexpr int kFirstKey = ImGuiKey_NamedKey_BEGIN;
constexpr int kLastKey = ImGuiKey_Oem102;

} // namespace

std::string toString(Shortcut shortcut)
{
    const auto key = static_cast<ImGuiKey>(shortcut & ~ImGuiMod_Mask_);
    if (key == ImGuiKey_None)
        return {};
    std::string text;
    for (const auto& [modifier, name] : kModifiers)
    {
        if (shortcut & modifier)
            text.append(name) += '+';
    }
    return text.append(keyName(key));
}

std::optional<Shortcut> parseShortcut(std::string_view text)
{
    text = base::trim(text);
    if (text.empty())
        return 0;
    Shortcut result = 0;
    while (true)
    {
        bool found = false;
        for (const auto& [modifier, name] : kModifiers)
        {
            if (text.size() > name.size() + 1 && text.starts_with(name) && text[name.size()] == '+')
            {
                result |= modifier;
                text.remove_prefix(name.size() + 1);
                found = true;
            }
        }
        if (!found)
            break;
    }
    for (int key = kFirstKey; key <= kLastKey; ++key)
    {
        if (!isModifierKey(static_cast<ImGuiKey>(key)) && keyName(static_cast<ImGuiKey>(key)) == text)
            return result | key;
    }
    return std::nullopt;
}

bool isUsableShortcut(Shortcut shortcut)
{
    if (shortcut & (ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiMod_Super))
        return true;
    const int key = shortcut & ~ImGuiMod_Mask_;
    return key >= ImGuiKey_F1 && key <= ImGuiKey_F24;
}

std::optional<Shortcut> pressedShortcut()
{
    for (int key = kFirstKey; key <= kLastKey; ++key)
    {
        const auto named = static_cast<ImGuiKey>(key);
        if (!isModifierKey(named) && ImGui::IsKeyPressed(named, false))
            return (ImGui::GetIO().KeyMods & ImGuiMod_Mask_) | key;
    }
    return std::nullopt;
}

} // namespace b2op::ui
