#include "docs/Markdown.h"

#include "Text.h"

#include <md4c.h>

#include <array>
#include <charconv>
#include <optional>
#include <utility>

namespace b2op::docs
{

namespace
{

void appendCodePoint(std::string& out, std::uint32_t c)
{
    if (c == 0 || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        c = 0xFFFD;
    if (c < 0x80)
        out += static_cast<char>(c);
    else if (c < 0x800)
    {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

/// "&amp;", "&#8230;"; nothing for names not known here.
std::optional<std::string> entity(std::string_view text)
{
    constexpr std::array<std::pair<std::string_view, std::string_view>, 6> named{
        {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&nbsp;", "\xC2\xA0"}}};
    for (const auto& [name, value] : named)
    {
        if (text == name)
            return std::string(value);
    }
    if (!text.starts_with("&#") || !text.ends_with(';'))
        return std::nullopt;
    std::string_view digits = text.substr(2, text.size() - 3);
    const bool hex = digits.starts_with('x') || digits.starts_with('X');
    if (hex)
        digits.remove_prefix(1);
    std::uint32_t code = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
    std::string out;
    appendCodePoint(out, code);
    return out;
}

class Builder
{
  public:
    Document build(std::string_view markdown)
    {
        MD_PARSER parser{};
        parser.flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_PERMISSIVEURLAUTOLINKS;
        parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* self) { return static_cast<Builder*>(self)->enter(type, detail); };
        parser.leave_block = [](MD_BLOCKTYPE type, void*, void* self) { return static_cast<Builder*>(self)->leave(type); };
        parser.enter_span = [](MD_SPANTYPE type, void* detail, void* self) { return static_cast<Builder*>(self)->span(type, detail, true); };
        parser.leave_span = [](MD_SPANTYPE type, void* detail, void* self) { return static_cast<Builder*>(self)->span(type, detail, false); };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* self) {
            return static_cast<Builder*>(self)->text(type, {text, size});
        };
        m_open.emplace_back();
        if (md_parse(markdown.data(), static_cast<MD_SIZE>(markdown.size()), &parser, this) != 0)
            problem("cannot be parsed");
        endText();
        if (m_open.size() > 1)
            problem("<div> without an end");
        while (m_open.size() > 1)
            close();
        m_document.blocks = std::move(m_open.front().children);
        return std::move(m_document);
    }

  private:
    void problem(std::string text) { m_document.problems.push_back(std::move(text)); }
    std::uint32_t here() const { return static_cast<std::uint32_t>(m_document.text.size()); }

    Block& open(Block::Kind kind)
    {
        m_open.push_back({});
        m_open.back().kind = kind;
        return m_open.back();
    }
    void close()
    {
        Block block = std::move(m_open.back());
        m_open.pop_back();
        m_open.back().children.push_back(std::move(block));
    }

    static bool hasText(Block::Kind kind)
    {
        return kind == Block::Kind::Paragraph || kind == Block::Kind::Heading || kind == Block::Kind::Code || kind == Block::Kind::Cell ||
               kind == Block::Kind::Picture;
    }

    /// Starts a block with text, and what separates it from the text before.
    Block& startText(Block::Kind kind)
    {
        std::string& all = m_document.text;
        std::string between = "\n\n";
        if (kind == Block::Kind::Cell)
            between = m_open.back().children.empty() ? (m_open[m_open.size() - 2].children.empty() ? "\n\n" : "\n") : "\t";
        else if (m_open.back().kind == Block::Kind::Item)
        {
            const std::size_t depth = m_lists.size();
            const bool first = m_open.back().children.empty();
            const bool firstItem = first && depth == 1 && m_open[m_open.size() - 2].children.empty();
            between = firstItem ? "\n\n" : "\n";
            if (!all.empty())
                all += between;
            between.clear();
            all.append(2 * (depth - 1), ' ');
            if (first)
            {
                m_open.back().marker.begin = here();
                all += m_lists.back() < 0 ? "•" : std::to_string(m_lists.back()++) + ".";
                m_open.back().marker.end = here();
                all += ' ';
            }
            else
                all += "  ";
        }
        if (!all.empty())
            all += between;
        Block& block = open(kind);
        block.range = {here(), here()};
        return block;
    }

    void endText()
    {
        if (!hasText(m_open.back().kind) || m_open.size() < 2)
            return;
        Block& block = m_open.back();
        // md4c ends code with a line break.
        if (block.kind == Block::Kind::Code && m_document.text.ends_with('\n') && here() > block.range.begin)
        {
            m_document.text.pop_back();
            if (!block.inlines.empty())
                block.inlines.back().range.end = std::min(block.inlines.back().range.end, here());
        }
        block.range.end = here();
        if (block.range.empty() && block.kind == Block::Kind::Paragraph)
        {
            // Only an anchor: it is for what comes next.
            m_open.pop_back();
            return;
        }
        if (block.kind == Block::Kind::Picture && block.range.empty())
            problem("a picture without a description");
        block.anchors = std::exchange(m_anchors, {});
        if (block.kind == Block::Kind::Heading && m_open.size() == 2)
            block.anchors.push_back("section-" + std::to_string(++m_sections));
        close();
    }

    void append(std::string_view text)
    {
        if (!hasText(m_open.back().kind) || m_open.size() < 2)
            startText(Block::Kind::Paragraph); // the text of an item in a tight list
        Block& block = m_open.back();
        if (block.kind == Block::Kind::Picture && !m_inPicture)
            problem("text beside a picture");
        const std::uint32_t begin = here();
        m_document.text += text;
        std::uint8_t style = m_meta ? Inline::Meta : 0;
        for (std::size_t i = 0; i < m_styles.size(); ++i)
            style |= m_styles[i] > 0 ? static_cast<std::uint8_t>(1U << i) : 0;
        if (!block.inlines.empty() && block.inlines.back().style == style && block.inlines.back().link == m_link &&
            block.inlines.back().range.end == begin)
            block.inlines.back().range.end = here();
        else
            block.inlines.push_back({{begin, here()}, style, m_link});
    }

    int enter(MD_BLOCKTYPE type, void* detail)
    {
        if (type != MD_BLOCK_DOC && !m_open.empty())
            endText();
        switch (type)
        {
        case MD_BLOCK_QUOTE:
            open(Block::Kind::Quote);
            break;
        case MD_BLOCK_UL:
            m_lists.push_back(-1);
            open(Block::Kind::List);
            break;
        case MD_BLOCK_OL:
            m_lists.push_back(static_cast<int>(static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start));
            open(Block::Kind::List);
            break;
        case MD_BLOCK_LI:
            open(Block::Kind::Item);
            break;
        case MD_BLOCK_HR:
            open(Block::Kind::Rule);
            break;
        case MD_BLOCK_H:
            startText(Block::Kind::Heading).level = static_cast<int>(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level);
            break;
        case MD_BLOCK_CODE: {
            const MD_ATTRIBUTE& language = static_cast<MD_BLOCK_CODE_DETAIL*>(detail)->lang;
            Block& code = startText(Block::Kind::Code);
            code.language = language.size ? std::string(language.text, language.size) : "python";
            code.setup = std::exchange(m_setup, {});
            // The end of the comment's first line.
            if (code.setup.starts_with('\n'))
                code.setup.erase(0, 1);
            break;
        }
        case MD_BLOCK_P:
            startText(Block::Kind::Paragraph);
            break;
        case MD_BLOCK_TABLE:
            open(Block::Kind::Table);
            break;
        case MD_BLOCK_THEAD:
        case MD_BLOCK_TBODY:
            m_header = type == MD_BLOCK_THEAD;
            break;
        case MD_BLOCK_TR:
            open(Block::Kind::Row).header = m_header;
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            const MD_ALIGN align = static_cast<MD_BLOCK_TD_DETAIL*>(detail)->align;
            startText(Block::Kind::Cell).align = align == MD_ALIGN_CENTER  ? Block::Align::Centre
                                                 : align == MD_ALIGN_RIGHT ? Block::Align::Right
                                                                           : Block::Align::Left;
            break;
        }
        case MD_BLOCK_DOC:
        case MD_BLOCK_HTML:
            break;
        }
        return 0;
    }

    int leave(MD_BLOCKTYPE type)
    {
        if (type != MD_BLOCK_HTML)
            endText();
        switch (type)
        {
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            m_lists.pop_back();
            close();
            break;
        case MD_BLOCK_QUOTE:
        case MD_BLOCK_LI:
        case MD_BLOCK_HR:
        case MD_BLOCK_TABLE:
        case MD_BLOCK_TR:
            close();
            break;
        default:
            break;
        }
        return 0;
    }

    int span(MD_SPANTYPE type, void* detail, bool enter)
    {
        const auto style = [&](std::size_t bit) { m_styles[bit] += enter ? 1 : -1; };
        switch (type)
        {
        case MD_SPAN_STRONG:
            style(0);
            break;
        case MD_SPAN_EM:
            style(1);
            break;
        case MD_SPAN_CODE:
            style(2);
            break;
        case MD_SPAN_DEL:
            style(3);
            break;
        case MD_SPAN_A:
            m_link = -1;
            if (enter)
            {
                const MD_ATTRIBUTE& href = static_cast<MD_SPAN_A_DETAIL*>(detail)->href;
                m_link = static_cast<int>(m_document.links.size());
                m_document.links.emplace_back(href.text, href.size);
            }
            break;
        case MD_SPAN_IMG: {
            m_inPicture = enter;
            if (!enter)
                break;
            constexpr std::string_view kScheme = "picture:";
            const MD_ATTRIBUTE& source = static_cast<MD_SPAN_IMG_DETAIL*>(detail)->src;
            const std::string_view address(source.text, source.size);
            if (!hasText(m_open.back().kind) || m_open.size() < 2)
                startText(Block::Kind::Paragraph);
            Block& block = m_open.back();
            if (!address.starts_with(kScheme) || block.kind != Block::Kind::Paragraph || block.range.begin != here())
            {
                problem("an image");
                break;
            }
            block.kind = Block::Kind::Picture;
            block.picture = address.substr(kScheme.size());
            break;
        }
        default:
            if (enter)
                problem("an unknown span");
            break;
        }
        return 0;
    }

    int text(MD_TEXTTYPE type, std::string_view text)
    {
        switch (type)
        {
        case MD_TEXT_BR:
            append("\n");
            break;
        case MD_TEXT_SOFTBR:
            append(" ");
            break;
        case MD_TEXT_NULLCHAR:
            append("\xEF\xBF\xBD");
            break;
        case MD_TEXT_ENTITY:
            if (const std::optional<std::string> character = entity(text))
                append(*character);
            else
            {
                problem(std::string(text));
                append(text);
            }
            break;
        case MD_TEXT_HTML:
            comment(text);
            break;
        default:
            append(text);
            break;
        }
        return 0;
    }

    /// Lines of a setup comment as they are; everything else is a tag.
    void comment(std::string_view text)
    {
        const std::string_view line = trimBoth(text);
        if (m_inSetup)
        {
            if (line == "-->")
                m_inSetup = false;
            else
                m_setup += text;
        }
        else if (line == "<!-- setup")
        {
            m_inSetup = true;
            m_setup.clear();
        }
        else
            html(line);
    }

    void html(std::string_view tag)
    {
        constexpr std::string_view kAnchor = "<a id=\"";
        if (tag.empty() || tag == "</a>")
            return;
        if (tag.starts_with(kAnchor) && tag.ends_with("\">"))
            m_anchors.emplace_back(tag.substr(kAnchor.size(), tag.size() - kAnchor.size() - 2));
        else if (tag == "<span class=\"doc-meta\">")
            m_meta = true;
        else if (tag == "</span>")
            m_meta = false;
        else if (tag == "<div class=\"doc-card\">")
        {
            endText();
            open(Block::Kind::Card);
        }
        else if (tag == "</div>" && m_open.back().kind == Block::Kind::Card)
            close();
        else
            problem(std::string(tag));
    }

    Document m_document;
    /// The blocks that are not finished, the page itself first.
    std::vector<Block> m_open;
    /// The next number of each list around this place, -1 for lists without.
    std::vector<int> m_lists;
    /// How many spans of each style are open: bold, italic, code, struck.
    std::array<int, 4> m_styles{};
    bool m_meta = false;
    bool m_header = false;
    bool m_inPicture = false;
    bool m_inSetup = false;
    /// For the next code block.
    std::string m_setup;
    int m_link = -1;
    std::vector<std::string> m_anchors;
    /// Headings so far, without those in quotes and cards.
    int m_sections = 0;
};

} // namespace

Document parseMarkdown(std::string_view markdown)
{
    return Builder().build(markdown);
}

} // namespace b2op::docs
