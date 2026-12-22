// Structural matching of Python against templates (src/codegen/pythonToBlocks/match.ts).

#include "CodegenCore.h"
#include "ToBlocksCore.h"

#include "blocks/JsValue.h"
#include "python/Parser.h"

#include <algorithm>
#include <cmath>
#include <regex>

namespace b2op::blocks::tob
{

using namespace codegen;

namespace
{

std::optional<std::string> phName(std::string_view id, std::string_view prefix)
{
    if (id.starts_with(prefix) && id.ends_with("__") && id.size() > prefix.size() + 2)
        return std::string(id.substr(prefix.size(), id.size() - prefix.size() - 2));
    return std::nullopt;
}

bool capture(Bindings& b, const std::string& field, const std::string& value)
{
    if (const auto it = b.fields.find(field); it != b.fields.end())
        return it->second == value;
    b.fields[field] = value;
    return true;
}

bool sameDump(const ExprPtr& a, const ExprPtr& b, std::string_view source)
{
    return python::dump(a.get(), source) == python::dump(b.get(), source);
}

bool bindValue(Bindings& b, const std::string& name, ExprPtr s, std::string_view source)
{
    if (const auto it = b.values.find(name); it != b.values.end())
        return sameDump(it->second, s, source);
    b.values[name] = std::move(s);
    return true;
}

/// `a.b.c` as an expression (with the spans of `at`).
ExprPtr dotted(const std::string& path, const Expr& at)
{
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t dot = path.find('.', start);
        parts.push_back(path.substr(start, dot == std::string::npos ? std::string::npos : dot - start));
        if (dot == std::string::npos)
            break;
        start = dot + 1;
    }
    auto e = std::make_shared<Expr>();
    e->kind = ExprKind::Name;
    e->text = parts[0];
    e->start = at.start;
    e->end = at.end;
    for (std::size_t i = 1; i < parts.size(); ++i)
    {
        auto a = std::make_shared<Expr>();
        a->kind = ExprKind::Attribute;
        a->left = e;
        a->text = parts[i];
        a->start = at.start;
        a->end = at.end;
        e = a;
    }
    return e;
}

std::string withoutSpace(std::string_view s)
{
    std::string out;
    for (char c : s)
        if (!std::isspace(static_cast<unsigned char>(c)))
            out += c;
    return out;
}

/// A pattern for template text with value placeholders inside verbatim code.
struct OpaquePattern
{
    std::regex re;
    std::vector<std::string> names;
};

const OpaquePattern& opaquePattern(const std::string& text)
{
    static thread_local std::map<std::string, OpaquePattern> cache;
    if (const auto it = cache.find(text); it != cache.end())
        return it->second;
    OpaquePattern p;
    std::string src;
    const auto literal = [&](std::string_view part) {
        bool space = false;
        for (char c : part)
        {
            if (std::isspace(static_cast<unsigned char>(c)))
            {
                if (!space)
                    src += "\\s*";
                space = true;
                continue;
            }
            space = false;
            if (std::string_view(".*+?^${}()|[]\\/").find(c) != std::string_view::npos)
                src += '\\';
            src += c;
        }
    };
    // text.split(/(__tplv_\w+?__)/)
    std::size_t at = 0;
    for (;;)
    {
        const std::size_t ph = text.find(kValuePh, at);
        std::size_t close = std::string::npos;
        if (ph != std::string::npos)
        {
            std::size_t k = ph + kValuePh.size();
            // \w+? then "__": the shortest name followed by "__".
            for (std::size_t j = k + 1; j + 1 < text.size() + 1; ++j)
            {
                if (j + 2 <= text.size() && text.compare(j, 2, "__") == 0 &&
                    std::all_of(text.begin() + static_cast<std::ptrdiff_t>(k), text.begin() + static_cast<std::ptrdiff_t>(j),
                                [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }))
                {
                    close = j + 2;
                    break;
                }
                if (j < text.size() && !(std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_'))
                    break;
            }
        }
        if (ph == std::string::npos || close == std::string::npos)
        {
            literal(std::string_view(text).substr(at));
            break;
        }
        literal(std::string_view(text).substr(at, ph - at));
        p.names.push_back(text.substr(ph + kValuePh.size(), close - 2 - ph - kValuePh.size()));
        src += "([\\s\\S]+?)";
        at = close;
    }
    p.re = std::regex("^\\s*" + src + "\\s*$", std::regex::ECMAScript);
    return cache.emplace(text, std::move(p)).first->second;
}

bool optMatch(const Template& tpl, const ExprPtr& t, const ExprPtr& s, Bindings& b, const MatchEnv& env)
{
    if (!t || !s)
        return !t && !s;
    return matchExpr(tpl, *t, s, b, env);
}

std::optional<double> negatedNumber(const Expr& s)
{
    if (s.kind == ExprKind::Num)
        return s.number;
    if (s.kind == ExprKind::UnaryOp && s.text == "-" && s.left->kind == ExprKind::Num)
        return -s.left->number;
    return std::nullopt;
}

} // namespace

bool matchExpr(const Template& tpl, const Expr& t, ExprPtr s, Bindings& b, const MatchEnv& env)
{
    switch (t.kind)
    {
    case ExprKind::Name:
    {
        if (const auto v = phName(t.text, kValuePh))
            return bindValue(b, *v, s, env.source);
        auto f = phName(t.text, kFieldPh);
        if (!f)
            f = phName(t.text, kVarPh);
        if (f)
            return s->kind == ExprKind::Name && capture(b, *f, s->text);
        if (s->kind != ExprKind::Name)
            return false;
        if (tpl.locals.contains(t.text))
        {
            if (const auto it = b.locals.find(t.text); it != b.locals.end() && it->second != s->text)
                return false;
            b.locals[t.text] = s->text;
            ++b.score;
            return true;
        }
        const auto alias = env.aliases.find(s->text);
        const auto mod = env.modAliases.find(s->text);
        if (t.text != s->text && !(alias != env.aliases.end() && alias->second == t.text) && !(mod != env.modAliases.end() && mod->second == t.text))
            return false;
        ++b.score;
        return true;
    }
    case ExprKind::Num:
    {
        if (t.number >= kNumSentinel && t.number < kNumSentinel + 100)
        {
            const auto field = tpl.numSentinels.find(t.number);
            if (field == tpl.numSentinels.end())
                return false;
            if (s->kind == ExprKind::Num)
                return capture(b, field->second, jsNumberToString(s->number));
            if (s->kind == ExprKind::UnaryOp && s->text == "-" && s->left->kind == ExprKind::Num)
                return capture(b, field->second, jsNumberToString(-s->left->number));
            return false;
        }
        for (const auto& [base, input] : tpl.litInputs)
        {
            const double offset = t.number - base;
            if (std::abs(offset) > kLitMaxOffset)
                continue;
            // A number literal input the generator adjusted by `offset`.
            const std::optional<double> v = negatedNumber(*s);
            if (!v || std::trunc(*v) != *v || !std::isfinite(*v))
                return false;
            auto lit = std::make_shared<Expr>();
            lit->kind = ExprKind::Num;
            lit->number = *v - offset;
            lit->raw = jsNumberToString(*v - offset);
            lit->start = s->start;
            lit->end = s->end;
            return bindValue(b, input, lit, env.source);
        }
        if (s->kind != ExprKind::Num || s->number != t.number)
            return false;
        ++b.score;
        return true;
    }
    case ExprKind::Str:
    {
        if (const auto f = phName(t.text, kFieldPh))
            return s->kind == ExprKind::Str && capture(b, *f, s->text);
        if (s->kind != ExprKind::Str || s->text != t.text)
            return false;
        ++b.score;
        return true;
    }
    case ExprKind::Const:
        if (s->kind != ExprKind::Const || s->text != t.text)
            return false;
        ++b.score;
        return true;
    case ExprKind::Call:
    {
        // str(x) / int(x) / float(x) around an input are added only for some values: match
        // with or without them.
        const Expr& tf = *t.left;
        if (tf.kind == ExprKind::Name && (tf.text == "str" || tf.text == "int" || tf.text == "float") && t.items.size() == 1 && t.keywords.empty() &&
            t.items[0]->kind == ExprKind::Name && phName(t.items[0]->text, kValuePh))
        {
            Bindings full = b;
            if (s->kind == ExprKind::Call && s->left->kind == ExprKind::Name && s->left->text == tf.text && s->items.size() == 1 && s->keywords.empty() &&
                matchExpr(tpl, *t.items[0], s->items[0], full, env))
            {
                full.score += 2;
                b = std::move(full);
                return true;
            }
            if (!matchExpr(tpl, *t.items[0], s, b, env))
                return false;
            b.bare[*phName(t.items[0]->text, kValuePh)] = tf.text;
            return true;
        }
        if (s->kind != ExprKind::Call || s->items.size() != t.items.size() || s->keywords.size() != t.keywords.size())
            return false;
        if (!matchExpr(tpl, *t.left, s->left, b, env))
            return false;
        for (std::size_t i = 0; i < t.items.size(); ++i)
            if (!matchExpr(tpl, *t.items[i], s->items[i], b, env))
                return false;
        for (const python::Keyword& k : t.keywords)
        {
            const auto sk = std::ranges::find_if(s->keywords, [&](const python::Keyword& x) { return x.arg == k.arg; });
            if (sk == s->keywords.end() || !matchExpr(tpl, *k.value, sk->value, b, env))
                return false;
        }
        ++b.score;
        return true;
    }
    case ExprKind::Attribute:
    {
        // `sleep` imported from `time` stands for `time.sleep`.
        if (s->kind == ExprKind::Name)
            if (const auto it = env.modAliases.find(s->text); it != env.modAliases.end() && it->second.find('.') != std::string::npos)
                s = dotted(it->second, *s);
        if (s->kind != ExprKind::Attribute)
            return false;
        if (const auto f = phName(t.text, kFieldPh))
        {
            if (!capture(b, *f, s->text))
                return false;
        }
        else if (s->text != t.text)
            return false;
        if (!matchExpr(tpl, *t.left, s->left, b, env))
            return false;
        ++b.score;
        return true;
    }
    case ExprKind::Subscript:
        if (s->kind != ExprKind::Subscript)
            return false;
        if (!matchExpr(tpl, *t.left, s->left, b, env) || !matchExpr(tpl, *t.right, s->right, b, env))
            return false;
        ++b.score;
        return true;
    case ExprKind::Slice:
        if (s->kind != ExprKind::Slice)
            return false;
        if (!optMatch(tpl, t.lower, s->lower, b, env) || !optMatch(tpl, t.upper, s->upper, b, env) || !optMatch(tpl, t.step, s->step, b, env))
            return false;
        ++b.score;
        return true;
    case ExprKind::List:
    case ExprKind::Tuple:
        if (s->kind != t.kind || s->items.size() != t.items.size())
            return false;
        for (std::size_t i = 0; i < t.items.size(); ++i)
            if (!matchExpr(tpl, *t.items[i], s->items[i], b, env))
                return false;
        ++b.score;
        return true;
    case ExprKind::Dict:
        if (s->kind != ExprKind::Dict || s->items.size() != t.items.size())
            return false;
        for (std::size_t i = 0; i < t.items.size(); ++i)
            if (!matchExpr(tpl, *t.items[i], s->items[i], b, env) || !matchExpr(tpl, *t.values[i], s->values[i], b, env))
                return false;
        ++b.score;
        return true;
    case ExprKind::BinOp:
    case ExprKind::BoolOp:
        if (s->kind != t.kind || s->text != t.text)
            return false;
        if (!matchExpr(tpl, *t.left, s->left, b, env) || !matchExpr(tpl, *t.right, s->right, b, env))
            return false;
        ++b.score;
        return true;
    case ExprKind::UnaryOp:
        if (s->kind != ExprKind::UnaryOp || s->text != t.text)
            return false;
        if (!matchExpr(tpl, *t.left, s->left, b, env))
            return false;
        ++b.score;
        return true;
    case ExprKind::Compare:
        if (s->kind != ExprKind::Compare || s->ops != t.ops)
            return false;
        if (!matchExpr(tpl, *t.left, s->left, b, env))
            return false;
        for (std::size_t i = 0; i < t.items.size(); ++i)
            if (i >= s->items.size() || !matchExpr(tpl, *t.items[i], s->items[i], b, env))
                return false;
        ++b.score;
        return true;
    case ExprKind::IfExp:
        if (s->kind != ExprKind::IfExp)
            return false;
        if (!matchExpr(tpl, *t.test, s->test, b, env) || !matchExpr(tpl, *t.left, s->left, b, env) || !matchExpr(tpl, *t.orelse, s->orelse, b, env))
            return false;
        ++b.score;
        return true;
    case ExprKind::Opaque:
    {
        if (s->kind != ExprKind::Opaque)
            return false;
        const std::string tt = tpl.source.substr(t.start, t.end - t.start);
        const std::string st(env.source.substr(s->start, s->end - s->start));
        if (tt.find(kValuePh) == std::string::npos)
        {
            if (withoutSpace(tt) != withoutSpace(st))
                return false;
            ++b.score;
            return true;
        }
        // Placeholders inside verbatim code (a comprehension): match the text.
        const OpaquePattern& p = opaquePattern(tt);
        std::smatch m;
        if (!std::regex_match(st, m, p.re))
            return false;
        for (std::size_t i = 0; i < p.names.size(); ++i)
        {
            const std::size_t from = static_cast<std::size_t>(m.position(static_cast<int>(i + 1)));
            ExprPtr e = python::parseExpression(m.str(static_cast<int>(i + 1)));
            if (!e)
                return false;
            ExprPtr shifted = python::shiftSpans(*e, static_cast<std::ptrdiff_t>(s->start + from));
            if (!bindValue(b, p.names[i], shifted, env.source))
                return false;
        }
        ++b.score;
        return true;
    }
    }
    return false;
}

namespace
{

std::optional<std::string> stmtPlaceholder(const Stmt& s)
{
    return s.kind == StmtKind::Expr && s.value->kind == ExprKind::Name ? phName(s.value->text, kStmtPh) : std::nullopt;
}

bool matchStmts(const Template& tpl, const std::vector<StmtPtr>& ts, const std::vector<StmtPtr>& ss, Bindings& b, const MatchEnv& env);

bool matchStmt(const Template& tpl, const Stmt& t, const Stmt& s, Bindings& b, const MatchEnv& env)
{
    if (t.kind != s.kind)
        return false;
    ++b.score;
    switch (t.kind)
    {
    case StmtKind::Expr: return matchExpr(tpl, *t.value, s.value, b, env);
    case StmtKind::Assign:
        if (s.targets.size() != t.targets.size())
            return false;
        for (std::size_t i = 0; i < t.targets.size(); ++i)
            if (!matchExpr(tpl, *t.targets[i], s.targets[i], b, env))
                return false;
        return matchExpr(tpl, *t.value, s.value, b, env);
    case StmtKind::AugAssign: return s.op == t.op && matchExpr(tpl, *t.target, s.target, b, env) && matchExpr(tpl, *t.value, s.value, b, env);
    case StmtKind::If:
    case StmtKind::While:
        return matchExpr(tpl, *t.test, s.test, b, env) && matchStmts(tpl, t.body, s.body, b, env) && matchStmts(tpl, t.orelse, s.orelse, b, env);
    case StmtKind::For:
        return matchExpr(tpl, *t.target, s.target, b, env) && matchExpr(tpl, *t.iter, s.iter, b, env) && matchStmts(tpl, t.body, s.body, b, env) &&
               matchStmts(tpl, t.orelse, s.orelse, b, env);
    case StmtKind::Return:
        if (!t.value || !s.value)
            return !t.value && !s.value;
        return matchExpr(tpl, *t.value, s.value, b, env);
    case StmtKind::Break:
    case StmtKind::Continue: return true;
    case StmtKind::Global: return t.names == s.names;
    case StmtKind::Import:
    case StmtKind::ImportFrom: return python::dump(t, tpl.source) == python::dump(s, env.source);
    default: return false;
    }
}

bool matchStmts(const Template& tpl, const std::vector<StmtPtr>& ts, const std::vector<StmtPtr>& ss, Bindings& b, const MatchEnv& env)
{
    std::size_t k = ts.size();
    for (std::size_t i = 0; i < ts.size(); ++i)
        if (stmtPlaceholder(*ts[i]))
        {
            k = i;
            break;
        }
    if (k == ts.size())
    {
        if (ts.size() != ss.size())
            return false;
        for (std::size_t i = 0; i < ts.size(); ++i)
            if (!matchStmt(tpl, *ts[i], *ss[i], b, env))
                return false;
        return true;
    }
    const std::size_t after = ts.size() - k - 1;
    if (ss.size() < k + after)
        return false;
    for (std::size_t i = 0; i < k; ++i)
        if (!matchStmt(tpl, *ts[i], *ss[i], b, env))
            return false;
    for (std::size_t i = 0; i < after; ++i)
        if (!matchStmt(tpl, *ts[k + 1 + i], *ss[ss.size() - after + i], b, env))
            return false;
    std::vector<StmtPtr> middle(ss.begin() + static_cast<std::ptrdiff_t>(k), ss.end() - static_cast<std::ptrdiff_t>(after));
    if (middle.size() == 1 && middle[0]->kind == StmtKind::Pass)
        middle.clear();
    b.stmts[*stmtPlaceholder(*ts[k])] = std::move(middle);
    return true;
}

} // namespace

std::vector<Match> matchExprAll(const std::vector<const Template*>& cands, const ExprPtr& e, const MatchEnv& env)
{
    std::vector<Match> out;
    for (const Template* tpl : cands)
    {
        Bindings b;
        if (matchExpr(*tpl, *tpl->expr, e, b, env))
            out.push_back({tpl, std::move(b)});
    }
    std::ranges::stable_sort(out, [](const Match& x, const Match& y) {
        if (x.tpl->inToolbox != y.tpl->inToolbox)
            return x.tpl->inToolbox;
        return x.b.score > y.b.score;
    });
    return out;
}

std::vector<Match> matchStmtsAll(const std::vector<const Template*>& cands, const std::vector<StmtPtr>& ss, const MatchEnv& env)
{
    std::vector<Match> out;
    for (const Template* tpl : cands)
    {
        const std::size_t n = tpl->stmts.size();
        if (n > ss.size())
            continue;
        Bindings b;
        const std::vector<StmtPtr> head(ss.begin(), ss.begin() + static_cast<std::ptrdiff_t>(n));
        if (matchStmts(*tpl, tpl->stmts, head, b, env))
            out.push_back({tpl, std::move(b)});
    }
    std::ranges::stable_sort(out, [](const Match& x, const Match& y) {
        if (x.tpl->stmts.size() != y.tpl->stmts.size())
            return x.tpl->stmts.size() > y.tpl->stmts.size();
        if (x.tpl->inToolbox != y.tpl->inToolbox)
            return x.tpl->inToolbox;
        return x.b.score > y.b.score;
    });
    return out;
}

} // namespace b2op::blocks::tob
