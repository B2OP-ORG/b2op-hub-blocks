#include "DocView.h"

#include "base/Files.h"
#include "editor/CodeTheme.h"
#include "i18n/Translations.h"
#include "ui/Icons.h"
#include "ui/Look.h"
#include "ui/Widgets.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cctype>
#include <cmath>
#include <numeric>
#include <utility>

namespace b2op::ui
{

using docs::Block;
using docs::Inline;
using docs::Range;
using i18n::tr;

namespace
{

constexpr float kPageWidth = 820;

float textWidth(ImFont* font, float size, std::string_view text)
{
    return font->CalcTextSizeA(size, FLT_MAX, 0, text.data(), text.data() + text.size()).x;
}

/// Bytes of the character that starts at `at`.
std::uint32_t characterLength(std::string_view text, std::uint32_t at)
{
    std::uint32_t n = 1;
    while (at + n < text.size() && (static_cast<unsigned char>(text[at + n]) & 0xC0) == 0x80)
        ++n;
    return n;
}

bool overlaps(Range a, Range b)
{
    return a.begin < b.end && b.begin < a.end;
}

} // namespace

// ── Layout ───────────────────────────────────────────────────────────────────────────────

class DocView::Layouter
{
  public:
    explicit Layouter(DocView& view) : v(view), m_text(view.m_document.text), m_size(std::round(ImGui::GetFontSize() * view.m_zoom)) {}

    /// `pictures`: the width pictures have at most, before the zoom.
    float run(float left, float width, float pictures)
    {
        m_pictureWidth = pictures;
        return blocks(v.m_document.blocks, left, width, v.units(v.m_compact ? 8 : 14));
    }

  private:
    /// A part of a word with one look.
    struct Piece
    {
        Range range;
        const Inline* look = nullptr;
        float width = 0;
        float before = 0;
        float after = 0;
    };
    struct Word
    {
        std::optional<Piece> space; ///< in front of it
        std::vector<Piece> pieces;
        float width = 0;
        bool newLine = false; ///< starts one
    };
    struct TextLook
    {
        float size;
        bool bold = false;
    };

    ImFont* fontOf(const Inline& i, const TextLook& look) const
    {
        return i.style & Inline::Code ? fonts().code : look.bold || (i.style & Inline::Bold) ? fonts().bold : fonts().regular;
    }
    static float sizeOf(const Inline& i, const TextLook& look)
    {
        const float size = i.style & Inline::Meta ? look.size * 0.9f : look.size;
        return std::round(i.style & Inline::Code ? size * 0.92f : size);
    }
    float widthOf(Range range, const Inline& i, const TextLook& look) const
    {
        return textWidth(fontOf(i, look), sizeOf(i, look), m_text.substr(range.begin, range.end - range.begin));
    }

    std::vector<Word> words(const std::vector<Inline>& inlines, const TextLook& look) const
    {
        std::vector<Word> out;
        Word word;
        const auto finish = [&] {
            if (!word.pieces.empty())
                out.push_back(std::exchange(word, {}));
        };
        for (const Inline& i : inlines)
        {
            for (std::uint32_t at = i.range.begin; at < i.range.end;)
            {
                const char c = m_text[at];
                if (c == '\n' || c == ' ')
                {
                    finish();
                    if (c == '\n')
                        word.newLine = true;
                    else if (!word.space)
                        word.space = Piece{{at, at + 1}, &i, widthOf({at, at + 1}, i, look)};
                    else if (word.space->look == &i)
                    {
                        word.space->range.end = at + 1;
                        word.space->width = widthOf(word.space->range, i, look);
                    }
                    ++at;
                    continue;
                }
                const auto end = static_cast<std::uint32_t>(std::min<std::size_t>(m_text.find_first_of(" \n", at), i.range.end));
                Piece piece{{at, end}, &i};
                if (i.style & Inline::Code)
                {
                    piece.before = at == i.range.begin ? v.units(3) : 0;
                    piece.after = end == i.range.end ? v.units(3) : 0;
                }
                piece.width = widthOf(piece.range, i, look) + piece.before + piece.after;
                word.width += piece.width;
                word.pieces.push_back(piece);
                at = end;
            }
        }
        finish();
        return out;
    }

    /// Lines of text; gives the place below them.
    float text(const std::vector<Inline>& inlines, const TextLook& look, float left, float width, float y, Block::Align align = Block::Align::Left)
    {
        const float height = std::round(look.size * 1.5f);
        float x = 0;
        std::size_t first = v.m_runs.size();
        bool any = false;
        const auto endLine = [&] {
            const float free = std::max(0.0f, width - x);
            const float offset = align == Block::Align::Left ? 0 : align == Block::Align::Right ? free : std::floor(free / 2);
            for (std::size_t i = first; i < v.m_runs.size(); ++i)
                v.m_runs[i].x += offset;
            v.m_lines.push_back({y, height, first, v.m_runs.size(), m_region});
            y += height;
            x = 0;
            first = v.m_runs.size();
            any = false;
        };
        const auto place = [&](const Piece& p) {
            any = true;
            // It goes on the run before, if that has the same look.
            if (v.m_runs.size() > first && v.m_runs.back().range.end == p.range.begin && m_last == p.look)
            {
                Run& run = v.m_runs.back();
                run.range.end = p.range.end;
                run.width += p.width;
                run.after = p.after;
            }
            else
            {
                v.m_runs.push_back({p.range, left + x, p.width, fontOf(*p.look, look), sizeOf(*p.look, look), p.look->style, p.look->link,
                                    p.before, p.after, std::nullopt, std::nullopt});
            }
            m_last = p.look;
            x += p.width;
        };
        for (const Word& word : words(inlines, look))
        {
            const float space = word.space && any ? word.space->width : 0;
            if (word.newLine || (any && x + space + word.width > width))
                endLine();
            else if (word.space && any)
                place(*word.space);
            for (const Piece& piece : word.pieces)
            {
                if (x + piece.width <= width || word.width <= width)
                {
                    place(piece);
                    continue;
                }
                // Wider than a line: broken anywhere.
                for (std::uint32_t at = piece.range.begin; at < piece.range.end;)
                {
                    const std::uint32_t end = at + characterLength(m_text, at);
                    Piece part{{at, end}, piece.look, widthOf({at, end}, *piece.look, look)};
                    part.before = at == piece.range.begin ? piece.before : 0;
                    part.after = end == piece.range.end ? piece.after : 0;
                    part.width += part.before + part.after;
                    if (any && x + part.width > width)
                        endLine();
                    place(part);
                    at = end;
                }
            }
        }
        if (any)
            endLine();
        return y;
    }

    // ── Blocks ───────────────────────────────────────────────────────────────────────────

    float headingSize(int level) const
    {
        constexpr std::array<float, 3> factors{1.55f, 1.28f, 1.12f};
        return std::round(m_size * (level <= 3 ? factors[static_cast<std::size_t>(std::max(level, 1) - 1)] : 1.0f));
    }

    /// Space above and below.
    std::pair<float, float> margins(const Block& block) const
    {
        switch (block.kind)
        {
        case Block::Kind::Heading:
            return {std::round(m_size * (block.level <= 1 ? 0.2f : 1.3f)), std::round(m_size * 0.4f)};
        case Block::Kind::Item:
            return {v.units(2), v.units(2)};
        case Block::Kind::Card:
        case Block::Kind::Rule:
        case Block::Kind::Picture:
            return {std::round(m_size * 0.9f), std::round(m_size * 0.9f)};
        default:
            return {std::round(m_size * 0.55f), std::round(m_size * 0.55f)};
        }
    }

    float blocks(const std::vector<Block>& list, float left, float width, float y)
    {
        float below = 0;
        bool first = true;
        for (const Block& block : list)
        {
            const auto [above, after] = margins(block);
            if (!first)
                y += std::max(above, below);
            first = false;
            for (const std::string& anchor : block.anchors)
                v.m_anchors[anchor] = y;
            y = this->block(block, left, width, y);
            below = after;
        }
        return y;
    }

    void box(Box::Kind kind, ImVec2 min, ImVec2 max) { v.m_boxes.push_back({kind, min, max, m_region}); }

    float block(const Block& b, float left, float width, float y)
    {
        switch (b.kind)
        {
        case Block::Kind::Heading:
            y = text(b.inlines, {headingSize(b.level), true}, left, width, y);
            if (b.level == 2)
            {
                y += v.units(3);
                box(Box::Kind::Rule, {left, y}, {left + width, y + v.units(1)});
                y += v.units(1);
            }
            return y;
        case Block::Kind::Code:
            return code(b, left, width, y);
        case Block::Kind::Rule:
            box(Box::Kind::Rule, {left, y}, {left + width, y + v.units(1)});
            return y + v.units(1);
        case Block::Kind::Quote:
        case Block::Kind::Card: {
            const bool card = b.kind == Block::Kind::Card;
            const ImVec2 pad = card ? ImVec2(v.units(14), v.units(10)) : ImVec2(v.units(12), v.units(6));
            const std::size_t at = v.m_boxes.size();
            box(card ? Box::Kind::Card : Box::Kind::Quote, {left, y}, {left + width, y});
            y = blocks(b.children, left + pad.x, std::max(width - 2 * pad.x, v.units(40)), y + pad.y) + pad.y;
            v.m_boxes[at].max.y = y;
            return y;
        }
        case Block::Kind::List:
            return blocks(b.children, left, width, y);
        case Block::Kind::Item: {
            const std::size_t line = v.m_lines.size();
            const std::string_view sign = m_text.substr(b.marker.begin, b.marker.end - b.marker.begin);
            const float indent = std::max(v.units(20), std::ceil(textWidth(fonts().regular, m_size, sign)) + v.units(7));
            const float end = blocks(b.children, left + indent, std::max(width - indent, v.units(40)), y);
            // Beside its first line. With lines in the order of the text, it comes first.
            const std::size_t run = v.m_runs.size();
            v.m_runs.push_back({b.marker, left + (sign == "•" ? v.units(6) : 0), textWidth(fonts().regular, m_size, sign), fonts().regular, m_size, 0, -1, 0, 0, std::nullopt, std::nullopt});
            v.m_lines.insert(v.m_lines.begin() + static_cast<std::ptrdiff_t>(line), {y, std::round(m_size * 1.5f), run, run + 1, m_region});
            return std::max(end, y + std::round(m_size * 1.5f));
        }
        case Block::Kind::Table:
            return table(b, left, width, y);
        case Block::Kind::Picture: {
            const std::shared_ptr<BlockPicture> drawn = v.m_findBlocks && b.picture.starts_with("blocks/") ? v.m_findBlocks(b.picture) : nullptr;
            Loaded* loaded = drawn ? nullptr : v.load(b.picture);
            if (!drawn && !loaded)
                return text(b.inlines, {m_size}, left, width, y);
            const ImVec2 natural = drawn ? drawn->size() : loaded->size;
            // It fits before the zoom, and grows with it: wider than the page, it scrolls.
            const float factor = scale() * std::min(1.0f, m_pictureWidth / px(natural.x)) * v.m_zoom;
            ImVec2 size(std::round(natural.x * factor), std::round(natural.y * factor));
            if (size.x > width && size.x < width + v.units(4))
                size = {width, std::round(size.y * width / size.x)};
            return scrolling(left, width, size.x, y, [&] {
                v.m_pictures.push_back({b.range, {left, y}, {left + size.x, y + size.y}, loaded, drawn, m_region, b.picture.starts_with("app/")});
                return y + size.y;
            });
        }
        default:
            return text(b.inlines, {m_size}, left, width, y);
        }
    }

    /// Something of `content` width on `width`: scrolls when it does not fit.
    template <class Draw>
    float scrolling(float left, float width, float content, float y, Draw&& draw)
    {
        if (content <= width || m_region >= 0)
            return draw();
        const int region = static_cast<int>(v.m_regions.size());
        v.m_regions.push_back({{left, y}, {left + width, y}, content, 0});
        m_region = region;
        const float bottom = draw() + px(9); // the scrollbar
        m_region = -1;
        v.m_regions[static_cast<std::size_t>(region)].max.y = bottom;
        return bottom;
    }

    float code(const Block& b, float left, float width, float y)
    {
        const float size = std::round(m_size * 0.9f);
        const float height = std::round(size * 1.4f);
        const ImVec2 pad(v.units(12), v.units(9));
        ImFont* font = fonts().code;
        const std::string_view source = m_text.substr(b.range.begin, b.range.end - b.range.begin);
        float widest = 0;
        for (std::size_t at = 0; at <= source.size();)
        {
            const std::size_t end = std::min(source.find('\n', at), source.size());
            widest = std::max(widest, textWidth(font, size, source.substr(at, end - at)));
            at = end + 1;
        }
        const std::size_t background = v.m_boxes.size();
        box(Box::Kind::Code, {left, y}, {left + width, y});
        const float bottom = scrolling(left, width, widest + 2 * pad.x, y, [&] {
            float lineY = y + pad.y;
            python::LineState state = 0;
            for (std::size_t at = 0; at <= source.size();)
            {
                const std::size_t end = std::min(source.find('\n', at), source.size());
                const std::size_t first = v.m_runs.size();
                codeLine(b, source, at, end, left + pad.x, size, state);
                v.m_lines.push_back({lineY, height, first, v.m_runs.size(), m_region});
                lineY += height;
                at = end + 1;
            }
            return lineY + pad.y;
        });
        v.m_boxes[background].max.y = bottom;
        v.m_codes.push_back({b.range, {left, y}, {left + width, bottom}});
        return bottom;
    }

    void codeLine(const Block& b, std::string_view source, std::size_t begin, std::size_t end, float x, float size, python::LineState& state)
    {
        const std::string_view line = source.substr(begin, end - begin);
        std::vector<python::Token> tokens(line.size() + 1, python::Token::Text);
        if (b.language == "python" || b.language == "py")
        {
            const std::u32string points = python::toCodePoints(line);
            tokens.resize(std::max(points.size(), tokens.size()));
            state = python::tokenizeLine(points, state, std::span(tokens).first(points.size()));
        }
        const auto base = static_cast<std::uint32_t>(b.range.begin + begin);
        const auto marks = v.m_marks.find(b.range.begin);
        const auto colourAt = [&](std::uint32_t place) -> std::optional<ImU32> {
            if (marks == v.m_marks.end())
                return std::nullopt;
            const auto mark = std::ranges::find_if(marks->second, [&](const CodeMark& m) { return place >= m.range.begin && place < m.range.end; });
            return mark == marks->second.end() ? std::nullopt : semanticColour(mark->type, mark->isReadonly);
        };
        std::uint32_t at = 0;
        std::size_t point = 0;
        // An empty line is a place in the text as well.
        do
        {
            const python::Token token = tokens[point];
            const std::uint32_t from = at;
            const std::optional<ImU32> colour = takesSemanticColour(token) ? colourAt(base + from) : std::nullopt;
            while (at < line.size() && tokens[point] == token && (!takesSemanticColour(token) || colourAt(base + at) == colour))
            {
                at += characterLength(line, at);
                ++point;
            }
            const float width = textWidth(fonts().code, size, line.substr(from, at - from));
            v.m_runs.push_back({{base + from, base + at}, x, width, fonts().code, size, 0, -1, 0, 0, token, colour});
            x += width;
        } while (at < line.size());
    }

    float table(const Block& b, float left, float width, float y)
    {
        const ImVec2 pad(v.units(8), v.units(4));
        std::vector<float> least;
        std::vector<float> wanted;
        for (const Block& row : b.children)
        {
            least.resize(std::max(least.size(), row.children.size()));
            wanted.resize(least.size());
            for (std::size_t c = 0; c < row.children.size(); ++c)
            {
                float line = 0;
                for (const Word& word : words(row.children[c].inlines, {m_size, row.header}))
                {
                    line = word.newLine ? 0 : line + (word.space && line > 0 ? word.space->width : 0);
                    line += word.width;
                    least[c] = std::max(least[c], std::min(std::ceil(word.width), v.units(320)));
                    wanted[c] = std::max(wanted[c], std::ceil(line));
                }
            }
        }
        const float padding = static_cast<float>(least.size()) * 2 * pad.x;
        const float sumLeast = std::accumulate(least.begin(), least.end(), 0.0f);
        const float sumWanted = std::accumulate(wanted.begin(), wanted.end(), 0.0f);
        std::vector<float> columns = wanted;
        if (sumWanted + padding > width)
        {
            const float free = std::max(0.0f, width - padding - sumLeast);
            const float share = sumWanted > sumLeast ? std::min(1.0f, free / (sumWanted - sumLeast)) : 0;
            for (std::size_t c = 0; c < columns.size(); ++c)
                columns[c] = std::floor(least[c] + (wanted[c] - least[c]) * share);
        }
        const float content = std::accumulate(columns.begin(), columns.end(), padding);
        return scrolling(left, width, content, y, [&] {
            for (const Block& row : b.children)
            {
                float bottom = y;
                float x = left;
                for (std::size_t c = 0; c < row.children.size(); ++c)
                {
                    const Block& cell = row.children[c];
                    for (const std::string& anchor : cell.anchors)
                        v.m_anchors[anchor] = y;
                    bottom = std::max(bottom, text(cell.inlines, {m_size, row.header}, x + pad.x, columns[c], y + pad.y, cell.align) + pad.y);
                    x += columns[c] + 2 * pad.x;
                }
                x = left;
                if (row.header)
                    v.m_boxes.push_back({Box::Kind::Header, {left, y}, {left + content, bottom}, m_region});
                for (const float column : columns)
                {
                    box(Box::Kind::Cell, {x, y}, {x + column + 2 * pad.x, bottom});
                    x += column + 2 * pad.x;
                }
                y = bottom;
            }
            return y + v.units(1);
        });
    }

    DocView& v;
    std::string_view m_text;
    float m_size;
    float m_pictureWidth = 0;
    int m_region = -1;
    /// Of the run placed last.
    const Inline* m_last = nullptr;
};

void DocView::layOut(float width)
{
    std::vector<float> scrolls;
    for (const Region& region : m_regions)
        scrolls.push_back(region.scroll);
    m_runs.clear();
    m_lines.clear();
    m_boxes.clear();
    m_regions.clear();
    m_codes.clear();
    m_pictures.clear();
    m_anchors.clear();
    const float side = m_compact ? px(10) : std::max(px(12), std::min(px(28), width * 0.04f));
    const float room = std::max(px(120), width - 2 * side);
    m_height = Layouter(*this).run(std::floor(side), std::floor(std::min(room, units(kPageWidth))), std::floor(std::min(room, px(kPageWidth)))) + units(m_compact ? 8 : 40);
    // The same ones scroll at another width more often than not.
    for (std::size_t i = 0; i < std::min(scrolls.size(), m_regions.size()); ++i)
        m_regions[i].scroll = std::clamp(scrolls[i], 0.0f, m_regions[i].content - (m_regions[i].max.x - m_regions[i].min.x));
    m_laidOut = {width, ImGui::GetFontSize(), scale(), m_zoom, isDark()};
    m_marksChanged = false;
}

bool DocView::isLaidOut(float width) const
{
    return width == m_laidOut.width && ImGui::GetFontSize() == m_laidOut.fontSize && scale() == m_laidOut.scale && m_zoom == m_laidOut.zoom &&
           isDark() == m_laidOut.dark;
}

ImVec2 DocView::measure(float width)
{
    if (isLaidOut(m_measured.x) && m_measuredFor == width)
        return m_measured;
    layOut(width);
    const float height = m_height;
    float right = 0;
    for (const Line& line : m_lines)
    {
        const Run& last = m_runs[line.endRun - 1];
        right = std::max(right, last.x + last.width + (last.token ? units(12) : 0));
    }
    const float needed = std::min(width, std::ceil(right) + px(10) + 1);
    layOut(needed);
    // Something breaks that did not before.
    if (m_height > height)
        layOut(width);
    m_measuredFor = width;
    return m_measured = {m_laidOut.width, m_height};
}

float DocView::units(float size) const
{
    return std::round(size * scale() * m_zoom);
}

void DocView::show(docs::Document document, std::string_view anchor, std::uint32_t position)
{
    m_document = std::move(document);
    m_pictures.clear();
    m_loaded.clear();
    m_regions.clear();
    m_codes.clear();
    m_marks.clear();
    m_visibleCodes.clear();
    m_hoveredName.reset();
    m_menuName.reset();
    m_reveal.reset();
    m_laidOut.width = -1;
    m_isNew = true;
    m_startAnchor = anchor;
    m_position = position;
    m_selection = {};
    m_anchorUnit = {};
    m_focusedLink = -1;
}

// ── Places ───────────────────────────────────────────────────────────────────────────────

float DocView::lineOf(std::uint32_t position) const
{
    float y = 0;
    for (const Line& line : m_lines)
    {
        if (m_runs[line.firstRun].range.begin > position)
            break;
        y = line.y;
    }
    return y;
}

std::uint32_t DocView::textAt(ImVec2 at) const
{
    // The nearest line by height, and among those beside each other (cells) the nearest one.
    const Line* best = nullptr;
    float bestY = FLT_MAX;
    float bestX = FLT_MAX;
    for (const Line& line : m_lines)
    {
        const float dy = std::max({line.y - at.y, at.y - line.y - line.height, 0.0f});
        if (dy > bestY)
            continue;
        const Run& last = m_runs[line.endRun - 1];
        const float x = at.x + shift(line.region);
        const float dx = std::max({m_runs[line.firstRun].x - x, x - last.x - last.width, 0.0f});
        if (dy < bestY || dx < bestX)
        {
            best = &line;
            bestY = dy;
            bestX = dx;
        }
    }
    if (!best)
        return 0;
    const float x = at.x + shift(best->region);
    for (std::size_t i = best->firstRun; i < best->endRun; ++i)
    {
        const Run& run = m_runs[i];
        if (x >= run.x + run.width && i + 1 < best->endRun)
            continue;
        float left = run.x + run.before;
        for (std::uint32_t c = run.range.begin; c < run.range.end;)
        {
            const std::uint32_t n = characterLength(m_document.text, c);
            const float width = textWidth(run.font, run.size, std::string_view(m_document.text).substr(c, n));
            if (x < left + width / 2)
                return c;
            left += width;
            c += n;
        }
        return run.range.end;
    }
    return m_runs[best->endRun - 1].range.end;
}

int DocView::linkAt(ImVec2 at) const
{
    for (const Line& line : m_lines)
    {
        if (at.y < line.y || at.y >= line.y + line.height)
            continue;
        const float x = at.x + shift(line.region);
        for (std::size_t i = line.firstRun; i < line.endRun; ++i)
        {
            if (m_runs[i].link >= 0 && x >= m_runs[i].x && x < m_runs[i].x + m_runs[i].width)
                return m_runs[i].link;
        }
    }
    return -1;
}

std::optional<Range> DocView::codeOf(std::uint32_t position) const
{
    const auto code = std::ranges::find_if(m_codes, [&](const CodeBlock& c) { return position >= c.range.begin && position < c.range.end; });
    return code == m_codes.end() ? std::nullopt : std::optional(code->range);
}

std::optional<Range> DocView::nameAround(std::uint32_t position) const
{
    const std::optional<Range> code = codeOf(position);
    if (!code || !m_hasCodeHelp || !m_hasCodeHelp(code->begin))
        return std::nullopt;
    const auto run = std::ranges::find_if(m_runs, [&](const Run& r) { return r.token && position >= r.range.begin && position < r.range.end; });
    if (run == m_runs.end() || !takesSemanticColour(*run->token))
        return std::nullopt;
    const auto isLetter = [&](std::uint32_t at) {
        const auto c = static_cast<unsigned char>(m_document.text[at]);
        return c >= 0x80 || std::isalnum(c) != 0 || c == '_';
    };
    if (!isLetter(position))
        return std::nullopt;
    Range name{position, position};
    while (name.begin > code->begin && isLetter(name.begin - 1))
        --name.begin;
    while (name.end < code->end && isLetter(name.end))
        ++name.end;
    return name;
}

std::optional<Range> DocView::nameAt(ImVec2 at) const
{
    for (const Line& line : m_lines)
    {
        if (at.y < line.y || at.y >= line.y + line.height)
            continue;
        const float x = at.x + shift(line.region);
        for (std::size_t i = line.firstRun; i < line.endRun; ++i)
        {
            const Run& run = m_runs[i];
            if (!run.token || x < run.x || x >= run.x + run.width)
                continue;
            float left = run.x;
            for (std::uint32_t c = run.range.begin; c < run.range.end;)
            {
                const std::uint32_t n = characterLength(m_document.text, c);
                left += textWidth(run.font, run.size, std::string_view(m_document.text).substr(c, n));
                if (x < left)
                    return nameAround(c);
                c += n;
            }
        }
    }
    return std::nullopt;
}

std::optional<Range> DocView::currentName() const
{
    if (m_hoveredName)
        return m_hoveredName;
    if (const std::optional<Range> name = nameAround(m_selection.begin))
        return name;
    // Behind a word counts too.
    return m_selection.begin > 0 ? nameAround(m_selection.begin - 1) : std::nullopt;
}

void DocView::setCodeMarks(std::uint32_t code, std::vector<CodeMark> marks)
{
    m_marks[code] = std::move(marks);
    m_marksChanged = true;
}

std::optional<ImU32> DocView::markedColour(std::uint32_t position) const
{
    const auto run = std::ranges::find_if(m_runs, [&](const Run& r) { return r.token && position >= r.range.begin && position < r.range.end; });
    return run == m_runs.end() ? std::nullopt : run->colour;
}

std::optional<ImVec2> DocView::find(std::string_view text) const
{
    const std::size_t at = m_document.text.find(text);
    if (at == std::string::npos)
        return std::nullopt;
    const std::optional<ImRect> rect = rectOf({static_cast<std::uint32_t>(at), static_cast<std::uint32_t>(at + text.size())});
    return rect ? std::optional(rect->GetCenter()) : std::nullopt;
}

std::optional<ImRect> DocView::rectOf(Range range) const
{
    const std::uint32_t at = range.begin;
    for (const Line& line : m_lines)
    {
        for (std::size_t i = line.firstRun; i < line.endRun; ++i)
        {
            const Run& run = m_runs[i];
            if (at < run.range.begin || at >= run.range.end)
                continue;
            const std::uint32_t end = std::min(range.end, run.range.end);
            const std::string_view all = m_document.text;
            const float left = run.x + run.before + textWidth(run.font, run.size, all.substr(run.range.begin, at - run.range.begin));
            const float width = textWidth(run.font, run.size, all.substr(at, end - at));
            const ImVec2 min(m_origin.x + left - shift(line.region), m_origin.y + line.y);
            return ImRect(min, {min.x + width, min.y + line.height});
        }
    }
    return std::nullopt;
}

bool DocView::fits() const
{
    return std::ranges::all_of(m_lines, [&](const Line& line) {
        return line.region >= 0 || m_runs[line.endRun - 1].x + m_runs[line.endRun - 1].width <= m_laidOut.width + 0.5f;
    });
}

// ── Selection ────────────────────────────────────────────────────────────────────────────

std::string DocView::selection() const
{
    return m_document.text.substr(m_selection.begin, m_selection.end - m_selection.begin);
}

void DocView::selectAll()
{
    m_selection = m_anchorUnit = {0, static_cast<std::uint32_t>(m_document.text.size())};
}

Range DocView::unitAt(std::uint32_t position, int clicks) const
{
    const std::string& text = m_document.text;
    if (clicks < 2 || text.empty())
        return {position, position};
    if (clicks == 2)
    {
        // Letters, digits and everything that is not ASCII make words.
        const auto isLetter = [&](std::size_t at) {
            const auto c = static_cast<unsigned char>(text[at]);
            return c >= 0x80 || std::isalnum(c) != 0 || c == '_';
        };
        std::uint32_t begin = position;
        std::uint32_t end = position;
        while (begin > 0 && isLetter(begin - 1))
            --begin;
        while (end < text.size() && isLetter(end))
            ++end;
        if (begin == end && end < text.size())
            end += characterLength(text, end);
        return {begin, end};
    }
    const std::size_t before = position == 0 ? std::string::npos : text.rfind('\n', position - 1);
    return {before == std::string::npos ? 0 : static_cast<std::uint32_t>(before + 1),
            static_cast<std::uint32_t>(std::min(text.find('\n', position), text.size()))};
}

void DocView::select(std::uint32_t position, int clicks)
{
    const Range unit = unitAt(position, clicks);
    m_selection = {std::min(unit.begin, m_anchorUnit.begin), std::max(unit.end, m_anchorUnit.end)};
}

// ── Drawing ──────────────────────────────────────────────────────────────────────────────

void DocView::scrollTo(float y)
{
    ImGui::SetScrollY(std::max(0.0f, std::floor(y)));
    m_scrolling = true;
}

void DocView::drawBoxes(ImVec2 origin, float top, float bottom) const
{
    const Palette& p = palette();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    for (const Box& box : m_boxes)
    {
        if (box.max.y < top || box.min.y > bottom)
            continue;
        const float x = origin.x - shift(box.region);
        const ImVec2 min(x + box.min.x, origin.y + box.min.y);
        const ImVec2 max(x + box.max.x, origin.y + box.max.y);
        if (box.region >= 0)
        {
            const Region& r = m_regions[static_cast<std::size_t>(box.region)];
            draw.PushClipRect({origin.x + r.min.x, origin.y + r.min.y}, {origin.x + r.max.x, origin.y + r.max.y}, true);
        }
        switch (box.kind)
        {
        case Box::Kind::Code:
            draw.AddRectFilled(min, max, codeTheme().background, units(5));
            draw.AddRect(min, max, p.border, units(5));
            break;
        case Box::Kind::Card:
            draw.AddRectFilled(min, max, mix(p.surface, p.hoverBg | IM_COL32_A_MASK, 0.35f), units(7));
            draw.AddRect(min, max, p.border, units(7));
            break;
        case Box::Kind::Quote:
            draw.AddRectFilled(min, max, p.hoverBg, units(4));
            draw.AddRectFilled(min, {min.x + units(3), max.y}, p.accent);
            break;
        case Box::Kind::Rule:
            draw.AddRectFilled(min, max, p.border);
            break;
        case Box::Kind::Header:
            draw.AddRectFilled(min, max, p.hoverBg);
            break;
        case Box::Kind::Cell:
            // Neighbours share a line.
            draw.AddRect(min, {max.x + px(1), max.y + px(1)}, p.border, 0, px(1));
            break;
        }
        if (box.region >= 0)
            draw.PopClipRect();
    }
}

DocView::Loaded* DocView::load(const std::string& name)
{
    const std::optional<docs::PictureFile> file = m_findPicture ? m_findPicture(name, isDark()) : std::nullopt;
    if (!file)
        return nullptr;
    const auto [entry, isNew] = m_loaded.try_emplace(file->path);
    Loaded& loaded = entry->second;
    if (isNew)
    {
        loaded.bytes = base::readFile(file->path).value_or("");
        const std::optional<std::pair<int, int>> size = imageSize(loaded.bytes);
        loaded.damaged = !size;
        if (size)
            loaded.size = {static_cast<float>(size->first) / file->density, static_cast<float>(size->second) / file->density};
    }
    return loaded.damaged ? nullptr : &loaded;
}

std::optional<ImRect> DocView::pictureRect(std::size_t index) const
{
    if (index >= m_pictures.size())
        return std::nullopt;
    const Picture& p = m_pictures[index];
    const float x = m_origin.x - shift(p.region);
    return ImRect({x + p.min.x, m_origin.y + p.min.y}, {x + p.max.x, m_origin.y + p.max.y});
}

void DocView::drawPictures(ImVec2 origin, float top, float bottom)
{
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    for (const Picture& picture : m_pictures)
    {
        if (picture.max.y < top || picture.min.y > bottom)
            continue;
        // Whole pixels, or a picture of the right size is blurred again.
        const ImVec2 min(std::floor(origin.x + picture.min.x - shift(picture.region)), std::floor(origin.y + picture.min.y));
        if (picture.region >= 0)
        {
            const Region& r = m_regions[static_cast<std::size_t>(picture.region)];
            draw.PushClipRect({origin.x + r.min.x, origin.y + r.min.y}, {origin.x + r.max.x, origin.y + r.max.y}, true);
        }
        const int width = std::max(1, static_cast<int>(picture.max.x - picture.min.x));
        const int height = std::max(1, static_cast<int>(picture.max.y - picture.min.y));
        const ImVec2 max(min.x + static_cast<float>(width), min.y + static_cast<float>(height));
        if (picture.blocks)
        {
            const ImVec4& clip = draw._CmdHeader.ClipRect;
            picture.blocks->draw(draw, min, static_cast<float>(width) / picture.blocks->size().x, {clip.x, clip.y, clip.z, clip.w}, isDark());
        }
        else
        {
            drawFile(*picture.loaded, min, max);
        }
        if (picture.framed)
            draw.AddRect(min, max, palette().border, 0, px(1));
        if (overlaps(picture.range, m_selection))
            draw.AddRectFilled(min, max, withAlpha(codeTheme().selection, 0.5f));
        if (picture.region >= 0)
            draw.PopClipRect();
    }
}

void DocView::drawFile(Loaded& loaded, ImVec2 min, ImVec2 max) const
{
    const auto width = static_cast<int>(max.x - min.x);
    const auto height = static_cast<int>(max.y - min.y);
    if (!loaded.bytes.empty())
    {
        if (base::Result<imaging::Image> image = imaging::decode(loaded.bytes))
            loaded.image = std::move(*image);
        loaded.bytes = {};
    }
    // While the size is being dragged, the picture of before is stretched.
    const bool fitting = loaded.texture && loaded.texture->width() == width && loaded.texture->height() == height;
    if (!loaded.image.rgba.empty() && !fitting && (!loaded.texture || !ImGui::GetIO().MouseDown[0]))
    {
        const imaging::Image shown =
            imaging::render(loaded.image, {0, 0, loaded.image.width, loaded.image.height}, width, height, imaging::Scaling::Smooth);
        loaded.texture = std::make_unique<Texture>(shown.rgba.data(), shown.width, shown.height);
    }
    if (loaded.texture)
        ImGui::GetWindowDrawList()->AddImage(loaded.texture->ref(), min, max);
}

void DocView::drawLines(ImVec2 origin, float top, float bottom, int hoveredLink, std::optional<Range> hoveredName) const
{
    const Palette& p = palette();
    const CodeTheme& theme = codeTheme();
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const std::string_view text = m_document.text;
    for (const Line& line : m_lines)
    {
        if (line.y + line.height < top || line.y > bottom)
            continue;
        if (line.region >= 0)
        {
            const Region& r = m_regions[static_cast<std::size_t>(line.region)];
            draw.PushClipRect({origin.x + r.min.x + px(1), origin.y + r.min.y}, {origin.x + r.max.x - px(1), origin.y + r.max.y}, true);
        }
        const float y = origin.y + line.y;
        const float left = origin.x - shift(line.region);
        for (std::size_t i = line.firstRun; i < line.endRun; ++i)
        {
            const Run& run = m_runs[i];
            const float x = left + run.x;
            if ((run.style & Inline::Code) && !run.token)
                draw.AddRectFilled({x, y + units(2)}, {x + run.width, y + line.height - units(2)}, p.inputBg, units(3));
            if (overlaps(run.range, m_selection))
            {
                const std::uint32_t begin = std::max(run.range.begin, m_selection.begin);
                const std::uint32_t end = std::min(run.range.end, m_selection.end);
                // Whole pieces of code are marked with the space around them.
                const auto xAt = [&](std::uint32_t at) {
                    return x + run.before + textWidth(run.font, run.size, text.substr(run.range.begin, at - run.range.begin));
                };
                draw.AddRectFilled({begin == run.range.begin ? x : xAt(begin), y}, {end == run.range.end ? x + run.width : xAt(end), y + line.height},
                                   theme.selection);
            }
        }
        for (std::size_t i = line.firstRun; i < line.endRun; ++i)
        {
            const Run& run = m_runs[i];
            const ImVec2 at(left + run.x + run.before, std::floor(y + (line.height - run.size) / 2));
            const ImU32 colour = run.link >= 0                ? p.link
                                 : run.colour                 ? *run.colour
                                 : run.token                  ? theme.tokens[static_cast<std::size_t>(*run.token)]
                                 : run.style & Inline::Meta   ? p.dimText
                                                              : p.text;
            const std::string_view shown = text.substr(run.range.begin, run.range.end - run.range.begin);
            const int before = draw.VtxBuffer.Size;
            draw.AddText(run.font, run.size, at, colour, shown.data(), shown.data() + shown.size());
            if (run.style & Inline::Italic)
            {
                // There is no italic font: the letters lean.
                const float foot = at.y + run.size * 0.8f;
                for (int k = before; k < draw.VtxBuffer.Size; ++k)
                    draw.VtxBuffer[k].pos.x += (foot - draw.VtxBuffer[k].pos.y) * 0.2f;
            }
            const float right = at.x + run.width - run.before - run.after;
            if (run.style & Inline::Struck)
                draw.AddRectFilled({at.x, at.y + run.size * 0.55f}, {right, at.y + run.size * 0.55f + px(1)}, colour);
            if (hoveredName && run.token && overlaps(run.range, *hoveredName))
            {
                const auto xAt = [&](std::uint32_t place) { return at.x + textWidth(run.font, run.size, text.substr(run.range.begin, place - run.range.begin)); };
                draw.AddRectFilled({xAt(std::max(run.range.begin, hoveredName->begin)), at.y + run.size + px(1)},
                                   {xAt(std::min(run.range.end, hoveredName->end)), at.y + run.size + px(2)}, colour);
            }
            if (run.link >= 0 && (run.link == hoveredLink || run.link == m_focusedLink))
                draw.AddRectFilled({at.x, at.y + run.size + px(1)}, {right, at.y + run.size + units(2)}, colour);
            if (run.link >= 0 && run.link == m_focusedLink)
                draw.AddRect({at.x - units(2), y + px(1)}, {right + units(2), y + line.height - px(1)}, p.accent, units(3));
        }
        if (line.region >= 0)
            draw.PopClipRect();
    }
}

void DocView::drawRegions(ImVec2 origin)
{
    for (std::size_t i = 0; i < m_regions.size(); ++i)
    {
        Region& r = m_regions[i];
        const ImRect area({origin.x + r.min.x, origin.y + r.min.y}, {origin.x + r.max.x, origin.y + r.max.y});
        if (!ImGui::GetCurrentWindow()->ClipRect.Overlaps(area))
            continue;
        const float hidden = r.content - area.GetWidth();
        const ImGuiID id = ImGui::GetID(static_cast<int>(i));
        // Sideways wheel or Shift; the ordinary wheel keeps scrolling the page.
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && area.Contains(ImGui::GetIO().MousePos))
        {
            const float wheel = ImGui::GetIO().MouseWheelH + (ImGui::GetIO().KeyShift ? ImGui::GetIO().MouseWheel : 0);
            r.scroll = std::clamp(r.scroll - wheel * px(50), 0.0f, hidden);
        }
        const ImRect bar({area.Min.x + px(3), area.Max.y - px(8)}, {area.Max.x - px(3), area.Max.y - px(2)});
        auto scroll = static_cast<ImS64>(r.scroll);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarPadding, 0.0f);
        ImGui::ScrollbarEx(bar, id, ImGuiAxis_X, &scroll, static_cast<ImS64>(area.GetWidth()), static_cast<ImS64>(r.content),
                           ImDrawFlags_RoundCornersAll);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (ImGui::GetActiveID() == id)
            r.scroll = std::clamp(static_cast<float>(scroll), 0.0f, hidden);
    }
}

void DocView::drawCodeButtons(ImVec2 origin, Events& events)
{
    if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
        return;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    for (std::size_t i = 0; i < m_codes.size(); ++i)
    {
        const CodeBlock& code = m_codes[i];
        const ImRect area({origin.x + code.min.x, origin.y + code.min.y}, {origin.x + code.max.x, origin.y + code.max.y});
        if (!area.Contains(mouse))
            continue;
        const float width = iconButtonWidth();
        const ImVec2 at(area.Max.x - 2 * width - px(6), area.Min.y + px(4));
        ImGui::GetWindowDrawList()->AddRectFilled({at.x - px(2), at.y - px(1)}, {at.x + 2 * width + px(2), at.y + px(25)}, palette().panelAltBg, px(4));
        ImGui::PushID(static_cast<int>(i));
        const std::string text = m_document.text.substr(code.range.begin, code.range.end - code.range.begin);
        ImGui::SetCursorScreenPos(at);
        if (iconButton("copy", icons::kCopy, tr("docs.copyCode")))
            ImGui::SetClipboardText(text.c_str());
        ImGui::SetCursorScreenPos({at.x + width, at.y});
        if (iconButton("open", icons::kFilePlus, tr("desktop.docs.openAsFile")))
            events.openCode = text;
        ImGui::PopID();
    }
}

void DocView::handleKeys(Events& events, float view)
{
    const ImGuiIO& io = ImGui::GetIO();
    // The toolbar above has its own keys while Tab went there.
    const bool here = ImGui::IsWindowFocused() ||
                      (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetCurrentContext()->NavCursorVisible);
    if (!here || io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C) && !m_selection.empty())
        ImGui::SetClipboardText(selection().c_str());
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A))
        selectAll();

    const ImGuiID owner = ImGui::GetID("##keys");
    const auto pressed = [&](ImGuiKey key) {
        // ImGui would move between the buttons with it, or leave the page on Escape.
        ImGui::SetKeyOwner(key, owner);
        return !io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, owner);
    };
    if (pressed(ImGuiKey_Escape))
    {
        m_selection = {};
        m_focusedLink = -1;
    }
    if (ImGui::IsKeyChordPressed(ImGuiKey_F12))
        events.definition = currentName();
    const float scroll = ImGui::GetScrollY();
    const float step = ImGui::GetFontSize() * 3;
    if (pressed(ImGuiKey_DownArrow))
        ImGui::SetScrollY(scroll + step);
    if (pressed(ImGuiKey_UpArrow))
        ImGui::SetScrollY(std::max(0.0f, scroll - step));
    if (pressed(ImGuiKey_PageDown))
        ImGui::SetScrollY(scroll + view * 0.9f);
    if (pressed(ImGuiKey_PageUp))
        ImGui::SetScrollY(std::max(0.0f, scroll - view * 0.9f));
    if (pressed(ImGuiKey_Home))
        ImGui::SetScrollY(0);
    if (pressed(ImGuiKey_End))
        ImGui::SetScrollY(m_height);

    // Tab goes from link to link, and on to the toolbar after the last one.
    const int count = static_cast<int>(m_document.links.size());
    int next = m_focusedLink + (io.KeyShift ? -1 : 1);
    if (m_focusedLink < 0)
    {
        // The first one on the screen.
        next = -1;
        for (const Line& line : m_lines)
        {
            for (std::size_t i = line.firstRun; i < line.endRun && next < 0 && line.y >= scroll; ++i)
                next = m_runs[i].link;
        }
    }
    if (next >= 0 && next < count && pressed(ImGuiKey_Tab))
    {
        m_focusedLink = next;
        for (const Line& line : m_lines)
        {
            if (std::none_of(m_runs.begin() + static_cast<std::ptrdiff_t>(line.firstRun), m_runs.begin() + static_cast<std::ptrdiff_t>(line.endRun),
                             [&](const Run& run) { return run.link == next; }))
                continue;
            if (line.y < scroll || line.y + line.height > scroll + view)
                ImGui::SetScrollY(std::max(0.0f, line.y - view * 0.3f));
            break;
        }
    }
    if (m_focusedLink >= 0 && m_focusedLink < count && ImGui::IsKeyPressed(ImGuiKey_Enter, false))
    {
        events.link = m_document.links[static_cast<std::size_t>(m_focusedLink)];
        events.newTab = io.KeyCtrl;
    }
}

void DocView::drawMenu(Events& events)
{
    if (!ImGui::BeginPopup("menu"))
        return;
    if (m_menuLink >= 0 && m_menuLink < static_cast<int>(m_document.links.size()))
    {
        const std::string& link = m_document.links[static_cast<std::size_t>(m_menuLink)];
        const bool page = link.starts_with("doc:");
        if (page && ImGui::MenuItem(tr("desktop.docs.openInNewTab").c_str()))
        {
            events.link = link;
            events.newTab = true;
        }
        if (!page && ImGui::MenuItem(tr("desktop.docs.copyAddress").c_str()))
            ImGui::SetClipboardText(link.c_str());
        ImGui::Separator();
    }
    if (m_menuName)
    {
        if (ImGui::MenuItem(tr("desktop.docs.command").c_str(), "F1"))
            events.help = m_menuName;
        if (ImGui::MenuItem(tr("desktop.editor.goToDefinition").c_str(), "F12"))
            events.definition = m_menuName;
        ImGui::Separator();
    }
    if (ImGui::MenuItem(tr("docs.copy").c_str(), nullptr, false, !m_selection.empty()))
        ImGui::SetClipboardText(selection().c_str());
    if (ImGui::MenuItem(tr("desktop.docs.selectAll").c_str()))
        selectAll();
    if (m_menuCode)
    {
        const std::string code = m_document.text.substr(m_menuCode->begin, m_menuCode->end - m_menuCode->begin);
        ImGui::Separator();
        if (ImGui::MenuItem(tr("docs.copyCode").c_str()))
            ImGui::SetClipboardText(code.c_str());
        if (!m_compact && ImGui::MenuItem(tr("desktop.docs.openAsFile").c_str()))
            events.openCode = code;
    }
    ImGui::EndPopup();
}

DocView::Events DocView::draw()
{
    Events events;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, m_compact ? 0 : palette().surface);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    // Always with a scrollbar, so that the width does not depend on the height. A popup has
    // measured it.
    const bool scrolls = !m_compact || m_height > ImGui::GetContentRegionAvail().y + 0.5f;
    const bool visible = ImGui::BeginChild("page", {0, 0}, ImGuiChildFlags_None,
                                           scrolls ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (!visible)
    {
        ImGui::EndChild();
        return events;
    }
    const float width = ImGui::GetContentRegionAvail().x;
    const float view = ImGui::GetWindowHeight();
    if (!isLaidOut(width) || std::exchange(m_isNew, false))
    {
        if (!isLaidOut(width))
            layOut(width);
        m_isNew = false;
        // Reading goes on at the same place.
        const auto anchor = m_anchors.find(m_startAnchor);
        const bool atAnchor = !m_startAnchor.empty() && anchor != m_anchors.end();
        scrollTo(atAnchor ? anchor->second - px(8) : m_position > 0 ? lineOf(m_position) - px(4) : 0);
        if (atAnchor)
            m_position = textAt({0, anchor->second + px(4)});
        m_startAnchor.clear();
    }
    else if (m_marksChanged)
    {
        // Only colours: nothing moves.
        layOut(width);
    }
    else if (!std::exchange(m_scrolling, false))
    {
        const float scroll = ImGui::GetScrollY();
        const auto top = std::ranges::find_if(m_lines, [&](const Line& line) { return line.y + line.height / 2 >= scroll; });
        m_position = scroll < px(20) || top == m_lines.end() ? 0 : m_runs[top->firstRun].range.begin;
    }

    if (m_reveal)
    {
        m_selection = m_anchorUnit = *m_reveal;
        const float y = lineOf(m_reveal->begin);
        if (y < ImGui::GetScrollY() || y + units(24) > ImGui::GetScrollY() + view)
            ImGui::SetScrollY(std::max(0.0f, y - view * 0.3f));
        m_reveal.reset();
    }

    const ImVec2 origin = m_origin = ImGui::GetCursorScreenPos();
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse(io.MousePos.x - origin.x, io.MousePos.y - origin.y);

    // The whole page takes the mouse; buttons and scrollbars on it come later and win.
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("text", {std::max(width, 1.0f), std::max(m_height, view)});
    ImGui::PopItemFlag();
    const bool hovered = ImGui::IsItemHovered();
    const bool released = ImGui::IsItemDeactivated();
    const int link = hovered ? linkAt(mouse) : -1;
    m_hoveredName = hovered && !ImGui::IsMouseDragging(ImGuiMouseButton_Left) ? nameAt(mouse) : std::nullopt;
    if (ImGui::IsItemActivated())
    {
        m_focusedLink = -1;
        m_clicks = std::clamp(ImGui::GetMouseClickedCount(ImGuiMouseButton_Left), 1, 3);
        const std::uint32_t at = textAt(mouse);
        if (io.KeyShift && m_clicks == 1)
            m_anchorUnit = m_selection.empty() || at >= m_selection.begin ? Range{m_selection.begin, m_selection.begin} : Range{m_selection.end, m_selection.end};
        else
            m_anchorUnit = unitAt(at, m_clicks);
        select(at, m_clicks);
    }
    else if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    {
        select(textAt(mouse), m_clicks);
        const float top = ImGui::GetWindowPos().y;
        const float beyond = std::min(0.0f, io.MousePos.y - top) + std::max(0.0f, io.MousePos.y - top - view);
        if (beyond != 0)
            ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() + beyond * 0.3f));
    }
    if (link >= 0)
    {
        const std::string& address = m_document.links[static_cast<std::size_t>(link)];
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (!address.starts_with("doc:"))
            tooltip(address);
        const bool clicked = released && m_selection.empty();
        if (clicked || ImGui::IsMouseReleased(ImGuiMouseButton_Middle))
        {
            events.link = address;
            events.newTab = !clicked || io.KeyCtrl;
        }
    }
    else if (m_hoveredName && io.KeyCtrl)
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (released && m_selection.empty())
            events.definition = m_hoveredName;
    }
    else if (hovered && !m_lines.empty())
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    }
    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
    {
        m_menuLink = link;
        m_menuName = m_hoveredName;
        m_menuCode.reset();
        for (const CodeBlock& code : m_codes)
        {
            if (mouse.x >= code.min.x && mouse.x < code.max.x && mouse.y >= code.min.y && mouse.y < code.max.y)
                m_menuCode = code.range;
        }
        ImGui::OpenPopup("menu");
    }

    const float top = ImGui::GetScrollY();
    drawBoxes(origin, top, top + view);
    drawPictures(origin, top, top + view);
    drawLines(origin, top, top + view, link, io.KeyCtrl ? m_hoveredName : std::nullopt);
    drawRegions(origin);
    m_visibleCodes.clear();
    for (const CodeBlock& code : m_codes)
    {
        if (code.max.y >= top && code.min.y <= top + view)
            m_visibleCodes.push_back(code.range.begin);
    }
    if (!m_compact && (!io.MouseDown[0] || !ImGui::IsMouseDragging(ImGuiMouseButton_Left)))
        drawCodeButtons(origin, events);
    drawMenu(events);
    handleKeys(events, view);
    ImGui::EndChild();
    return events;
}

bool isSafeAddress(std::string_view address)
{
    const auto starts = [&](std::string_view scheme) {
        return address.size() > scheme.size() && std::ranges::equal(address.substr(0, scheme.size()), scheme, {}, [](char c) {
                   return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
               });
    };
    return (starts("https://") || starts("mailto:")) &&
           std::ranges::none_of(address, [](char c) { return static_cast<unsigned char>(c) <= ' ' || c == 0x7F; });
}

} // namespace b2op::ui
