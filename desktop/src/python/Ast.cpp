#include "python/Ast.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace b2op::python
{

namespace
{

std::string dedent(std::string_view text, int n)
{
    if (n <= 0)
        return std::string(text);
    std::string out;
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t nl = text.find('\n', start);
        std::string_view line = text.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start);
        int i = 0;
        while (i < n && static_cast<std::size_t>(i) < line.size() && (line[static_cast<std::size_t>(i)] == ' ' || line[static_cast<std::size_t>(i)] == '\t'))
            ++i;
        out += line.substr(static_cast<std::size_t>(i));
        if (nl == std::string_view::npos)
            break;
        out += '\n';
        start = nl + 1;
    }
    return out;
}

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/// JSON.stringify() of a string.
std::string json(std::string_view s)
{
    std::string out = "\"";
    for (char ch : s)
    {
        const auto c = static_cast<unsigned char>(ch);
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20)
            {
                std::array<char, 8> buffer{};
                std::snprintf(buffer.data(), buffer.size(), "\\u%04x", c);
                out += buffer.data();
            }
            else
                out += ch;
        }
    }
    return out + "\"";
}

std::string number(double v)
{
    if (!std::isfinite(v))
        return "null";
    if (v == 0)
        return "0";
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), v);
    return error == std::errc() ? std::string(buffer.data(), end) : "null";
}

/// Whitespace runs as one space, trimmed (text.replace(/\s+/g, " ").trim()).
std::string collapsed(std::string_view text)
{
    std::string out;
    bool space = false;
    for (char c : text)
    {
        if (isSpace(c))
            space = true;
        else
        {
            if (space && !out.empty())
                out += ' ';
            space = false;
            out += c;
        }
    }
    return out;
}

std::string verbatim(const char* kind, std::string_view source, std::size_t start, std::size_t end)
{
    const std::string_view text = start <= end && end <= source.size() ? source.substr(start, end - start) : std::string_view();
    return std::string("{") + kind + ":" + json(collapsed(text)) + "}";
}

std::string list(const std::vector<ExprPtr>& items, std::string_view source)
{
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i)
        out += (i ? "," : "") + dump(items[i].get(), source);
    return out + "]";
}

std::string strings(const std::vector<std::string>& items)
{
    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i)
        out += (i ? "," : "") + json(items[i]);
    return out + "]";
}

} // namespace

std::string stmtText(std::string_view source, const Stmt& s)
{
    const std::size_t lineStart = s.start == 0 ? 0 : (source.rfind('\n', s.start - 1) == std::string_view::npos ? 0 : source.rfind('\n', s.start - 1) + 1);
    std::size_t end = source.find('\n', s.end > s.start ? s.end - 1 : s.start);
    if (end == std::string_view::npos)
        end = source.size();
    std::string text = dedent(source.substr(lineStart, end - lineStart), s.indent);
    while (!text.empty() && isSpace(text.back()))
        text.pop_back();
    return text;
}

std::string exprText(std::string_view source, const Expr& e)
{
    return std::string(source.substr(e.start, e.end - e.start));
}

std::string dump(const Expr* e, std::string_view source)
{
    if (!e)
        return "_";
    const auto d = [&](const ExprPtr& x) { return dump(x.get(), source); };
    switch (e->kind)
    {
    case ExprKind::Name: return "{id:" + json(e->text) + ",kind:\"Name\"}";
    case ExprKind::Num: return "{kind:\"Num\",value:" + number(e->number) + "}";
    case ExprKind::Str: return "{kind:\"Str\",value:" + json(e->text) + "}";
    case ExprKind::Const: return "{kind:\"Const\",value:" + json(e->text) + "}";
    case ExprKind::BinOp: return "{kind:\"BinOp\",left:" + d(e->left) + ",op:" + json(e->text) + ",right:" + d(e->right) + "}";
    case ExprKind::UnaryOp: return "{kind:\"UnaryOp\",op:" + json(e->text) + ",operand:" + d(e->left) + "}";
    case ExprKind::BoolOp: return "{kind:\"BoolOp\",left:" + d(e->left) + ",op:" + json(e->text) + ",right:" + d(e->right) + "}";
    case ExprKind::Compare: return "{kind:\"Compare\",left:" + d(e->left) + ",ops:" + strings(e->ops) + ",rights:" + list(e->items, source) + "}";
    case ExprKind::Call:
    {
        std::string kw = "[";
        for (std::size_t i = 0; i < e->keywords.size(); ++i)
            kw += (i ? "," : "") + std::string("{arg:") + json(e->keywords[i].arg) + ",value:" + d(e->keywords[i].value) + "}";
        return "{args:" + list(e->items, source) + ",func:" + d(e->left) + ",keywords:" + kw + "],kind:\"Call\"}";
    }
    case ExprKind::Attribute: return "{attr:" + json(e->text) + ",kind:\"Attribute\",value:" + d(e->left) + "}";
    case ExprKind::Subscript: return "{index:" + d(e->right) + ",kind:\"Subscript\",value:" + d(e->left) + "}";
    case ExprKind::Slice: return "{kind:\"Slice\",lower:" + d(e->lower) + ",step:" + d(e->step) + ",upper:" + d(e->upper) + "}";
    case ExprKind::List: return "{elts:" + list(e->items, source) + ",kind:\"List\"}";
    case ExprKind::Tuple: return "{elts:" + list(e->items, source) + ",kind:\"Tuple\"}";
    case ExprKind::Dict: return "{keys:" + list(e->items, source) + ",kind:\"Dict\",values:" + list(e->values, source) + "}";
    case ExprKind::IfExp: return "{body:" + d(e->left) + ",kind:\"IfExp\",orelse:" + d(e->orelse) + ",test:" + d(e->test) + "}";
    case ExprKind::Opaque: return verbatim("Opaque", source, e->start, e->end);
    }
    return "_";
}

std::string dump(const std::vector<StmtPtr>& stmts, std::string_view source)
{
    std::string out = "[";
    for (std::size_t i = 0; i < stmts.size(); ++i)
        out += (i ? "," : "") + dump(*stmts[i], source);
    return out + "]";
}

std::string dump(const Stmt& s, std::string_view source)
{
    const auto d = [&](const ExprPtr& x) { return dump(x.get(), source); };
    const auto block = [&](const std::vector<StmtPtr>& b) { return dump(b, source); };
    switch (s.kind)
    {
    case StmtKind::Expr: return "{kind:\"Expr\",value:" + d(s.value) + "}";
    case StmtKind::Assign: return "{kind:\"Assign\",targets:" + list(s.targets, source) + ",value:" + d(s.value) + "}";
    case StmtKind::AugAssign: return "{kind:\"AugAssign\",op:" + json(s.op) + ",target:" + d(s.target) + ",value:" + d(s.value) + "}";
    case StmtKind::If: return "{body:" + block(s.body) + ",kind:\"If\",orelse:" + block(s.orelse) + ",test:" + d(s.test) + "}";
    case StmtKind::While: return "{body:" + block(s.body) + ",kind:\"While\",orelse:" + block(s.orelse) + ",test:" + d(s.test) + "}";
    case StmtKind::For:
        return "{body:" + block(s.body) + ",iter:" + d(s.iter) + ",kind:\"For\",orelse:" + block(s.orelse) + ",target:" + d(s.target) + "}";
    case StmtKind::FunctionDef:
        return "{body:" + block(s.body) + ",decorators:" + list(s.decorators, source) + ",kind:\"FunctionDef\",name:" + json(s.name) + ",params:" + strings(s.params) + "}";
    case StmtKind::Return: return "{kind:\"Return\",value:" + d(s.value) + "}";
    case StmtKind::Pass: return "{kind:\"Pass\"}";
    case StmtKind::Break: return "{kind:\"Break\"}";
    case StmtKind::Continue: return "{kind:\"Continue\"}";
    case StmtKind::Global: return "{kind:\"Global\",names:" + strings(s.names) + "}";
    case StmtKind::Import:
    case StmtKind::ImportFrom:
    {
        std::string names = "[";
        for (std::size_t i = 0; i < s.aliases.size(); ++i)
            names += (i ? "," : "") + std::string("{asname:") + (s.aliases[i].asname ? json(*s.aliases[i].asname) : "_") + ",name:" + json(s.aliases[i].name) + "}";
        names += "]";
        if (s.kind == StmtKind::Import)
            return "{kind:\"Import\",names:" + names + "}";
        return "{kind:\"ImportFrom\",module:" + json(s.module) + ",names:" + names + "}";
    }
    case StmtKind::Raw: return verbatim("Raw", source, s.start, s.end);
    case StmtKind::Comment: return "{kind:\"Comment\"}";
    }
    return "_";
}

ExprPtr shiftSpans(const Expr& e, std::ptrdiff_t offset)
{
    auto out = std::make_shared<Expr>(e);
    out->start = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(e.start) + offset);
    out->end = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(e.end) + offset);
    for (ExprPtr* p : {&out->left, &out->right, &out->test, &out->orelse, &out->lower, &out->upper, &out->step})
        if (*p)
            *p = shiftSpans(**p, offset);
    for (auto* v : {&out->items, &out->values})
        for (ExprPtr& x : *v)
            if (x)
                x = shiftSpans(*x, offset);
    for (Keyword& k : out->keywords)
        if (k.value)
            k.value = shiftSpans(*k.value, offset);
    return out;
}

} // namespace b2op::python
