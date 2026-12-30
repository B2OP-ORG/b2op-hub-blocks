#pragma once

#include "docs/Markdown.h"
#include "python/Tokenizer.h"

#include <imgui.h>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace b2op::ui
{

/// Shows a Markdown document: wrapped to the width, with text that can be selected across
/// paragraphs, links, and code blocks that can be copied. Lines are laid out once per width;
/// only visible ones are drawn.
class DocView
{
  public:
    struct Events
    {
        /// The address of a link that was used, or empty.
        std::string link;
        /// It was asked for in a tab of its own: Ctrl or the middle button.
        bool newTab = false;
        /// Code to open as a new file.
        std::optional<std::string> openCode;
    };

    /// A new document, from the top, from an anchor or from a place position() gave.
    void show(docs::Document document, std::string_view anchor = {}, std::uint32_t position = 0);
    const docs::Document& document() const { return m_document; }
    /// Fills the rest of the window.
    Events draw();

    /// The text at the top of the view: the same place at every width.
    std::uint32_t position() const { return m_position; }
    std::string selection() const;
    void selectAll();

    // ── For tests ────────────────────────────────────────────────────────────────────────

    /// Where a text is on the screen, as drawn last: the middle of its first line.
    std::optional<ImVec2> find(std::string_view text) const;
    float contentHeight() const { return m_height; }
    /// Everything with text is inside the page or inside something that scrolls.
    bool fits() const;

  private:
    /// A piece of a line with one look.
    struct Run
    {
        docs::Range range;
        float x = 0;
        float width = 0;
        ImFont* font = nullptr;
        float size = 0;
        /// docs::Inline::Style
        std::uint8_t style = 0;
        int link = -1;
        /// Space in front of and behind the text, for the background of code.
        float before = 0;
        float after = 0;
        /// In code blocks.
        std::optional<python::Token> token;
    };
    struct Line
    {
        float y = 0;
        float height = 0;
        std::size_t firstRun = 0;
        std::size_t endRun = 0;
        /// Index of what it scrolls in, or -1.
        int region = -1;
    };
    /// Backgrounds, borders and bars. Coordinates are those of the page.
    struct Box
    {
        enum class Kind
        {
            Code,
            Card,
            Quote,
            Rule,
            Header,
            Cell,
        };
        Kind kind;
        ImVec2 min;
        ImVec2 max;
        int region = -1;
    };
    /// Code or a table wider than the page: scrolls sideways.
    struct Region
    {
        ImVec2 min;
        ImVec2 max;
        float content = 0;
        float scroll = 0;
    };
    struct CodeBlock
    {
        docs::Range range;
        ImVec2 min;
        ImVec2 max;
    };
    class Layouter;

    void layOut(float width);
    float shift(int region) const { return region < 0 ? 0 : m_regions[static_cast<std::size_t>(region)].scroll; }
    /// The line and piece of text at or nearest to a place on the page.
    std::uint32_t textAt(ImVec2 at) const;
    int linkAt(ImVec2 at) const;
    float lineOf(std::uint32_t position) const;
    /// The word or paragraph around a place.
    docs::Range unitAt(std::uint32_t position, int clicks) const;
    void select(std::uint32_t position, int clicks);
    void drawBoxes(ImVec2 origin, float top, float bottom) const;
    void drawLines(ImVec2 origin, float top, float bottom, int hoveredLink) const;
    void drawRegions(ImVec2 origin);
    void drawCodeButtons(ImVec2 origin, Events& events);
    void handleKeys(Events& events, float view);
    void drawMenu(Events& events);
    void scrollTo(float y);

    docs::Document m_document;
    std::vector<Run> m_runs;
    std::vector<Line> m_lines;
    std::vector<Box> m_boxes;
    std::vector<Region> m_regions;
    std::vector<CodeBlock> m_codes;
    std::map<std::string, float, std::less<>> m_anchors;
    float m_height = 0;
    /// What the layout was made for.
    struct
    {
        float width = -1;
        float fontSize = 0;
        float scale = 0;
    } m_laidOut;

    std::string m_startAnchor;
    std::uint32_t m_position = 0;
    /// The scroll position was set and counts from the next frame on.
    bool m_scrolling = false;

    /// Where selecting started and where it is now.
    docs::Range m_anchorUnit;
    docs::Range m_selection;
    int m_clicks = 1;
    /// The link that Tab went to, or -1.
    int m_focusedLink = -1;
    /// What the context menu is about.
    int m_menuLink = -1;
    std::optional<docs::Range> m_menuCode;
    ImVec2 m_origin;
};

/// Links that may be opened outside of the program: https and mailto, without control
/// characters.
bool isSafeAddress(std::string_view address);

} // namespace b2op::ui
