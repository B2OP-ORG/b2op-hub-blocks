#include "python/Parser.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace b2op::python
{

namespace
{

const std::set<std::string, std::less<>> kKeywords = {
    "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif",
    "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or",
    "pass", "raise", "return", "try", "while", "with", "yield",
};

bool isNameStart(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c >= 0x80;
}

bool isNameChar(unsigned char c)
{
    return isNameStart(c) || (c >= '0' && c <= '9');
}

bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

void appendUtf8(std::string& out, unsigned code)
{
    if (code < 0x80)
        out += static_cast<char>(code);
    else if (code < 0x800)
    {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

unsigned parseHex(std::string_view text)
{
    unsigned v = 0;
    std::size_t i = 0;
    for (; i < text.size(); ++i)
    {
        const char c = text[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0)
            break;
        v = v * 16 + static_cast<unsigned>(d);
    }
    return i == 0 ? 0 : v; // String.fromCharCode(NaN) is "\0"
}

std::string decodeString(std::string_view body, bool raw)
{
    if (raw)
        return std::string(body);
    std::string out;
    for (std::size_t i = 0; i < body.size(); ++i)
    {
        const char c = body[i];
        if (c != '\\' || i + 1 >= body.size())
        {
            out += c;
            continue;
        }
        const char e = body[++i];
        switch (e)
        {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case '0': out += '\0'; break;
        case '\\': out += '\\'; break;
        case '\'': out += '\''; break;
        case '"': out += '"'; break;
        case '\n': break;
        case 'x':
            appendUtf8(out, parseHex(body.substr(i + 1, 2)));
            i += 2;
            break;
        case 'u':
            appendUtf8(out, parseHex(body.substr(i + 1, 4)));
            i += 4;
            break;
        default:
            out += '\\';
            out += e;
        }
    }
    return out;
}

/// The length of a number literal at the start of `s` (the web app's regular expression).
std::size_t numberLength(std::string_view s)
{
    const auto run = [&](std::size_t i, auto pred) {
        while (i < s.size() && pred(s[i]))
            ++i;
        return i;
    };
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X' || s[1] == 'b' || s[1] == 'B' || s[1] == 'o' || s[1] == 'O'))
    {
        const char k = static_cast<char>(s[1] | 0x20);
        const std::size_t end = run(2, [k](char c) {
            if (c == '_')
                return true;
            if (k == 'x')
                return std::isxdigit(static_cast<unsigned char>(c)) != 0;
            if (k == 'b')
                return c == '0' || c == '1';
            return c >= '0' && c <= '7';
        });
        if (end > 2)
            return end;
        // Falls back to the decimal form below ("0").
    }
    std::size_t i = 0;
    if (isDigit(s[0]))
    {
        i = run(1, [](char c) { return isDigit(c) || c == '_'; });
        if (i < s.size() && s[i] == '.')
            i = run(i + 1, [](char c) { return isDigit(c) || c == '_'; });
    }
    else if (s[0] == '.' && s.size() > 1 && isDigit(s[1]))
        i = run(2, [](char c) { return isDigit(c) || c == '_'; });
    else
        return 1;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E'))
    {
        std::size_t j = i + 1;
        if (j < s.size() && (s[j] == '+' || s[j] == '-'))
            ++j;
        const std::size_t k = run(j, isDigit);
        if (k > j)
            i = k;
    }
    if (i < s.size() && (s[i] == 'j' || s[i] == 'J'))
        ++i;
    return i;
}

void finishTokens(std::vector<Tok>& toks, std::size_t n, std::vector<int>& indents)
{
    if (!toks.empty() && toks.back().type != TokType::Newline && toks.back().type != TokType::Dedent && toks.back().type != TokType::Comment)
        toks.push_back({TokType::Newline, "", n, n});
    while (indents.size() > 1)
    {
        indents.pop_back();
        toks.push_back({TokType::Dedent, "", n, n});
    }
    toks.push_back({TokType::Eof, "", n, n});
}

} // namespace

std::vector<Tok> lexPython(std::string_view src)
{
    static const std::vector<std::string_view> ops3 = {"**=", "//=", ">>=", "<<=", "...", "!=="};
    static const std::vector<std::string_view> ops2 = {"**", "//", "==", "!=", "<=", ">=", "<<", ">>", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "@=", "->", ":="};
    static constexpr std::string_view ops1 = "+-*/%@<>=()[]{},:.;&|^~!";
    std::vector<Tok> toks;
    std::vector<int> indents{0};
    std::size_t i = 0;
    int depth = 0;
    bool atLineStart = true;
    const std::size_t n = src.size();
    while (i < n)
    {
        if (atLineStart && depth == 0)
        {
            int col = 0;
            std::size_t j = i;
            while (j < n && (src[j] == ' ' || src[j] == '\t'))
            {
                col += src[j] == '\t' ? 8 - (col % 8) : 1;
                ++j;
            }
            if (j >= n)
            {
                i = j;
                break;
            }
            if (src[j] == '\n' || src[j] == '\r')
            {
                i = j + 1;
                if (src[j] == '\r' && i < n && src[i] == '\n')
                    ++i;
                continue;
            }
            if (src[j] == '#')
            {
                std::size_t k = j;
                while (k < n && src[k] != '\n')
                    ++k;
                std::string value(src.substr(j, k - j));
                if (!value.empty() && value.back() == '\r')
                    value.pop_back();
                Tok t{TokType::Comment, std::move(value), j, k};
                t.own = true;
                t.col = col;
                toks.push_back(std::move(t));
                i = k + 1;
                continue;
            }
            if (col > indents.back())
            {
                indents.push_back(col);
                Tok t{TokType::Indent, "", j, j};
                t.col = col;
                toks.push_back(t);
            }
            else
            {
                while (col < indents.back())
                {
                    indents.pop_back();
                    Tok t{TokType::Dedent, "", j, j};
                    t.col = col;
                    toks.push_back(t);
                }
                if (col != indents.back())
                    toks.push_back({TokType::Error, "indent", j, j});
            }
            i = j;
            atLineStart = false;
        }
        const char c = src[i];
        if (c == ' ' || c == '\t' || c == '\f')
        {
            ++i;
            continue;
        }
        if (c == '\r' || c == '\n')
        {
            const std::size_t start = i;
            i += c == '\r' && i + 1 < n && src[i + 1] == '\n' ? 2 : 1;
            if (depth == 0)
            {
                toks.push_back({TokType::Newline, "", start, start});
                atLineStart = true;
            }
            continue;
        }
        if (c == '\\' && i + 1 < n && (src[i + 1] == '\n' || src[i + 1] == '\r'))
        {
            i += src[i + 1] == '\r' && i + 2 < n && src[i + 2] == '\n' ? 3 : 2;
            continue;
        }
        if (c == '#')
        {
            std::size_t k = i;
            while (k < n && src[k] != '\n' && src[k] != '\r')
                ++k;
            toks.push_back({TokType::Comment, std::string(src.substr(i, k - i)), i, k});
            i = k;
            continue;
        }
        // Strings with an optional prefix: /^([rRbBuUfF]{0,2})('''|"""|'|")/
        {
            std::size_t p = i;
            while (p < n && p - i < 2 && std::string_view("rRbBuUfF").find(src[p]) != std::string_view::npos)
                ++p;
            // The regular expression backtracks: try the longest prefix first.
            for (std::size_t plen = p - i + 1; plen-- > 0;)
            {
                const std::size_t q0 = i + plen;
                if (q0 >= n || (src[q0] != '\'' && src[q0] != '"'))
                    continue;
                std::string prefix(src.substr(i, plen));
                for (char& ch : prefix)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                static const std::set<std::string, std::less<>> prefixes = {"", "r", "b", "u", "f", "rb", "br", "fr", "rf"};
                if (!prefixes.contains(prefix))
                    break;
                const std::string q = src.substr(q0, 3) == "'''" ? "'''" : src.substr(q0, 3) == "\"\"\"" ? "\"\"\"" : std::string(1, src[q0]);
                std::size_t j = q0 + q.size();
                bool closed = false;
                while (j < n)
                {
                    if (src[j] == '\\')
                    {
                        j += 2;
                        continue;
                    }
                    if (src.substr(j, q.size()) == q)
                    {
                        closed = true;
                        break;
                    }
                    if (q.size() == 1 && (src[j] == '\n' || src[j] == '\r'))
                        break;
                    ++j;
                }
                if (!closed)
                {
                    toks.push_back({TokType::Error, "string", i, n});
                    finishTokens(toks, n, indents);
                    return toks;
                }
                const std::string_view body = src.substr(q0 + q.size(), j - q0 - q.size());
                const bool opaque = prefix.find('f') != std::string::npos || prefix.find('b') != std::string::npos;
                Tok t{TokType::String, std::string(src.substr(i, j + q.size() - i)), i, j + q.size()};
                if (!opaque)
                    t.str = decodeString(body, prefix.find('r') != std::string::npos);
                toks.push_back(std::move(t));
                i = j + q.size();
                goto next;
            }
        }
        if (isNameStart(static_cast<unsigned char>(c)))
        {
            std::size_t j = i + 1;
            while (j < n && isNameChar(static_cast<unsigned char>(src[j])))
                ++j;
            toks.push_back({TokType::Name, std::string(src.substr(i, j - i)), i, j});
            i = j;
            continue;
        }
        if (isDigit(c) || (c == '.' && i + 1 < n && isDigit(src[i + 1])))
        {
            const std::size_t len = numberLength(src.substr(i));
            toks.push_back({TokType::Number, std::string(src.substr(i, len)), i, i + len});
            i += len;
            continue;
        }
        {
            std::string op;
            const std::string_view three = src.substr(i, 3);
            const std::string_view two = src.substr(i, 2);
            if (std::ranges::find(ops3, three) != ops3.end())
                op = three;
            else if (std::ranges::find(ops2, two) != ops2.end())
                op = two;
            else if (ops1.find(c) != std::string_view::npos)
                op = std::string(1, c);
            if (op.empty())
            {
                toks.push_back({TokType::Error, std::string(1, c), i, i + 1});
                ++i;
                continue;
            }
            if (op == "(" || op == "[" || op == "{")
                ++depth;
            else if (op == ")" || op == "]" || op == "}")
                depth = std::max(0, depth - 1);
            toks.push_back({TokType::Op, op, i, i + op.size()});
            i += op.size();
        }
    next:;
    }
    finishTokens(toks, n, indents);
    return toks;
}

namespace
{

struct ParseError : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

std::string commentText(std::string_view raw)
{
    // raw.replace(/^#\s?/, "").replace(/\s+$/, "")
    if (!raw.empty() && raw[0] == '#')
    {
        raw.remove_prefix(1);
        if (!raw.empty() && (raw[0] == ' ' || raw[0] == '\t' || raw[0] == '\r' || raw[0] == '\n' || raw[0] == '\f' || raw[0] == '\v'))
            raw.remove_prefix(1);
    }
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back())))
        raw.remove_suffix(1);
    return std::string(raw);
}

ExprPtr node(ExprKind kind, std::size_t start, std::size_t end)
{
    auto e = std::make_shared<Expr>();
    e->kind = kind;
    e->start = start;
    e->end = end;
    return e;
}

StmtPtr stmt(StmtKind kind, std::size_t start, int indent, std::vector<std::string> comments)
{
    auto s = std::make_shared<Stmt>();
    s->kind = kind;
    s->start = start;
    s->indent = indent;
    s->comments = std::move(comments);
    return s;
}

struct Pending
{
    std::string text;
    int col = 0;
};

class Parser
{
  public:
    explicit Parser(std::string src) : m_src(std::move(src)), m_toks(lexPython(m_src)) {}

    Module parseModule()
    {
        Module m;
        m.body = parseStatements(true);
        m.source = m_src;
        return m;
    }

  private:
    // ── tokens ──
    const Tok& at(std::size_t p) const { return p < m_toks.size() ? m_toks[p] : m_toks.back(); }
    const Tok& peek(int o = 0) const
    {
        std::size_t p = m_pos;
        int k = o;
        for (;;)
        {
            const Tok& t = at(p);
            if (t.type == TokType::Comment)
            {
                ++p;
                continue;
            }
            if (k == 0)
                return t;
            --k;
            ++p;
        }
    }
    const Tok& next()
    {
        skipComments();
        const Tok& t = at(m_pos);
        if (t.type != TokType::Eof)
            ++m_pos;
        return t;
    }
    void skipComments()
    {
        while (m_pos < m_toks.size() && m_toks[m_pos].type == TokType::Comment)
        {
            const Tok& t = m_toks[m_pos++];
            if (t.own)
                m_pending.push_back({commentText(t.value), t.col});
            else
                m_dropped = true;
        }
    }
    std::vector<std::string> takePending()
    {
        std::vector<std::string> out;
        for (const Pending& p : m_pending)
            out.push_back(p.text);
        m_pending.clear();
        return out;
    }
    bool isOp(std::string_view v, int o = 0) const
    {
        const Tok& t = peek(o);
        return t.type == TokType::Op && t.value == v;
    }
    bool isKw(std::string_view v, int o = 0) const
    {
        const Tok& t = peek(o);
        return t.type == TokType::Name && t.value == v;
    }
    bool eatOp(std::string_view v)
    {
        if (!isOp(v))
            return false;
        next();
        return true;
    }
    bool eatKw(std::string_view v)
    {
        if (!isKw(v))
            return false;
        next();
        return true;
    }
    const Tok& expectOp(std::string_view v)
    {
        if (!isOp(v))
            throw ParseError("expected " + std::string(v));
        return next();
    }
    const Tok& expectKw(std::string_view v)
    {
        if (!isKw(v))
            throw ParseError("expected " + std::string(v));
        return next();
    }
    const Tok& expectName()
    {
        const Tok& t = peek();
        if (t.type != TokType::Name || kKeywords.contains(t.value))
            throw ParseError("expected name");
        return next();
    }
    std::size_t prevEnd() const
    {
        for (std::size_t p = m_pos; p-- > 0;)
        {
            const Tok& t = m_toks[p];
            if (t.type != TokType::Comment && t.type != TokType::Newline && t.type != TokType::Indent && t.type != TokType::Dedent)
                return t.end;
        }
        return 0;
    }

    // ── statements ──
    std::vector<StmtPtr> parseStatements(bool top)
    {
        std::vector<StmtPtr> out;
        int blockIndent = -1;
        for (;;)
        {
            skipComments();
            const Tok& t = at(m_pos);
            if (t.type == TokType::Eof || (!top && t.type == TokType::Dedent))
                break;
            if (t.type == TokType::Newline)
            {
                ++m_pos;
                continue;
            }
            if (t.type == TokType::Dedent || t.type == TokType::Indent)
            {
                out.push_back(rawFrom(m_pos));
                continue;
            }
            StmtPtr st = parseStatement();
            if (blockIndent < 0)
                blockIndent = st->indent;
            out.push_back(st);
        }
        std::vector<Pending> keep;
        std::vector<Pending> rest;
        for (const Pending& c : m_pending)
            (top || (c.col >= blockIndent && blockIndent >= 0) ? keep : rest).push_back(c);
        if (!keep.empty())
        {
            const std::size_t where = at(m_pos).start;
            StmtPtr c = stmt(StmtKind::Comment, where, std::max(blockIndent, 0), {});
            c->end = where;
            for (const Pending& p : keep)
                c->comments.push_back(p.text);
            out.push_back(c);
            m_pending = rest;
        }
        return out;
    }

    StmtPtr parseStatement()
    {
        const std::size_t startPos = m_pos;
        std::vector<std::string> comments = takePending();
        const Tok& first = at(m_pos);
        const int indent = lineIndent(first.start);
        const bool outerDropped = m_dropped;
        m_dropped = false;
        try
        {
            StmtPtr s = parseStatementInner(first.start, indent, comments);
            if (!m_dropped)
            {
                m_dropped = outerDropped;
                return s;
            }
        }
        catch (const ParseError&)
        {
        }
        m_dropped = outerDropped;
        m_pending.clear();
        StmtPtr raw = rawFrom(startPos);
        raw->comments = comments;
        return raw;
    }

    int lineIndent(std::size_t offset) const
    {
        const std::size_t nl = offset == 0 ? std::string::npos : m_src.rfind('\n', offset - 1);
        const std::size_t ls = nl == std::string::npos ? 0 : nl + 1;
        int col = 0;
        for (std::size_t k = ls; k < offset; ++k)
            col += m_src[k] == '\t' ? 8 - (col % 8) : 1;
        return col;
    }

    StmtPtr rawFrom(std::size_t p)
    {
        m_pos = p;
        const Tok startTok = at(p);
        const int indent = lineIndent(startTok.start);
        int level = 0;
        std::size_t end = startTok.end;
        std::vector<int> blockCols;
        std::vector<Tok> tail;
        const auto flush = [&] {
            for (const Tok& c : tail)
                end = std::max(end, c.end);
            tail.clear();
        };
        for (;;)
        {
            const Tok& t = at(m_pos);
            if (t.type == TokType::Eof)
                break;
            if (t.type == TokType::Indent)
            {
                ++level;
                blockCols.push_back(t.col);
                ++m_pos;
                continue;
            }
            if (t.type == TokType::Dedent)
            {
                if (level == 0)
                    break;
                --level;
                blockCols.pop_back();
                ++m_pos;
                if (level == 0 && at(m_pos).type != TokType::Indent)
                    break;
                continue;
            }
            ++m_pos;
            if (t.type == TokType::Newline)
            {
                if (level == 0)
                {
                    std::size_t q = m_pos;
                    while (q < m_toks.size() && m_toks[q].type == TokType::Comment)
                        ++q;
                    if (at(q).type != TokType::Indent)
                        break;
                    for (; m_pos < q; ++m_pos)
                        end = std::max(end, m_toks[m_pos].end);
                }
                continue;
            }
            if (t.type == TokType::Comment && t.own && level > 0 && t.col < blockCols.back())
            {
                tail.push_back(t);
                continue;
            }
            flush();
            end = std::max(end, t.end);
        }
        for (const Tok& c : tail)
            m_pending.push_back({commentText(c.value), c.col});
        StmtPtr s = stmt(StmtKind::Raw, startTok.start, indent, {});
        s->end = end;
        // `break` / `continue` in it that may leave an enclosing loop: a rough check.
        const std::string_view text = std::string_view(m_src).substr(startTok.start, end - startTok.start);
        const auto hasWord = [&](std::string_view w) {
            for (std::size_t a = text.find(w); a != std::string_view::npos; a = text.find(w, a + 1))
            {
                const bool before = a == 0 || !isNameChar(static_cast<unsigned char>(text[a - 1])) || static_cast<unsigned char>(text[a - 1]) >= 0x80;
                const bool after = a + w.size() >= text.size() || !isNameChar(static_cast<unsigned char>(text[a + w.size()])) ||
                                   static_cast<unsigned char>(text[a + w.size()]) >= 0x80;
                if (before && after)
                    return true;
            }
            return false;
        };
        std::size_t lead = 0;
        while (lead < text.size() && std::isspace(static_cast<unsigned char>(text[lead])))
            ++lead;
        const std::string_view head = text.substr(lead);
        bool opensLoop = false;
        for (std::string_view kw : {"for", "while", "def", "class"})
            if (head.starts_with(kw) && (head.size() == kw.size() || !isNameChar(static_cast<unsigned char>(head[kw.size()])) ||
                                         static_cast<unsigned char>(head[kw.size()]) >= 0x80))
                opensLoop = true;
        s->exits = (hasWord("break") || hasWord("continue")) && !opensLoop;
        return s;
    }

    std::optional<std::string> takeTrailing()
    {
        const Tok& t = at(m_pos);
        if (t.type == TokType::Comment && !t.own)
        {
            ++m_pos;
            return commentText(t.value);
        }
        return std::nullopt;
    }

    std::optional<std::string> endSimple()
    {
        if (isOp(";"))
            throw ParseError("multiple statements on one line");
        std::optional<std::string> trailing = takeTrailing();
        const Tok& t = at(m_pos);
        if (t.type == TokType::Newline)
        {
            ++m_pos;
            return trailing;
        }
        if (t.type == TokType::Eof || t.type == TokType::Dedent)
            return trailing;
        throw ParseError("expected end of line");
    }

    struct Block
    {
        std::vector<StmtPtr> body;
        std::optional<std::string> trailing;
    };

    Block parseBlock()
    {
        expectOp(":");
        Block b;
        b.trailing = takeTrailing();
        if (at(m_pos).type != TokType::Newline)
            throw ParseError("one-line block");
        ++m_pos;
        skipCommentsInto();
        if (at(m_pos).type != TokType::Indent)
            throw ParseError("expected indent");
        ++m_pos;
        b.body = parseStatements(false);
        if (at(m_pos).type == TokType::Dedent)
            ++m_pos;
        return b;
    }

    StmtPtr finished(StmtPtr s)
    {
        s->end = prevEnd();
        return s;
    }

    StmtPtr simple(StmtPtr s)
    {
        s->end = prevEnd();
        s->trailing = endSimple();
        return s;
    }

    StmtPtr parseStatementInner(std::size_t start, int indent, const std::vector<std::string>& comments)
    {
        const Tok t = peek();
        if (t.type == TokType::Op && t.value == "@")
        {
            std::vector<ExprPtr> decorators;
            while (eatOp("@"))
            {
                decorators.push_back(parseExpr());
                endSimple();
            }
            StmtPtr fn = parseStatementInner(peek().start, indent, {});
            if (fn->kind != StmtKind::FunctionDef)
                throw ParseError("decorated non-function");
            fn->start = start;
            fn->comments = comments;
            fn->decorators = decorators;
            return fn;
        }
        if (t.type == TokType::Name)
        {
            const std::string& v = t.value;
            if (v == "if")
                return parseIf(start, indent, comments, false);
            if (v == "while")
            {
                next();
                StmtPtr s = stmt(StmtKind::While, start, indent, comments);
                s->test = parseNamedExpr();
                Block b = parseBlock();
                s->body = std::move(b.body);
                s->trailing = b.trailing;
                s->orelse = parseElse(std::nullopt);
                return finished(s);
            }
            if (v == "for")
            {
                next();
                StmtPtr s = stmt(StmtKind::For, start, indent, comments);
                s->target = parseTargetList();
                expectKw("in");
                s->iter = parseExprList();
                Block b = parseBlock();
                s->body = std::move(b.body);
                s->trailing = b.trailing;
                s->orelse = parseElse(std::nullopt);
                return finished(s);
            }
            if (v == "def")
            {
                next();
                StmtPtr s = stmt(StmtKind::FunctionDef, start, indent, comments);
                s->name = expectName().value;
                expectOp("(");
                while (!isOp(")"))
                {
                    s->params.push_back(expectName().value);
                    if (isOp("=") || isOp(":"))
                        throw ParseError("param default / annotation");
                    if (!eatOp(","))
                        break;
                }
                expectOp(")");
                if (isOp("->"))
                    throw ParseError("return annotation");
                Block b = parseBlock();
                s->body = std::move(b.body);
                s->trailing = b.trailing;
                return finished(s);
            }
            if (v == "return")
            {
                next();
                StmtPtr s = stmt(StmtKind::Return, start, indent, comments);
                if (!atLineEnd())
                    s->value = parseExprList();
                return simple(s);
            }
            if (v == "pass" || v == "break" || v == "continue")
            {
                next();
                return simple(stmt(v == "pass" ? StmtKind::Pass : v == "break" ? StmtKind::Break : StmtKind::Continue, start, indent, comments));
            }
            if (v == "global")
            {
                next();
                StmtPtr s = stmt(StmtKind::Global, start, indent, comments);
                s->names.push_back(expectName().value);
                while (eatOp(","))
                    s->names.push_back(expectName().value);
                return simple(s);
            }
            if (v == "import")
            {
                next();
                StmtPtr s = stmt(StmtKind::Import, start, indent, comments);
                do
                {
                    std::string name = expectName().value;
                    while (eatOp("."))
                        name += "." + expectName().value;
                    Alias a{name, std::nullopt};
                    if (eatKw("as"))
                        a.asname = expectName().value;
                    s->aliases.push_back(a);
                } while (eatOp(","));
                return simple(s);
            }
            if (v == "from")
            {
                next();
                StmtPtr s = stmt(StmtKind::ImportFrom, start, indent, comments);
                std::string module;
                while (isOp(".") || isOp("..."))
                    module += next().value;
                if (!isKw("import"))
                {
                    module += expectName().value;
                    while (eatOp("."))
                        module += "." + expectName().value;
                }
                s->module = module;
                expectKw("import");
                if (eatOp("*"))
                    s->aliases.push_back({"*", std::nullopt});
                else
                {
                    const bool paren = eatOp("(");
                    do
                    {
                        if (paren && isOp(")"))
                            break;
                        Alias a{expectName().value, std::nullopt};
                        if (eatKw("as"))
                            a.asname = expectName().value;
                        s->aliases.push_back(a);
                    } while (eatOp(","));
                    if (paren)
                        expectOp(")");
                }
                return simple(s);
            }
            static const std::set<std::string, std::less<>> unsupported = {"elif", "else", "except", "finally", "class", "try", "with", "async",
                                                                            "del", "assert", "raise", "nonlocal", "yield"};
            if (unsupported.contains(v))
                throw ParseError("unsupported statement");
            if (v == "match" && peek(1).type != TokType::Op)
                throw ParseError("match statement");
        }
        ExprPtr first = parseExprList(true);
        if (isOp("="))
        {
            StmtPtr s = stmt(StmtKind::Assign, start, indent, comments);
            s->targets.push_back(first);
            ExprPtr value = first;
            while (eatOp("="))
            {
                value = parseExprList(true);
                s->targets.push_back(value);
            }
            s->targets.pop_back();
            s->value = value;
            return simple(s);
        }
        const Tok op = peek();
        static const std::set<std::string, std::less<>> augOps = {"+=", "-=", "*=", "/=", "//=", "%=", "**=", "&=", "|=", "^=", ">>=", "<<=", "@="};
        if (op.type == TokType::Op && augOps.contains(op.value))
        {
            next();
            StmtPtr s = stmt(StmtKind::AugAssign, start, indent, comments);
            s->target = first;
            s->op = op.value.substr(0, op.value.size() - 1);
            s->value = parseExprList();
            return simple(s);
        }
        if (isOp(":"))
            throw ParseError("annotation");
        StmtPtr s = stmt(StmtKind::Expr, start, indent, comments);
        s->value = first;
        return simple(s);
    }

    bool atLineEnd() const
    {
        const Tok& t = at(m_pos);
        return t.type == TokType::Newline || t.type == TokType::Eof || t.type == TokType::Dedent || (t.type == TokType::Comment && !t.own);
    }

    StmtPtr parseIf(std::size_t start, int indent, const std::vector<std::string>& comments, bool elif)
    {
        next();
        StmtPtr s = stmt(StmtKind::If, start, indent, comments);
        s->elif = elif;
        s->test = parseNamedExpr();
        Block b = parseBlock();
        s->body = std::move(b.body);
        s->trailing = b.trailing;
        skipCommentsInto();
        if (isKw("elif") && lineIndent(peek().start) == indent)
        {
            const std::size_t elifStart = peek().start;
            std::vector<std::string> c = takePending();
            s->orelse = {parseIf(elifStart, indent, c, true)};
        }
        else
            s->orelse = parseElse(indent);
        return finished(s);
    }

    void skipCommentsInto()
    {
        while (m_pos < m_toks.size() && m_toks[m_pos].type == TokType::Comment)
        {
            const Tok& t = m_toks[m_pos++];
            m_pending.push_back({commentText(t.value), t.col});
        }
    }

    std::vector<StmtPtr> parseElse(std::optional<int> indent)
    {
        skipCommentsInto();
        if (!isKw("else"))
            return {};
        if (indent && lineIndent(peek().start) != *indent)
            return {};
        if (!m_pending.empty())
            throw ParseError("comment before else");
        next();
        return parseBlock().body;
    }

    // ── expressions ──
    ExprPtr parseExprList(bool allowStar = false)
    {
        const std::size_t start = peek().start;
        ExprPtr first = allowStar && isOp("*") ? parseStarred() : parseExpr();
        if (!isOp(","))
            return first;
        ExprPtr t = node(ExprKind::Tuple, start, 0);
        t->items.push_back(first);
        while (eatOp(","))
        {
            if (atLineEnd() || isOp("=") || isOp(")"))
                break;
            t->items.push_back(allowStar && isOp("*") ? parseStarred() : parseExpr());
        }
        t->end = prevEnd();
        return t;
    }

    ExprPtr parseStarred()
    {
        const std::size_t start = next().start;
        parseExpr();
        return node(ExprKind::Opaque, start, prevEnd());
    }

    ExprPtr parseTargetList()
    {
        const std::size_t start = peek().start;
        m_inForTarget = true;
        struct Reset
        {
            bool& flag;
            ~Reset() { flag = false; }
        } reset{m_inForTarget};
        ExprPtr first = parseOr();
        if (!isOp(","))
            return first;
        ExprPtr t = node(ExprKind::Tuple, start, 0);
        t->items.push_back(first);
        while (eatOp(","))
        {
            if (isKw("in"))
                break;
            t->items.push_back(parseOr());
        }
        t->end = prevEnd();
        return t;
    }

    ExprPtr parseNamedExpr()
    {
        const std::size_t start = peek().start;
        ExprPtr e = parseExpr();
        if (eatOp(":="))
        {
            parseExpr();
            return node(ExprKind::Opaque, start, prevEnd());
        }
        return e;
    }

  public:
    ExprPtr parseExpr()
    {
        const std::size_t start = peek().start;
        if (isKw("lambda"))
        {
            next();
            while (!isOp(":"))
            {
                if (atLineEnd())
                    throw ParseError("bad lambda");
                next();
            }
            next();
            parseExpr();
            return node(ExprKind::Opaque, start, prevEnd());
        }
        ExprPtr body = parseOr();
        if (isKw("if") && !atLineEnd())
        {
            next();
            ExprPtr e = node(ExprKind::IfExp, start, 0);
            e->test = parseOr();
            expectKw("else");
            e->orelse = parseExpr();
            e->left = body;
            e->end = prevEnd();
            return e;
        }
        return body;
    }

  private:
    ExprPtr binary(ExprKind kind, std::string op, ExprPtr left, ExprPtr right)
    {
        ExprPtr e = node(kind, left->start, right->end);
        e->text = std::move(op);
        e->left = std::move(left);
        e->right = std::move(right);
        return e;
    }

    ExprPtr parseOr()
    {
        ExprPtr left = parseAnd();
        while (isKw("or"))
        {
            next();
            left = binary(ExprKind::BoolOp, "or", left, parseAnd());
        }
        return left;
    }

    ExprPtr parseAnd()
    {
        ExprPtr left = parseNot();
        while (isKw("and"))
        {
            next();
            left = binary(ExprKind::BoolOp, "and", left, parseNot());
        }
        return left;
    }

    ExprPtr parseNot()
    {
        if (isKw("not"))
        {
            const std::size_t start = next().start;
            ExprPtr operand = parseNot();
            ExprPtr e = node(ExprKind::UnaryOp, start, operand->end);
            e->text = "not";
            e->left = operand;
            return e;
        }
        return parseCompare();
    }

    std::optional<std::string> compareOp()
    {
        const Tok& t = peek();
        static const std::set<std::string, std::less<>> ops = {"<", ">", "==", "!=", "<=", ">="};
        if (t.type == TokType::Op && ops.contains(t.value))
        {
            std::string v = t.value;
            next();
            return v;
        }
        if (isKw("in"))
        {
            next();
            return "in";
        }
        if (isKw("not") && isKw("in", 1))
        {
            next();
            next();
            return "not in";
        }
        if (isKw("is"))
        {
            next();
            if (eatKw("not"))
                return "is not";
            return "is";
        }
        return std::nullopt;
    }

    ExprPtr parseCompare()
    {
        ExprPtr left = parseBin(1);
        std::vector<std::string> ops;
        std::vector<ExprPtr> rights;
        for (;;)
        {
            const std::size_t save = m_pos;
            std::optional<std::string> op = compareOp();
            if (!op)
                break;
            if (*op == "in" && m_inForTarget)
            {
                m_pos = save;
                break;
            }
            ops.push_back(*op);
            rights.push_back(parseBin(1));
        }
        if (ops.empty())
            return left;
        ExprPtr e = node(ExprKind::Compare, left->start, rights.back()->end);
        e->left = left;
        e->ops = std::move(ops);
        e->items = std::move(rights);
        return e;
    }

    ExprPtr parseBin(int level)
    {
        static const std::vector<std::vector<std::string_view>> prec = {{"|"}, {"^"}, {"&"}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "//", "%", "@"}};
        if (level > static_cast<int>(prec.size()))
            return parseUnary();
        const auto& ops = prec[static_cast<std::size_t>(level - 1)];
        ExprPtr left = parseBin(level + 1);
        for (;;)
        {
            const Tok& t = peek();
            if (t.type != TokType::Op || std::ranges::find(ops, t.value) == ops.end())
                break;
            std::string op = t.value;
            next();
            left = binary(ExprKind::BinOp, op, left, parseBin(level + 1));
        }
        return left;
    }

    ExprPtr parseUnary()
    {
        const Tok t = peek();
        if (t.type == TokType::Op && (t.value == "-" || t.value == "+" || t.value == "~"))
        {
            next();
            ExprPtr operand = parseUnary();
            ExprPtr e = node(ExprKind::UnaryOp, t.start, operand->end);
            e->text = t.value;
            e->left = operand;
            return e;
        }
        return parsePower();
    }

    ExprPtr parsePower()
    {
        const std::size_t start = peek().start;
        if (isKw("await"))
        {
            next();
            parsePower();
            return node(ExprKind::Opaque, start, prevEnd());
        }
        ExprPtr base = parsePostfix(parseAtom());
        if (isOp("**"))
        {
            next();
            return binary(ExprKind::BinOp, "**", base, parseUnary());
        }
        return base;
    }

    ExprPtr parsePostfix(ExprPtr e)
    {
        for (;;)
        {
            if (isOp("."))
            {
                next();
                const Tok attr = peek();
                if (attr.type != TokType::Name)
                    throw ParseError("expected attribute");
                next();
                ExprPtr a = node(ExprKind::Attribute, e->start, attr.end);
                a->left = e;
                a->text = attr.value;
                e = a;
            }
            else if (isOp("("))
            {
                next();
                std::vector<ExprPtr> args;
                std::vector<Keyword> keywords;
                bool opaque = false;
                while (!isOp(")"))
                {
                    if (isOp("*") || isOp("**"))
                    {
                        next();
                        parseExpr();
                        opaque = true;
                    }
                    else if (peek().type == TokType::Name && isOp("=", 1))
                    {
                        std::string arg = next().value;
                        next();
                        keywords.push_back({arg, parseExpr()});
                    }
                    else
                    {
                        ExprPtr a = parseNamedExpr();
                        if (isKw("for"))
                        {
                            skipComprehension(")");
                            opaque = true;
                            break;
                        }
                        args.push_back(a);
                    }
                    if (!eatOp(","))
                        break;
                }
                const Tok close = expectOp(")");
                if (opaque)
                    e = node(ExprKind::Opaque, e->start, close.end);
                else
                {
                    ExprPtr c = node(ExprKind::Call, e->start, close.end);
                    c->left = e;
                    c->items = std::move(args);
                    c->keywords = std::move(keywords);
                    e = c;
                }
            }
            else if (isOp("["))
            {
                next();
                ExprPtr index = parseSubscript();
                const Tok close = expectOp("]");
                ExprPtr s = node(ExprKind::Subscript, e->start, close.end);
                s->left = e;
                s->right = index;
                e = s;
            }
            else
                return e;
        }
    }

    ExprPtr parseSubscript()
    {
        const std::size_t start = peek().start;
        const auto part = [&]() -> ExprPtr { return isOp(":") || isOp("]") || isOp(",") ? nullptr : parseExpr(); };
        ExprPtr lower = part();
        if (!isOp(":"))
        {
            if (isOp(","))
            {
                ExprPtr t = node(ExprKind::Tuple, start, 0);
                t->items.push_back(lower);
                while (eatOp(","))
                {
                    if (isOp("]"))
                        break;
                    t->items.push_back(parseExpr());
                }
                t->end = prevEnd();
                return t;
            }
            if (!lower)
                throw ParseError("empty subscript");
            return lower;
        }
        next();
        ExprPtr s = node(ExprKind::Slice, start, 0);
        s->lower = lower;
        s->upper = part();
        if (eatOp(":"))
            s->step = part();
        s->end = prevEnd();
        return s;
    }

    void skipComprehension(std::string_view close)
    {
        int depth = 0;
        for (;;)
        {
            const Tok& t = peek();
            if (t.type == TokType::Eof || t.type == TokType::Newline)
                throw ParseError("unterminated comprehension");
            if (t.type == TokType::Op)
            {
                if (t.value == "(" || t.value == "[" || t.value == "{")
                    ++depth;
                else if (t.value == ")" || t.value == "]" || t.value == "}")
                {
                    if (depth == 0)
                    {
                        if (t.value != close)
                            throw ParseError("bracket mismatch");
                        return;
                    }
                    --depth;
                }
            }
            next();
        }
    }

    static double parseNumberValue(const std::string& clean)
    {
        const auto inBase = [&](int base) {
            // parseInt(digits, base): the valid digits at the start; NaN for none.
            double v = 0;
            bool any = false;
            for (std::size_t i = 2; i < clean.size(); ++i)
            {
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(clean[i])));
                const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 99;
                if (d >= base)
                    break;
                v = v * base + d;
                any = true;
            }
            return any ? v : NAN;
        };
        if (clean.size() >= 2 && clean[0] == '0' && (clean[1] == 'x' || clean[1] == 'X'))
            return inBase(16);
        if (clean.size() >= 2 && clean[0] == '0' && (clean[1] == 'b' || clean[1] == 'B'))
            return inBase(2);
        if (clean.size() >= 2 && clean[0] == '0' && (clean[1] == 'o' || clean[1] == 'O'))
            return inBase(8);
        // Number(clean)
        try
        {
            std::size_t used = 0;
            const double v = std::stod(clean, &used);
            return used == clean.size() ? v : NAN;
        }
        catch (const std::exception&)
        {
            return NAN;
        }
    }

    ExprPtr parseAtom()
    {
        const Tok t = peek();
        if (t.type == TokType::Number)
        {
            next();
            std::string clean;
            for (char c : t.value)
                if (c != '_')
                    clean += c;
            if (!clean.empty() && (clean.back() == 'j' || clean.back() == 'J'))
                return node(ExprKind::Opaque, t.start, t.end);
            ExprPtr e = node(ExprKind::Num, t.start, t.end);
            e->raw = t.value;
            e->number = parseNumberValue(clean);
            return e;
        }
        if (t.type == TokType::String)
        {
            std::optional<std::string> value = std::string();
            std::size_t end = t.end;
            while (peek().type == TokType::String)
            {
                const Tok s = next();
                if (!value || !s.str)
                    value.reset();
                else
                    *value += *s.str;
                end = s.end;
            }
            if (!value || end != t.end)
                return node(ExprKind::Opaque, t.start, end);
            ExprPtr e = node(ExprKind::Str, t.start, end);
            e->text = *value;
            return e;
        }
        if (t.type == TokType::Name)
        {
            if (t.value == "True" || t.value == "False" || t.value == "None")
            {
                next();
                ExprPtr e = node(ExprKind::Const, t.start, t.end);
                e->text = t.value;
                return e;
            }
            if (kKeywords.contains(t.value))
                throw ParseError("unexpected " + t.value);
            next();
            ExprPtr e = node(ExprKind::Name, t.start, t.end);
            e->text = t.value;
            return e;
        }
        if (t.type == TokType::Op)
        {
            if (t.value == "(")
            {
                next();
                if (isOp(")"))
                {
                    const Tok close = next();
                    return node(ExprKind::Tuple, t.start, close.end);
                }
                ExprPtr first = isOp("*") ? parseStarred() : parseNamedExpr();
                if (isKw("for"))
                {
                    skipComprehension(")");
                    const Tok close = expectOp(")");
                    return node(ExprKind::Opaque, t.start, close.end);
                }
                if (isOp(","))
                {
                    ExprPtr tuple = node(ExprKind::Tuple, t.start, 0);
                    tuple->items.push_back(first);
                    while (eatOp(","))
                    {
                        if (isOp(")"))
                            break;
                        tuple->items.push_back(isOp("*") ? parseStarred() : parseExpr());
                    }
                    tuple->end = expectOp(")").end;
                    return tuple;
                }
                const Tok close = expectOp(")");
                // Parentheses only group: the inner node, widened to them.
                ExprPtr widened = std::make_shared<Expr>(*first);
                widened->start = t.start;
                widened->end = close.end;
                return widened;
            }
            if (t.value == "[")
            {
                next();
                ExprPtr list = node(ExprKind::List, t.start, 0);
                while (!isOp("]"))
                {
                    ExprPtr e = isOp("*") ? parseStarred() : parseNamedExpr();
                    if (isKw("for"))
                    {
                        skipComprehension("]");
                        const Tok close = expectOp("]");
                        return node(ExprKind::Opaque, t.start, close.end);
                    }
                    list->items.push_back(e);
                    if (!eatOp(","))
                        break;
                }
                list->end = expectOp("]").end;
                return list;
            }
            if (t.value == "{")
            {
                next();
                ExprPtr dict = node(ExprKind::Dict, t.start, 0);
                bool opaque = false;
                while (!isOp("}"))
                {
                    if (isOp("**"))
                    {
                        next();
                        parseExpr();
                        opaque = true;
                    }
                    else
                    {
                        ExprPtr k = parseExpr();
                        if (isKw("for"))
                        {
                            skipComprehension("}");
                            opaque = true;
                            break;
                        }
                        if (eatOp(":"))
                        {
                            ExprPtr v = parseExpr();
                            if (isKw("for"))
                            {
                                skipComprehension("}");
                                opaque = true;
                                break;
                            }
                            dict->items.push_back(k);
                            dict->values.push_back(v);
                        }
                        else
                            opaque = true;
                    }
                    if (!eatOp(","))
                        break;
                }
                const Tok close = expectOp("}");
                if (opaque)
                    return node(ExprKind::Opaque, t.start, close.end);
                dict->end = close.end;
                return dict;
            }
            if (t.value == "...")
            {
                next();
                return node(ExprKind::Opaque, t.start, t.end);
            }
        }
        throw ParseError("unexpected " + (t.value.empty() ? std::string("token") : t.value));
    }

    std::string m_src;
    std::vector<Tok> m_toks;
    std::size_t m_pos = 0;
    std::vector<Pending> m_pending;
    bool m_dropped = false;
    bool m_inForTarget = false;
};

} // namespace

Module parsePython(std::string_view source)
{
    std::string normalized;
    normalized.reserve(source.size());
    for (std::size_t i = 0; i < source.size(); ++i)
    {
        if (source[i] == '\r')
        {
            normalized += '\n';
            if (i + 1 < source.size() && source[i + 1] == '\n')
                ++i;
        }
        else
            normalized += source[i];
    }
    return Parser(std::move(normalized)).parseModule();
}

ExprPtr parseExpression(std::string_view source)
{
    Module m = parsePython(source);
    if (m.body.size() != 1)
        return nullptr;
    const StmtPtr& s = m.body[0];
    return s->kind == StmtKind::Expr ? s->value : nullptr;
}

} // namespace b2op::python
