#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Markdown as a tree of blocks over one plain text. What is shown, selected and copied are
// pieces of that text, so a place in it means the same at every width.
namespace b2op::docs
{

/// Bytes of Document::text.
struct Range
{
    std::uint32_t begin = 0;
    std::uint32_t end = 0;
    bool empty() const { return begin == end; }
};

/// Text with one look inside a paragraph, heading or table cell.
struct Inline
{
    enum Style : std::uint8_t
    {
        Bold = 1,
        Italic = 2,
        Code = 4,
        Struck = 8,
        /// Muted and small.
        Meta = 16,
    };
    Range range;
    std::uint8_t style = 0;
    /// Index in Document::links, or -1.
    int link = -1;
};

struct Block
{
    enum class Kind
    {
        // With text.
        Paragraph,
        Heading,
        Code,
        Cell,
        /// Its text describes it.
        Picture,
        // Without.
        Rule,
        // With other blocks.
        Quote,
        Card, ///< a reference entry inside a guide
        List,
        Item,
        Table,
        Row,
    };
    enum class Align
    {
        Left,
        Centre,
        Right,
    };
    Kind kind = Kind::Paragraph;
    /// Of a heading: 1 to 6.
    int level = 0;
    /// A row of column titles.
    bool header = false;
    Align align = Align::Left;
    /// Of code: "python".
    std::string language;
    /// Of code: what it leaves out, for the language server. Never shown.
    std::string setup;
    /// Of a picture: its name, "blocks/motor" (see docs/Pictures.h).
    std::string picture;
    /// The text, for blocks with text. A line break in it is one on the screen.
    Range range;
    std::vector<Inline> inlines;
    /// Of an item: "•" or "1.".
    Range marker;
    std::vector<Block> children;
    /// Places that links can lead to.
    std::vector<std::string> anchors;
};

struct Document
{
    std::string text;
    std::vector<Block> blocks;
    std::vector<std::string> links;
    /// What this cannot show: other HTML, images that are not pictures of the guides or stand
    /// inside text. A test keeps the guides free of it.
    std::vector<std::string> problems;
};

/// Markdown as GitHub knows it: with tables, struck-through text and bare web addresses. Of HTML
/// it takes what the pages use: <a id="…"></a>, <span class="doc-meta">, <div class="doc-card">.
/// The comment "<!-- setup", lines of Python, "-->" goes to the code block behind it.
/// ![what it shows](picture:blocks/motor) alone in a paragraph is a picture.
/// Headings that are not in a card or quote get "section-1", "section-2", … as their last anchor.
Document parseMarkdown(std::string_view markdown);

} // namespace b2op::docs
