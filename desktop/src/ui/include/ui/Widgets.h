#pragma once

#include <imgui.h>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct ImGuiTabBar;

// The building blocks of all panels, dialogs and editors, with the look of the web app's
// src/ui/components/. Texts are passed translated. Labels may end with "##id" as usual in
// ImGui.
namespace b2op::ui
{

// ── Buttons ──────────────────────────────────────────────────────────────────────────────

enum class ButtonKind
{
    Default,
    Primary,
    Danger,
    /// Secondary actions: muted text.
    Muted,
};

struct ButtonLook
{
    ButtonKind kind = ButtonKind::Default;
    const char* icon = nullptr;
    bool small = false;
    bool enabled = true;
    const char* tooltip = nullptr;
};

bool button(const std::string& label, const ButtonLook& look = {});
/// Width that button() needs, to align a row to the right.
float buttonWidth(const std::string& label, const ButtonLook& look = {});

struct IconButtonLook
{
    bool enabled = true;
    /// Pressed in: something is switched on.
    bool active = false;
    /// 0 for the palette's muted colour.
    ImU32 colour = 0;
};

/// Button with an icon only. The tooltip doubles as its name.
bool iconButton(const char* id, const char* icon, const std::string& tooltip, const IconButtonLook& look = {});
float iconButtonWidth();

/// Text for the last widget, after a short time. Shown for disabled ones too.
void tooltip(const std::string& text);

/// Inside a tab bar whose tabs scroll (with ImGuiDockNodeFlags_TabBarScrollNoButtons_): a thin
/// scrollbar along its bottom edge while the tabs do not fit, and the mouse wheel over the tabs.
void drawTabScrollbar(ImGuiTabBar& bar);

// ── Toolbar ──────────────────────────────────────────────────────────────────────────────

/// A bar across the panel; what follows until endToolbar() is placed in one line.
void beginToolbar(const char* id);
void endToolbar();
/// Between two widgets of a toolbar.
void toolbarSeparator();
/// The rest of the toolbar, `width` wide, goes to the right edge.
void toolbarRight(float width);

// ── Fields ───────────────────────────────────────────────────────────────────────────────

// Fields show a label above the control and return true when the value has changed. Texts and
// numbers change when the field loses the focus or with Enter, and Escape takes the old value
// back. The width is that of ImGui::SetNextItemWidth(), or everything available.

struct TextFieldLook
{
    const char* hint = nullptr;
    /// Returns what is wrong with a text, or an empty text. A wrong text is never taken over.
    std::function<std::string(const std::string&)> validate;
    /// Takes over every keystroke, e.g. for a search.
    bool live = false;
    bool focus = false;
};

bool textField(const char* label, std::string& value, const TextFieldLook& look = {});
bool textAreaField(const char* label, std::string& value, int rows = 3);

struct NumberFieldLook
{
    double min = -1e9;
    double max = 1e9;
    double step = 1;
    /// Shown behind the number: "px".
    const char* unit = nullptr;
};

/// Clamped to the range. Whole numbers when the step is one. Arrow keys change it by a step.
bool numberField(const char* label, double& value, const NumberFieldLook& look = {});

struct Option
{
    std::string_view value;
    std::string label;
};

/// Drop-down list. `value` is one of the options' values.
bool selectField(const char* label, std::string& value, std::span<const Option> options);
bool checkField(const char* label, bool& value);
/// On/off switch without a label.
bool toggle(const char* id, bool& value);
/// Colour with a picker. Unless it is `required`, it may be missing: the theme's default.
bool colourField(const char* label, std::optional<ImU32>& value, bool required = false);

/// Label above a control, and the red line below it.
void fieldLabel(const char* label);
void fieldError(const std::string& error);

/// Field for a search, with a magnifying glass and a button to clear it.
bool searchField(const char* id, std::string& query, const std::string& hint, bool focus = false);

// ── Lists ────────────────────────────────────────────────────────────────────────────────

struct RowAction
{
    const char* icon;
    std::string tooltip;
    bool enabled = true;
};

struct RowLook
{
    const char* icon = nullptr;
    ImU32 iconColour = 0;
    /// Muted second line.
    std::string detail;
    /// Muted text at the right edge.
    std::string hint;
    bool selected = false;
    int depth = 0;
    /// Buttons at the right edge, visible while the mouse is over the row.
    std::span<const RowAction> actions;
    /// Shows them all the time.
    bool keepActions = false;
    /// Muted label, for something that is not there at the moment.
    bool dim = false;
};

struct RowEvents
{
    bool clicked = false;
    bool doubleClicked = false;
    /// Right click or the menu key: open a context menu now.
    bool menu = false;
    /// Delete, with Shift for good (removedForGood).
    bool removed = false;
    bool removedForGood = false;
    /// Index of the pressed action, or -1.
    int action = -1;
};

RowEvents listRow(const char* id, const std::string& label, const RowLook& look = {});

/// Tree of files or other things. The caller keeps the data and gives the visible rows, so it
/// decides what is open and how things are sorted.
class TreeView
{
  public:
    /// A piece of a label with a look of its own.
    struct Part
    {
        enum class Look
        {
            Plain,
            Dim,
            /// A search result.
            Match,
            /// Text that a replacement takes away: struck through.
            Removed,
            /// Text that a replacement puts in.
            Added,
        };
        std::string text;
        Look look = Look::Plain;
    };
    /// A button at the right of the row, shown while the mouse is on it or it is selected.
    struct Action
    {
        std::string id;
        const char* icon = nullptr;
        std::string tooltip;
    };
    struct Row
    {
        std::string id;
        std::string label;
        const char* icon = nullptr;
        int depth = 0;
        /// Can contain others: gets an arrow and accepts drops.
        bool folder = false;
        bool open = false;
        bool draggable = true;
        /// F2 shows a field for a new name.
        bool renamable = true;
        std::string hint;
        /// 0 for the palette's muted colour.
        ImU32 iconColour = 0;
        /// A dot at the right edge, e.g. for something not uploaded yet; 0 for none.
        ImU32 mark = 0;
        /// Shown when the mouse rests on the row.
        std::string tooltip;
        /// Drawn instead of the label when there are any.
        std::vector<Part> parts;
        std::vector<Action> actions;
    };
    struct Events
    {
        /// Each the id of a row, or empty.
        std::string selected;
        std::string activated; ///< double click or Enter
        std::string toggled;   ///< open or close this folder
        bool onArrow = false;  ///< the click was on the folder's arrow
        std::string menu;      ///< open a context menu
        std::string removed;   ///< Delete, with Shift for good (removedForGood)
        bool removedForGood = false;
        std::string renamed;   ///< to newName
        std::string newName;
        std::string dropped; ///< moved onto dropTarget
        std::string dropTarget;
        std::string action; ///< the id of the Action, on the row actionRow
        std::string actionRow;
    };

    /// `payload` names what can be dropped, so that trees of different things do not mix.
    Events draw(const char* payload, std::span<const Row> rows);

    const std::string& selection() const { return m_selection; }
    void select(std::string id) { m_selection = std::move(id); }
    /// Shows a field in place of the name, with the part before the extension selected.
    void startRename(const std::string& id, const std::string& name);

  private:
    void drawRename(Events& events, float width);

    std::string m_selection;
    std::string m_renaming;
    std::string m_draft;
    bool m_focusRename = false;
};

// ── Layout ───────────────────────────────────────────────────────────────────────────────

/// Handle between two areas. `size` is that of the area before it (or behind, if `fromEnd`),
/// in unscaled pixels. Place it between the two.
bool splitter(const char* id, float& size, float min, float max, bool vertical = true, bool fromEnd = false);

// ── Texts and signs ──────────────────────────────────────────────────────────────────────

/// Small muted capitals above a group.
void sectionTitle(const std::string& title);
/// Smaller muted text with inline tags, wrapped.
void helpText(const std::string& text);
/// Muted text in an area that has nothing to show yet.
/// With `action` there is a button below it. True when that was pressed.
bool emptyNote(const std::string& text, const char* icon = nullptr, const std::string& action = {});
/// Red box.
void warningBox(const std::string& text);

enum class BadgeKind
{
    Neutral,
    Accent,
    Good,
    Bad,
};
void badge(const std::string& text, BadgeKind kind = BadgeKind::Neutral);
/// Turning circle in the size of a letter. Draws frames while it is visible.
void spinner();
/// Bar with the share that is done, or a moving one if that is not known.
void progressBar(std::optional<float> fraction, float width);

// ── Building blocks for other widgets ────────────────────────────────────────────────────

/// The part of a label before "##".
std::string_view visibleLabel(std::string_view label);
/// Text shortened with "…" to fit the width.
std::string fitText(std::string_view text, float width);

} // namespace b2op::ui
