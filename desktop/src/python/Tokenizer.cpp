#include "python/Tokenizer.h"

#include <algorithm>
#include <array>
#include <optional>

namespace b2op::python
{

namespace
{

constexpr std::array kTokenNames{
    std::string_view("text"),        std::string_view("identifier"),     std::string_view("keyword"),
    std::string_view("control"),     std::string_view("wordOperator"),   std::string_view("constant"),
    std::string_view("self"),        std::string_view("builtinFunction"), std::string_view("builtinType"),
    std::string_view("functionName"), std::string_view("className"),     std::string_view("decorator"),
    std::string_view("number"),      std::string_view("string"),         std::string_view("escape"),
    std::string_view("formatBrace"), std::string_view("comment"),        std::string_view("operator"),
    std::string_view("punctuation"), std::string_view("bracket"),
};
static_assert(kTokenNames.size() == kTokenCount);

template <std::size_t N>
bool contains(const std::array<std::string_view, N>& words, std::string_view word)
{
    return std::ranges::find(words, word) != words.end();
}

constexpr std::array<std::string_view, 21> kControl{
    "if",   "elif",   "else",  "for",   "while", "break", "continue", "return", "try",   "except", "finally",
    "raise", "with", "as",     "import", "from", "pass",  "yield",    "await",  "async", "assert",
};
constexpr std::array<std::string_view, 6> kKeywords{"def", "class", "lambda", "global", "nonlocal", "del"};
constexpr std::array<std::string_view, 5> kWordOperators{"and", "or", "not", "is", "in"};
constexpr std::array<std::string_view, 6> kConstants{"None", "True", "False", "Ellipsis", "NotImplemented", "__debug__"};
constexpr std::array<std::string_view, 49> kBuiltinFunctions{
    "abs",      "all",       "any",     "ascii",    "bin",      "breakpoint", "callable", "chr",
    "compile",  "delattr",   "dir",     "divmod",   "enumerate", "eval",      "exec",     "filter",
    "format",   "getattr",   "globals", "hasattr",  "hash",     "help",       "hex",      "id",
    "input",    "isinstance", "issubclass", "iter", "len",      "locals",     "map",      "max",
    "min",      "next",      "oct",     "open",     "ord",      "pow",        "print",    "repr",
    "reversed", "round",     "setattr", "sorted",   "sum",      "super",      "vars",     "zip",
    "__import__",
};
constexpr std::array<std::string_view, 47> kBuiltinTypes{
    "bool",          "bytearray",       "bytes",          "complex",          "dict",
    "float",         "frozenset",       "int",            "list",             "memoryview",
    "object",        "range",           "set",            "slice",            "str",
    "tuple",         "type",            "property",       "classmethod",      "staticmethod",
    "BaseException", "Exception",       "ArithmeticError", "AssertionError",  "AttributeError",
    "EOFError",      "GeneratorExit",   "ImportError",    "IndentationError", "IndexError",
    "KeyError",      "KeyboardInterrupt", "LookupError",  "MemoryError",      "NameError",
    "NotImplementedError", "OSError",   "OverflowError",  "RuntimeError",     "StopAsyncIteration",
    "StopIteration", "SyntaxError",     "SystemExit",     "TimeoutError",     "TypeError",
    "ValueError",    "ZeroDivisionError",
};

bool isSpace(char32_t c)
{
    return c == ' ' || c == '\t' || c == '\f' || c == '\v' || c == 0xA0 || c == 0x3000 || (c >= 0x2000 && c <= 0x200B);
}

bool isIdentStart(char32_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= 0x80 && !isSpace(c));
}

bool isIdentPart(char32_t c)
{
    return isIdentStart(c) || (c >= '0' && c <= '9');
}

bool isDigit(char32_t c)
{
    return c >= '0' && c <= '9';
}

bool isStringPrefix(std::string_view word)
{
    if (word.empty() || word.size() > 2)
        return false;
    std::string lower;
    for (const char c : word)
        lower += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    constexpr std::array<std::string_view, 13> kPrefixes{"r", "u", "b", "f", "t", "br", "rb", "fr", "rf", "tr", "rt", "ur"};
    return std::ranges::find(kPrefixes, lower) != kPrefixes.end();
}

/// The string a state stands for.
struct StringKind
{
    char32_t quote = '"';
    bool raw = false;
    bool format = false;
};

LineState encode(const StringKind& kind)
{
    return static_cast<LineState>(1 + (kind.quote == '"' ? 1 : 0) + (kind.raw ? 2 : 0) + (kind.format ? 4 : 0));
}

StringKind decode(LineState state)
{
    const int bits = state - 1;
    return {.quote = (bits & 1) ? U'"' : U'\'', .raw = (bits & 2) != 0, .format = (bits & 4) != 0};
}

class Lexer
{
  public:
    Lexer(std::u32string_view text, std::span<Token> out) : m_s(text), m_out(out) {}

    LineState run(LineState state)
    {
        std::fill(m_out.begin(), m_out.end(), Token::Text);
        std::size_t i = 0;
        if (state != 0 && state <= kMaxLineState)
        {
            const StringKind kind = decode(state);
            const std::optional<std::size_t> end = string(0, kind, true);
            if (!end)
                return state;
            i = *end;
        }
        LineState result = 0;
        code(i, false, &result);
        return result;
    }

  private:
    char32_t at(std::size_t i) const { return i < m_s.size() ? m_s[i] : 0; }

    void set(std::size_t from, std::size_t to, Token token)
    {
        for (std::size_t k = from; k < to && k < m_out.size(); ++k)
            m_out[k] = token;
    }

    std::size_t skipSpaces(std::size_t i) const
    {
        while (i < m_s.size() && isSpace(m_s[i]))
            ++i;
        return i;
    }

    std::string ascii(std::size_t from, std::size_t to) const
    {
        std::string word;
        for (std::size_t k = from; k < to; ++k)
        {
            if (m_s[k] >= 0x80)
                return {};
            word += static_cast<char>(m_s[k]);
        }
        return word;
    }

    /// Whether the line, without a comment at its end, ends with ':'.
    bool endsWithColon(std::size_t from) const
    {
        std::size_t end = m_s.size();
        for (std::size_t k = from; k < m_s.size(); ++k)
        {
            if (m_s[k] == '#')
            {
                end = k;
                break;
            }
        }
        while (end > from && isSpace(m_s[end - 1]))
            --end;
        return end > from && m_s[end - 1] == ':';
    }

    /// Code from `i`. In an f-string expression (`nested`) it stops before the '}', ':' or '!' that
    /// ends the expression. At the end of the line, `state` gets the state for the next one.
    std::size_t code(std::size_t i, bool nested, LineState* state)
    {
        int depth = 0;
        bool lineStart = !nested;
        std::string previous; // the keyword or operator before, for def/class and attributes
        while (i < m_s.size())
        {
            const char32_t c = m_s[i];
            if (isSpace(c))
            {
                ++i;
                continue;
            }
            if (nested && depth == 0 && (c == '}' || c == ':' || (c == '!' && at(i + 1) != '=')))
                return i;
            const bool first = lineStart;
            lineStart = false;

            if (c == '#')
            {
                if (nested)
                    return i; // not allowed there; let the string end
                set(i, m_s.size(), Token::Comment);
                return m_s.size();
            }
            if (c == '@' && first)
            {
                std::size_t k = skipSpaces(i + 1);
                while (k < m_s.size() && (isIdentPart(m_s[k]) || m_s[k] == '.'))
                    ++k;
                set(i, k, Token::Decorator);
                i = k;
                continue;
            }
            if (isDigit(c) || (c == '.' && isDigit(at(i + 1))))
            {
                i = number(i);
                previous.clear();
                continue;
            }
            if (c == '"' || c == '\'')
            {
                const std::optional<std::size_t> end = quoted(i, i, "", state, nested);
                if (!end)
                    return m_s.size();
                i = *end;
                previous.clear();
                continue;
            }
            if (isIdentStart(c))
            {
                std::size_t k = i;
                while (k < m_s.size() && isIdentPart(m_s[k]))
                    ++k;
                const std::string word = ascii(i, k);
                if ((at(k) == '"' || at(k) == '\'') && isStringPrefix(word))
                {
                    const std::optional<std::size_t> end = quoted(i, k, word, state, nested);
                    if (!end)
                        return m_s.size();
                    i = *end;
                    previous.clear();
                    continue;
                }
                set(i, k, identifier(word, k, previous, first));
                previous = word.empty() ? "?" : word;
                i = k;
                continue;
            }
            if (c == '(' || c == '[' || c == '{')
            {
                ++depth;
                set(i, i + 1, Token::Bracket);
                ++i;
                previous.clear();
                continue;
            }
            if (c == ')' || c == ']' || c == '}')
            {
                depth = std::max(0, depth - 1);
                set(i, i + 1, Token::Bracket);
                ++i;
                previous.clear();
                continue;
            }
            if (c == ',' || c == ';' || c == '.' || (c == ':' && at(i + 1) != '='))
            {
                set(i, i + 1, Token::Punctuation);
                previous = c == '.' ? "." : "";
                ++i;
                continue;
            }
            if (c == '\\')
            {
                ++i; // line continuation
                continue;
            }
            // Operators, also -> and :=.
            constexpr std::u32string_view kOperators = U"+-*/%@=<>!&|^~:";
            if (kOperators.find(c) != std::u32string_view::npos)
            {
                std::size_t k = i + 1;
                while (k < m_s.size() && kOperators.find(m_s[k]) != std::u32string_view::npos && k - i < 3)
                    ++k;
                set(i, k, Token::Operator);
                i = k;
                previous.clear();
                continue;
            }
            ++i; // anything else stays text
            previous.clear();
        }
        return i;
    }

    Token identifier(const std::string& word, std::size_t end, const std::string& previous, bool first) const
    {
        if (previous == "def")
            return Token::FunctionName;
        if (previous == "class")
            return Token::ClassName;
        const bool attribute = previous == ".";
        const bool called = at(skipSpaces(end)) == '(';
        if (!attribute && !word.empty())
        {
            if (contains(kControl, word))
                return Token::Control;
            if (contains(kKeywords, word))
                return Token::Keyword;
            if (contains(kWordOperators, word))
                return Token::WordOperator;
            if (contains(kConstants, word))
                return Token::Constant;
            if (word == "self" || word == "cls")
                return Token::Self;
            if (contains(kBuiltinTypes, word))
                return Token::BuiltinType;
            if (contains(kBuiltinFunctions, word))
                return Token::BuiltinFunction;
            // Soft keywords: only where they start a block.
            if (first && (word == "match" || word == "case") && endsWithColon(end))
                return Token::Control;
        }
        return called ? Token::FunctionName : Token::Identifier;
    }

    std::size_t number(std::size_t i)
    {
        std::size_t k = i;
        const char32_t base = at(i + 1) | 0x20;
        if (m_s[i] == '0' && (base == 'x' || base == 'o' || base == 'b'))
        {
            k = i + 2;
            while (k < m_s.size() && (isIdentPart(m_s[k])))
                ++k;
        }
        else
        {
            while (k < m_s.size() && (isDigit(m_s[k]) || m_s[k] == '_'))
                ++k;
            if (at(k) == '.')
            {
                ++k;
                while (k < m_s.size() && (isDigit(m_s[k]) || m_s[k] == '_'))
                    ++k;
            }
            if ((at(k) | 0x20) == 'e' && (isDigit(at(k + 1)) || ((at(k + 1) == '+' || at(k + 1) == '-') && isDigit(at(k + 2)))))
            {
                k += 2;
                while (k < m_s.size() && isDigit(m_s[k]))
                    ++k;
            }
            if ((at(k) | 0x20) == 'j')
                ++k;
        }
        set(i, k, Token::Number);
        return k;
    }

    /// A string whose prefix starts at `from` and whose quote is at `quote`. Returns where it
    /// ends, or nothing when it goes on in the next line (then `state` is set).
    std::optional<std::size_t> quoted(std::size_t from, std::size_t quote, std::string_view prefix, LineState* state,
                                      bool nested)
    {
        StringKind kind{.quote = m_s[quote]};
        for (const char p : prefix)
        {
            const char lower = static_cast<char>(p | 0x20);
            kind.raw = kind.raw || lower == 'r';
            kind.format = kind.format || lower == 'f' || lower == 't';
        }
        set(from, quote, Token::Keyword);
        const bool triple = at(quote + 1) == kind.quote && at(quote + 2) == kind.quote;
        const std::size_t open = triple ? 3 : 1;
        set(quote, quote + open, Token::String);
        const std::optional<std::size_t> end = string(quote + open, kind, triple);
        if (!end && triple && !nested && state)
            *state = encode(kind);
        if (!end)
            return triple ? std::nullopt : std::optional<std::size_t>(m_s.size());
        return end;
    }

    /// The inside of a string from `i`, up to and with its closing quotes. Nothing if it does
    /// not end in this line.
    std::optional<std::size_t> string(std::size_t i, const StringKind& kind, bool triple)
    {
        while (i < m_s.size())
        {
            const char32_t c = m_s[i];
            if (c == kind.quote && (!triple || (at(i + 1) == kind.quote && at(i + 2) == kind.quote)))
            {
                const std::size_t close = triple ? 3 : 1;
                set(i, i + close, Token::String);
                return i + close;
            }
            if (c == '\\')
            {
                if (kind.raw)
                {
                    set(i, std::min(i + 2, m_s.size()), Token::String);
                    i += 2;
                    continue;
                }
                const std::size_t end = escape(i);
                set(i, end, Token::Escape);
                i = end;
                continue;
            }
            if (kind.format && (c == '{' || c == '}'))
            {
                if (at(i + 1) == c)
                {
                    set(i, i + 2, Token::Escape);
                    i += 2;
                    continue;
                }
                if (c == '{')
                {
                    i = expression(i, kind, triple);
                    continue;
                }
            }
            set(i, i + 1, Token::String);
            ++i;
        }
        return std::nullopt;
    }

    std::size_t escape(std::size_t i) const
    {
        const char32_t c = at(i + 1);
        std::size_t length = 2;
        if (c == 'x')
            length = 4;
        else if (c == 'u')
            length = 6;
        else if (c == 'U')
            length = 10;
        else if (c >= '0' && c <= '7')
        {
            length = 2;
            while (length < 4 && at(i + length) >= '0' && at(i + length) <= '7')
                ++length;
        }
        else if (c == 'N' && at(i + 2) == '{')
        {
            std::size_t k = i + 3;
            while (k < m_s.size() && m_s[k] != '}')
                ++k;
            length = k + 1 - i;
        }
        return std::min(i + length, m_s.size());
    }

    /// An f-string's `{expression!r:format}` from its '{'. Returns the index after it.
    std::size_t expression(std::size_t i, const StringKind& kind, bool triple)
    {
        set(i, i + 1, Token::FormatBrace);
        std::size_t k = code(i + 1, true, nullptr);
        if (at(k) == '!')
        {
            set(k, std::min(k + 2, m_s.size()), Token::Operator);
            k = std::min(k + 2, m_s.size());
        }
        if (at(k) == ':')
        {
            set(k, k + 1, Token::FormatBrace);
            ++k;
            while (k < m_s.size() && m_s[k] != '}')
            {
                if (m_s[k] == kind.quote && (!triple || (at(k + 1) == kind.quote && at(k + 2) == kind.quote)))
                    return k; // the string ends; the expression never closed
                if (m_s[k] == '{')
                {
                    k = expression(k, kind, triple);
                    continue;
                }
                set(k, k + 1, Token::String);
                ++k;
            }
        }
        if (at(k) == '}')
        {
            set(k, k + 1, Token::FormatBrace);
            ++k;
        }
        return k;
    }

    std::u32string_view m_s;
    std::span<Token> m_out;
};

} // namespace

std::string_view tokenName(Token token)
{
    return kTokenNames[static_cast<std::size_t>(token)];
}

LineState tokenizeLine(std::u32string_view line, LineState state, std::span<Token> tokens)
{
    Lexer lexer(line, tokens.first(std::min(tokens.size(), line.size())));
    return lexer.run(state);
}

std::u32string toCodePoints(std::string_view s)
{
    std::u32string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();)
    {
        const auto b = static_cast<unsigned char>(s[i]);
        int length = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 0;
        if (length == 0 || i + static_cast<std::size_t>(length) > s.size())
        {
            out += U'�';
            ++i;
            continue;
        }
        char32_t c = length == 1 ? b : b & (0x7F >> length);
        bool ok = true;
        for (int k = 1; k < length; ++k)
        {
            const auto n = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
            if ((n >> 6) != 2)
            {
                ok = false;
                break;
            }
            c = (c << 6) | (n & 0x3F);
        }
        if (!ok)
        {
            out += U'�';
            ++i;
            continue;
        }
        out += c;
        i += static_cast<std::size_t>(length);
    }
    return out;
}

std::vector<Span> tokenize(std::string_view utf8)
{
    std::vector<Span> spans;
    LineState state = 0;
    std::uint32_t lineNumber = 0;
    std::size_t start = 0;
    while (start <= utf8.size())
    {
        std::size_t end = utf8.find('\n', start);
        if (end == std::string_view::npos)
            end = utf8.size();
        std::string_view text = utf8.substr(start, end - start);
        if (!text.empty() && text.back() == '\r')
            text.remove_suffix(1);
        const std::u32string line = toCodePoints(text);
        std::vector<Token> tokens(line.size());
        state = tokenizeLine(line, state, tokens);
        for (std::size_t i = 0; i < line.size();)
        {
            std::size_t k = i;
            while (k < line.size() && tokens[k] == tokens[i])
                ++k;
            const bool blank = std::all_of(line.begin() + static_cast<std::ptrdiff_t>(i),
                                           line.begin() + static_cast<std::ptrdiff_t>(k), isSpace);
            if (!(blank && tokens[i] == Token::Text))
                spans.push_back({lineNumber, static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(k - i), tokens[i]});
            i = k;
        }
        ++lineNumber;
        if (end == utf8.size())
            break;
        start = end + 1;
    }
    return spans;
}

} // namespace b2op::python
