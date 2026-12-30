#pragma once

#include "BlockPicture.h"
#include "docs/Markdown.h"
#include "docs/Pictures.h"
#include "imaging/Imaging.h"
#include "python/Tokenizer.h"
#include "ui/Textures.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <functional>
#include <filesystem>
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
        /// A name in Python code whose definition is asked for: Ctrl and a click, F12, the menu.
        std::optional<docs::Range> definition;
        /// One whose documentation is asked for in the menu.
        std::optional<docs::Range> help;
    };
    /// Another colour for a name in Python code, from the language server.
    struct CodeMark
    {
        docs::Range range;
        /// Semantic token type.
        std::string type;
        bool isReadonly = false;
    };

    /// A new document, from the top, from an anchor or from a place position() gave.
    void show(docs::Document document, std::string_view anchor = {}, std::uint32_t position = 0);
    const docs::Document& document() const { return m_document; }
    /// Finds the pictures of the page, for dark or light looks; without it, or when it has none,
    /// a picture's description is shown.
    void setPictures(std::function<std::optional<docs::PictureFile>(const std::string& name, bool dark)> find) { m_findPicture = std::move(find); }
    /// Finds pictures of blocks, which are drawn instead of read.
    void setBlockPictures(std::function<std::shared_ptr<BlockPicture>(const std::string& name)> find) { m_findBlocks = std::move(find); }
    /// Enlarges everything on the page; reading goes on at the same place.
    void setZoom(float zoom) { m_zoom = zoom; }
    /// For a popup: little space around the text, no background and no buttons on code, a
    /// scrollbar only when it is needed.
    void setCompact(bool compact) { m_compact = compact; }
    /// The size it takes with at most this width.
    ImVec2 measure(float width);
    /// Fills the rest of the window.
    Events draw();

    // ── Python code ──────────────────────────────────────────────────────────────────────

    /// Whether there is help on names in the code block that starts at a place of the text.
    void setCodeHelp(std::function<bool(std::uint32_t code)> has) { m_hasCodeHelp = std::move(has); }
    /// The colours for one code block, instead of those it had.
    void setCodeMarks(std::uint32_t code, std::vector<CodeMark> marks);
    /// Code blocks seen in the last frame, by the place where they start.
    const std::vector<std::uint32_t>& visibleCodes() const { return m_visibleCodes; }
    /// The name in code under the mouse, if there is help on it.
    std::optional<docs::Range> hoveredName() const { return m_hoveredName; }
    /// That one, else the one clicked last.
    std::optional<docs::Range> currentName() const;
    /// The code block with a place, if it is in one.
    std::optional<docs::Range> codeOf(std::uint32_t position) const;
    /// Selects a piece of the text and scrolls to it.
    void reveal(docs::Range range) { m_reveal = range; }

    /// The text at the top of the view: the same place at every width.
    std::uint32_t position() const { return m_position; }
    std::string selection() const;
    void selectAll();

    // ── For tests ────────────────────────────────────────────────────────────────────────

    /// Where a text is on the screen, as drawn last: the middle of its first line.
    std::optional<ImVec2> find(std::string_view text) const;
    /// The same for a place in the text, all of it.
    std::optional<ImRect> rectOf(docs::Range range) const;
    float contentHeight() const { return m_height; }
    /// Everything with text is inside the page or inside something that scrolls.
    bool fits() const;
    /// Pictures that could be read, in the layout of now.
    std::size_t pictureCount() const { return m_pictures.size(); }
    /// The colour a place in code is drawn in, if the language server gave one.
    std::optional<ImU32> markedColour(std::uint32_t position) const;
    std::optional<ImRect> pictureRect(std::size_t index) const;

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
        /// Instead of the token's.
        std::optional<ImU32> colour;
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
    /// A picture file, kept while the page is shown.
    struct Loaded
    {
        /// Size on a page at scale 1.
        ImVec2 size;
        std::string bytes;
        /// Decoded when it is first seen.
        imaging::Image image;
        /// Scaled to the pixels it takes, so that no renderer has to.
        std::unique_ptr<Texture> texture;
        bool damaged = false;
    };
    struct Picture
    {
        docs::Range range;
        ImVec2 min;
        ImVec2 max;
        /// One of the two.
        Loaded* loaded = nullptr;
        std::shared_ptr<BlockPicture> blocks;
        /// Index of what it scrolls in, or -1.
        int region = -1;
        /// The app itself: without an edge it would melt into the page.
        bool framed = false;
    };
    class Layouter;

    void layOut(float width);
    bool isLaidOut(float width) const;
    /// Pixels of a size on the page.
    float units(float size) const;
    /// A name at a place in code that has help, or nothing.
    std::optional<docs::Range> nameAt(ImVec2 at) const;
    std::optional<docs::Range> nameAround(std::uint32_t position) const;
    float shift(int region) const { return region < 0 ? 0 : m_regions[static_cast<std::size_t>(region)].scroll; }
    /// The line and piece of text at or nearest to a place on the page.
    std::uint32_t textAt(ImVec2 at) const;
    int linkAt(ImVec2 at) const;
    float lineOf(std::uint32_t position) const;
    /// The word or paragraph around a place.
    docs::Range unitAt(std::uint32_t position, int clicks) const;
    void select(std::uint32_t position, int clicks);
    void drawBoxes(ImVec2 origin, float top, float bottom) const;
    /// Null when there is no such picture.
    Loaded* load(const std::string& name);
    void drawPictures(ImVec2 origin, float top, float bottom);
    void drawFile(Loaded& loaded, ImVec2 min, ImVec2 max) const;
    void drawLines(ImVec2 origin, float top, float bottom, int hoveredLink, std::optional<docs::Range> hoveredName) const;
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
    std::vector<Picture> m_pictures;
    std::function<std::optional<docs::PictureFile>(const std::string& name, bool dark)> m_findPicture;
    /// By path.
    std::map<std::filesystem::path, Loaded> m_loaded;
    std::map<std::string, float, std::less<>> m_anchors;
    std::function<std::shared_ptr<BlockPicture>(const std::string& name)> m_findBlocks;
    std::function<bool(std::uint32_t code)> m_hasCodeHelp;
    /// By the start of the code block.
    std::map<std::uint32_t, std::vector<CodeMark>> m_marks;
    bool m_marksChanged = false;
    std::vector<std::uint32_t> m_visibleCodes;
    std::optional<docs::Range> m_hoveredName;
    std::optional<docs::Range> m_menuName;
    std::optional<docs::Range> m_reveal;
    float m_zoom = 1;
    bool m_compact = false;
    float m_height = 0;
    /// What the layout was made for.
    struct
    {
        float width = -1;
        float fontSize = 0;
        float scale = 0;
        float zoom = 0;
        bool dark = false;
    } m_laidOut;
    /// Laid out by measure() perhaps, but not scrolled to its place.
    bool m_isNew = false;
    ImVec2 m_measured{-1, 0};
    float m_measuredFor = 0;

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
