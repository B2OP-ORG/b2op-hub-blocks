#include "blocks/PyText.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace b2op::blocks::py
{

namespace
{

bool isSpace(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

} // namespace

std::string quote(std::string_view text)
{
    std::string s;
    s.reserve(text.size() + 2);
    for (char c : text)
    {
        if (c == '\\')
            s += "\\\\";
        else if (c == '\n')
            s += "\\\n"; // Blockly writes a backslash and the line break itself
        else
            s += c;
    }
    char q = '\'';
    if (s.find('\'') != std::string::npos)
    {
        if (s.find('"') == std::string::npos)
            q = '"';
        else
        {
            std::string escaped;
            for (char c : s)
            {
                if (c == '\'')
                    escaped += "\\'";
                else
                    escaped += c;
            }
            s = std::move(escaped);
        }
    }
    return q + s + q;
}

std::string safeName(std::string_view name)
{
    if (name.empty())
        return "unnamed";
    // encodeURI(name.replace(/ /g, '_')).replace(/[^\w]/g, '_'): encodeURI keeps letters,
    // digits and ;,/?:@&=+$-_.!~*'()#, and writes everything else as %XX per UTF-8 byte.
    static constexpr std::string_view kept = ";,/?:@&=+$-_.!~*'()#";
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (char ch : name)
    {
        const auto c = static_cast<unsigned char>(ch == ' ' ? '_' : ch);
        if (isWord(static_cast<char>(c)) || (c < 0x80 && kept.find(static_cast<char>(c)) != std::string_view::npos))
            encoded += static_cast<char>(c);
        else
        {
            encoded += '%';
            encoded += hex[c >> 4];
            encoded += hex[c & 15];
        }
    }
    for (char& c : encoded)
        if (!isWord(c))
            c = '_';
    if (encoded[0] >= '0' && encoded[0] <= '9')
        encoded = "my_" + encoded;
    return encoded;
}

bool isNumber(std::string_view text)
{
    // /^\s*-?\d+(\.\d+)?\s*$/
    std::size_t i = 0;
    const auto digits = [&] {
        const std::size_t start = i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9')
            ++i;
        return i > start;
    };
    while (i < text.size() && isSpace(static_cast<unsigned char>(text[i])))
        ++i;
    if (i < text.size() && text[i] == '-')
        ++i;
    if (!digits())
        return false;
    if (i < text.size() && text[i] == '.')
    {
        ++i;
        if (!digits())
            return false;
    }
    while (i < text.size() && isSpace(static_cast<unsigned char>(text[i])))
        ++i;
    return i == text.size();
}

std::optional<double> parseInt(std::string_view text)
{
    std::size_t i = 0;
    while (i < text.size() && isSpace(static_cast<unsigned char>(text[i])))
        ++i;
    bool negative = false;
    if (i < text.size() && (text[i] == '-' || text[i] == '+'))
        negative = text[i++] == '-';
    double value = 0;
    const std::size_t start = i;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9')
        value = value * 10 + (text[i++] - '0');
    if (i == start)
        return std::nullopt;
    return negative ? -value : value;
}

std::string prefixLines(std::string_view text, std::string_view prefix)
{
    // prefix + text.replace(/(?!\n$)\n/g, '\n' + prefix)
    std::string out(prefix);
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        out += text[i];
        if (text[i] == '\n' && i + 1 < text.size())
            out += prefix;
    }
    return out;
}

int jsLength(std::string_view text)
{
    int n = 0;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        const int bytes = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        n += bytes == 4 ? 2 : 1;
        i += static_cast<std::size_t>(bytes);
    }
    return n;
}

std::string_view trim(std::string_view text)
{
    while (!text.empty() && isSpace(static_cast<unsigned char>(text.front())))
        text.remove_prefix(1);
    return trimEnd(text);
}

std::string_view trimEnd(std::string_view text)
{
    while (!text.empty() && isSpace(static_cast<unsigned char>(text.back())))
        text.remove_suffix(1);
    return text;
}

std::string lower(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

bool isWordText(std::string_view text)
{
    return !text.empty() && std::ranges::all_of(text, [](char c) { return isWord(c); });
}

// ── wrap ─────────────────────────────────────────────────────────────────────────────────────

namespace
{

double wrapScore(const std::vector<std::string>& words, const std::vector<int>& breaks, int limit)
{
    // breaks[i]: 1 = line break after word i, 0 = space, -1 = nothing (the last word).
    std::vector<double> lengths{0};
    std::vector<std::string> punctuation;
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        lengths.back() += jsLength(words[i]);
        const int b = i < breaks.size() ? breaks[i] : -1;
        if (b == 1)
        {
            lengths.push_back(0);
            punctuation.push_back(words[i].empty() ? std::string() : std::string(1, words[i].back()));
        }
        else if (b == 0)
            lengths.back() += 1;
    }
    const double maxLength = *std::ranges::max_element(lengths);
    double score = 0;
    for (std::size_t i = 0; i < lengths.size(); ++i)
    {
        score -= std::pow(std::abs(limit - lengths[i]), 1.5) * 2;
        score -= std::pow(maxLength - lengths[i], 1.5);
        if (i < punctuation.size())
        {
            // '.?!'.includes(c): also true for an empty string.
            const std::string& p = punctuation[i];
            if (p.empty() || std::string_view(".?!").find(p) != std::string_view::npos)
                score += limit / 3.0;
            else if (std::string_view(",;)]}").find(p) != std::string_view::npos)
                score += limit / 4.0;
        }
    }
    if (lengths.size() > 1 && lengths[lengths.size() - 1] <= lengths[lengths.size() - 2])
        score += 0.5;
    return score;
}

std::vector<int> wrapMutate(const std::vector<std::string>& words, std::vector<int> breaks, int limit)
{
    for (;;)
    {
        double best = wrapScore(words, breaks, limit);
        std::optional<std::vector<int>> bestBreaks;
        for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
        {
            if (breaks[i] == breaks[i + 1])
                continue;
            std::vector<int> mutated = breaks;
            mutated[i] = !mutated[i];
            mutated[i + 1] = !mutated[i + 1];
            const double score = wrapScore(words, mutated, limit);
            if (score > best)
            {
                best = score;
                bestBreaks = mutated;
            }
        }
        if (!bestBreaks)
            return breaks;
        breaks = std::move(*bestBreaks);
    }
}

std::string wrapToText(const std::vector<std::string>& words, const std::vector<int>& breaks)
{
    std::string out;
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        out += words[i];
        if (i < breaks.size())
            out += breaks[i] ? '\n' : ' ';
    }
    return out;
}

std::string wrapLine(std::string_view line, int limit)
{
    if (jsLength(line) <= limit)
        return std::string(line);
    std::vector<std::string> words;
    {
        const std::string_view t = trim(line);
        std::size_t i = 0;
        // ''.trim().split(/\s+/) gives one empty word.
        if (t.empty())
            words.emplace_back();
        while (i < t.size())
        {
            std::size_t j = i;
            while (j < t.size() && !isSpace(static_cast<unsigned char>(t[j])))
                ++j;
            words.emplace_back(t.substr(i, j - i));
            while (j < t.size() && isSpace(static_cast<unsigned char>(t[j])))
                ++j;
            i = j;
        }
    }
    for (const std::string& w : words)
        limit = std::max(limit, jsLength(w));
    double lastScore = 0;
    double score = -std::numeric_limits<double>::infinity();
    std::string text(line);
    std::string lastText;
    int lineCount = 1;
    do
    {
        lastScore = score;
        lastText = text;
        std::vector<int> breaks(words.size() - 1, 0);
        const double steps = static_cast<double>(words.size()) / lineCount;
        int inserted = 1;
        for (std::size_t i = 0; i + 1 < words.size(); ++i)
        {
            if (inserted < (static_cast<double>(i) + 1.5) / steps)
            {
                ++inserted;
                breaks[i] = 1;
            }
        }
        breaks = wrapMutate(words, breaks, limit);
        score = wrapScore(words, breaks, limit);
        text = wrapToText(words, breaks);
        ++lineCount;
    } while (score > lastScore);
    return lastText;
}

} // namespace

std::string wrap(std::string_view text, int limit)
{
    std::string out;
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t nl = text.find('\n', start);
        out += wrapLine(text.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start), limit);
        if (nl == std::string_view::npos)
            break;
        out += '\n';
        start = nl + 1;
    }
    return out;
}

} // namespace b2op::blocks::py
