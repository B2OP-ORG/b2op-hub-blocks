#include "docs/Search.h"

#include "Text.h"
#include "docs/Library.h"
#include "docs/Markdown.h"
#include "docs/Pages.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace b2op::docs
{

namespace
{

/// The letters from U+00C0 to U+017F without accents; '.' for those that stay.
constexpr std::string_view kPlain = "aaaaaaaceeeeiiii" // À
                                    "dnooooo.ouuuuy.s" // Ð
                                    "aaaaaaaceeeeiiii" // à
                                    "dnooooo.ouuuuy.y" // ð
                                    "aaaaaaccccccccdddd" // Ā
                                    "eeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkk" // Ē
                                    "llllllllllnnnnnnnnnoooooooorrrrrrsssssssstttttt" // Ĺ
                                    "uuuuuuuuuuuuwwyyyzzzzzzs"; // Ũ
static_assert(kPlain.size() == 0x180 - 0xC0);

constexpr bool isWordByte(char c)
{
    return isWord(c) || static_cast<unsigned char>(c) >= 0x80;
}

/// The words of a query, without what only decorates a name: "hub.exit()" → "hub.exit".
std::vector<std::string> wordsOf(std::string_view query)
{
    const std::string plain = folded(query);
    std::vector<std::string> words;
    for (std::size_t i = 0; i < plain.size();)
    {
        std::size_t end = i;
        while (end < plain.size() && !isSpace(plain[end]))
            ++end;
        std::string_view word = std::string_view(plain).substr(i, end - i);
        while (!word.empty() && !isWordByte(word.back()))
            word.remove_suffix(1);
        while (!word.empty() && !isWordByte(word.front()))
            word.remove_prefix(1);
        if (!word.empty())
            words.emplace_back(word);
        i = end + 1;
    }
    return words;
}

/// Where a word is in a text, at the start of a word there if possible.
std::pair<std::size_t, bool> locate(std::string_view text, std::string_view word)
{
    const std::size_t first = text.find(word);
    for (std::size_t at = first; at != std::string_view::npos; at = text.find(word, at + 1))
    {
        if (at == 0 || !isWordByte(text[at - 1]))
            return {at, true};
    }
    return {first, false};
}

bool isStart(std::string_view text, std::size_t i)
{
    return i >= text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80;
}

/// About a line of the text around a place.
std::string excerpt(std::string_view text, std::size_t around)
{
    constexpr std::size_t kBefore = 30;
    constexpr std::size_t kLength = 130;
    std::size_t begin = around > kBefore ? around - kBefore : 0;
    if (begin > 0)
    {
        const std::size_t space = text.find(' ', begin);
        begin = space < around ? space + 1 : around;
    }
    std::size_t end = std::min(text.size(), begin + kLength);
    if (end < text.size())
    {
        const std::size_t space = text.rfind(' ', end);
        if (space != std::string_view::npos && space > around)
            end = space;
        while (!isStart(text, end))
            --end;
    }
    return (begin > 0 ? "… " : "") + std::string(text.substr(begin, end - begin)) + (end < text.size() ? " …" : "");
}

/// Everything with text in these blocks, in one line.
void collect(const Block& block, std::string_view all, std::string& out)
{
    const std::string_view text = all.substr(block.range.begin, block.range.end - block.range.begin);
    bool space = !out.empty();
    for (const char c : text)
    {
        if (isSpace(c))
        {
            space = !out.empty();
            continue;
        }
        if (std::exchange(space, false))
            out += ' ';
        out += c;
    }
    for (const Block& child : block.children)
        collect(child, all, out);
}

/// Without its reference cards: those entries are found by themselves.
std::string withoutCards(std::string_view markdown)
{
    std::string out;
    for (const std::string_view line : base::split(markdown, '\n'))
    {
        if (!line.starts_with(":::"))
            out.append(line).append("\n");
    }
    return out;
}

} // namespace

std::string folded(std::string_view text, std::vector<std::size_t>* origins)
{
    std::string out;
    out.reserve(text.size());
    if (origins)
        origins->clear();
    const auto put = [&](char c, std::size_t from) {
        out += c;
        if (origins)
            origins->push_back(from);
    };
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const auto lead = static_cast<unsigned char>(text[i]);
        // U+00C0 to U+017F are two bytes from C3 80 to C5 BF.
        if (lead >= 0xC3 && lead <= 0xC5 && i + 1 < text.size() && !isStart(text, i + 1))
        {
            const std::size_t code = ((lead & 0x1FU) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3FU);
            if (const char plain = kPlain[code - 0xC0]; plain != '.')
                put(plain, i);
            else
            {
                put(text[i], i);
                put(text[i + 1], i);
            }
            ++i;
        }
        else
            put(text[i] >= 'A' && text[i] <= 'Z' ? static_cast<char>(text[i] - 'A' + 'a') : text[i], i);
    }
    return out;
}

SearchIndex::SearchIndex(const Content& content)
{
    for (const Guide& guide : content.guides)
    {
        const Document document = parseMarkdown(withoutCards(guide.markdown));
        SearchResult section{.page = "guide:" + guide.id, .label = guide.title, .guide = {}, .detail = {}, .isGuide = true};
        std::string text;
        bool first = true;
        for (const Block& block : document.blocks)
        {
            if (block.kind != Block::Kind::Heading)
            {
                collect(block, document.text, text);
                continue;
            }
            if (std::exchange(first, false))
                continue; // the title of the guide
            add(std::move(section), std::exchange(text, {}));
            std::string label;
            collect(block, document.text, label);
            section = {.page = "guide:" + guide.id + "#" + (block.anchors.empty() ? std::string() : block.anchors.back()),
                       .label = std::move(label),
                       .guide = guide.title,
                       .detail = {},
                       .isGuide = true};
        }
        add(std::move(section), std::move(text));
    }
    for (SearchHit& hit : content.reference->searchIndex())
        add({.page = std::move(hit.id), .label = std::move(hit.label), .guide = {}, .detail = hit.detail, .isGuide = false}, hit.detail);
}

void SearchIndex::add(SearchResult shown, std::string text)
{
    Entry entry{.shown = std::move(shown), .text = std::move(text), .foldedLabel = {}, .foldedGuide = {}, .foldedText = {}};
    entry.foldedLabel = folded(entry.shown.label);
    entry.foldedGuide = folded(entry.shown.guide);
    entry.foldedText = folded(entry.text);
    m_entries.push_back(std::move(entry));
}

std::vector<SearchResult> SearchIndex::find(std::string_view query, std::size_t limit) const
{
    const std::vector<std::string> words = wordsOf(query);
    if (words.empty())
        return {};
    const std::string whole = join(words, " ");
    std::vector<std::pair<int, const Entry*>> found;
    for (const Entry& entry : m_entries)
    {
        int score = 0;
        bool all = true;
        for (const std::string& word : words)
        {
            const auto [inLabel, labelStart] = locate(entry.foldedLabel, word);
            if (inLabel != std::string::npos)
                score += labelStart ? 40 : 25;
            else if (const auto [inText, textStart] = locate(entry.foldedText, word); inText != std::string::npos)
                score += textStart ? 10 : 4;
            else if (entry.foldedGuide.find(word) != std::string::npos)
                score += 6;
            else
            {
                all = false;
                break;
            }
        }
        if (!all)
            continue;
        // The whole name or title, or its last part: "on" for hub.lcd.on().
        std::string_view label = entry.foldedLabel;
        if (label.ends_with("()"))
            label.remove_suffix(2);
        const std::string_view last = entry.shown.isGuide ? label : label.substr(label.rfind('.') + 1);
        if (label == whole)
            score += 200;
        else if (last == whole)
            score += 100;
        else if (label.starts_with(whole) || last.starts_with(whole))
            score += 40;
        if (entry.shown.isGuide)
            score += entry.shown.guide.empty() ? 8 : 5;
        found.emplace_back(score, &entry);
    }
    std::ranges::stable_sort(found, std::ranges::greater(), [](const auto& f) { return f.first; });
    if (found.size() > limit)
        found.resize(limit);
    std::vector<SearchResult> results;
    for (const auto& [score, entry] : found)
    {
        SearchResult result = entry->shown;
        if (result.isGuide)
        {
            std::size_t at = std::string::npos;
            for (const std::string& word : words)
                at = std::min(at, locate(entry->foldedText, word).first);
            std::vector<std::size_t> origins;
            if (at != std::string::npos && at > 0)
            {
                folded(entry->text, &origins);
                at = origins[at];
            }
            result.detail = excerpt(entry->text, at == std::string::npos ? 0 : at);
        }
        results.push_back(std::move(result));
    }
    return results;
}

} // namespace b2op::docs
