// Python → blocks: control flow, hats, functions, literals and variables are built here;
// everything else is matched against templates; what fits nothing stays as written in a raw
// block (src/codegen/pythonToBlocks/translate.ts and index.ts).

#include "CodegenCore.h"
#include "ToBlocksCore.h"

#include "blocks/JsValue.h"
#include "blocks/PyText.h"
#include "blocks/Serialize.h"
#include "python/Parser.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace b2op::blocks::tob
{

using namespace codegen;

namespace
{

using python::Module;

// ── Small helpers ────────────────────────────────────────────────────────────────────────────

/// An ordered set (JavaScript's Set).
struct OrderedSet
{
    std::vector<std::string> items;
    std::set<std::string, std::less<>> index;
    void add(const std::string& s)
    {
        if (index.insert(s).second)
            items.push_back(s);
    }
    bool has(std::string_view s) const { return index.contains(s); }
    void erase(std::string_view s)
    {
        if (index.erase(std::string(s)))
            std::erase(items, std::string(s));
    }
    bool empty() const { return items.empty(); }
};

bool isWordChar(char c)
{
    return py::isWord(c);
}

/// new RegExp(`\\b${name}\\b`).test(text)
bool hasWord(std::string_view text, std::string_view name)
{
    if (name.empty())
        return false;
    for (std::size_t at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1))
    {
        const bool startOk = isWordChar(name.front()) ? (at == 0 || !isWordChar(text[at - 1])) : (at > 0 && isWordChar(text[at - 1]));
        const std::size_t end = at + name.size();
        const bool endOk = isWordChar(name.back()) ? (end >= text.size() || !isWordChar(text[end])) : (end < text.size() && isWordChar(text[end]));
        if (startOk && endOk)
            return true;
    }
    return false;
}

/// new RegExp(`(^|[^\\w.])${name}\\b`).test(text)
bool usedAsName(std::string_view text, std::string_view name)
{
    for (std::size_t at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1))
    {
        const bool before = at == 0 || !(isWordChar(text[at - 1]) || text[at - 1] == '.');
        const std::size_t end = at + name.size();
        const bool after = end >= text.size() || !isWordChar(text[end]) || !isWordChar(name.back());
        if (before && after && isWordChar(name.back()))
            return true;
    }
    return false;
}

void walkStmts(const std::vector<StmtPtr>& stmts, const std::function<void(const StmtPtr&)>& visit)
{
    for (const StmtPtr& s : stmts)
    {
        visit(s);
        if (s->kind == StmtKind::If || s->kind == StmtKind::While || s->kind == StmtKind::For)
        {
            walkStmts(s->body, visit);
            walkStmts(s->orelse, visit);
        }
        else if (s->kind == StmtKind::FunctionDef)
            walkStmts(s->body, visit);
    }
}

std::string jsonText(const Json& j)
{
    return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}

const std::vector<std::string> kPorts = {"A", "B", "C", "D"};

/// lpf2.devices class → DeviceKind.
std::optional<std::string> kindOfClass(std::string_view cls)
{
    if (cls == "encoder_motor")
        return "motor";
    if (cls == "basic_motor" || cls == "color_sensor" || cls == "distance_sensor" || cls == "color_distance_sensor")
        return std::string(cls);
    return std::nullopt;
}

std::string devVar(const std::string& port, const std::string& kind)
{
    return kind + "_" + static_cast<char>(std::tolower(static_cast<unsigned char>(port[0])));
}

bool isDeviceVarName(std::string_view name)
{
    const auto& names = deviceVarNames();
    return std::ranges::find(names, name) != names.end();
}

const std::set<std::string, std::less<>>& reservedNames()
{
    static const std::set<std::string, std::less<>> names = {
        "False", "None", "True", "and", "as", "assert", "break", "class", "continue", "def", "del", "elif", "else", "except",
        "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise",
        "return", "try", "while", "with", "yield", "print", "len", "range", "str", "int", "float", "list", "dict", "abs",
        "min", "max", "sum", "round", "math", "random", "time", "hub", "lpf2", "devices", "lv", "remote", "machine", "leds",
        "_scr", "ev_index", "ev_text", "ev_value", "msg_value", "msg_sender",
    };
    return names;
}

bool isReserved(std::string_view name)
{
    return reservedNames().contains(name);
}

// ── Context ──────────────────────────────────────────────────────────────────────────────────

struct Proc
{
    std::vector<std::string> params;
    bool returns = false;
};

struct LoopFix
{
    SpecPtr spec;
    std::string input;
    bool hasUpdate = false;
};

struct Built
{
    SpecPtr spec;
    Check check;
};

struct Ctx
{
    std::string src;
    const TemplateSet* tpl = nullptr;
    MatchEnv env;
    const CodegenContext* context = nullptr;
    std::set<std::string, std::less<>> variableNames;
    OrderedSet vars;
    std::map<std::string, std::string, std::less<>> varTypes;
    std::map<std::string, std::vector<std::string>, std::less<>> fnLocals;
    /// `global` names of the function being translated; null at module level.
    OrderedSet* globals = nullptr;
    std::map<std::string, Proc, std::less<>> procs;
    std::map<std::string, int, std::less<>> nameCounts;
    std::vector<LoopFix> loopFixes;
    /// Keyed by node; the node is kept alive, so its address is never reused (as JavaScript's
    /// Map holds its keys).
    std::map<const Expr*, std::pair<ExprPtr, Built>> memo;
    bool lvgl = false;
};

struct Hat
{
    /// Button, message name or `module.widget`.
    std::string key;
    std::optional<std::string> data;
    SpecPtr chain;
};

struct ModuleTranslation
{
    SpecPtr main;
    SpecPtr foreverHat;
    std::vector<Hat> buttonHats;
    std::vector<Hat> sceneHats;
    std::vector<Hat> netHats;
    std::vector<SpecPtr> procedures;
    std::vector<StmtPtr> preamble;
    std::vector<std::pair<std::string, std::vector<StmtPtr>>> aliasStmts;
    std::shared_ptr<Ctx> ctx;
};

bool isVar(const Ctx& ctx, std::string_view name)
{
    return ctx.variableNames.contains(name);
}

const SceneWidgetInfo* sceneWidget(const Ctx& ctx, std::string_view module, std::string_view name)
{
    return findSceneWidget(*ctx.context, module, name);
}

std::vector<std::string> eventArgs(const std::string& kind)
{
    if (kind == "list" || kind == "roller" || kind == "dropdown" || kind == "tabview")
        return {"index", "text"};
    if (kind == "slider" || kind == "checkbox" || kind == "switch")
        return {"value"};
    return {};
}

// ── Forward declarations ─────────────────────────────────────────────────────────────────────

SpecPtr translateBody(const std::vector<StmtPtr>& stmts, Ctx& ctx);
Built translateExpr(const ExprPtr& e, Ctx& ctx);
SpecPtr loopBody(SpecPtr spec, const std::vector<StmtPtr>& body, Ctx& ctx);

// ── Specs ────────────────────────────────────────────────────────────────────────────────────

SpecPtr withFields(std::string type, Json fields)
{
    SpecPtr s = makeSpec(std::move(type));
    s->set("fields", std::move(fields));
    return s;
}

SpecPtr raw(std::string text)
{
    SpecPtr s = makeSpec("raw_python");
    s->set("data", std::move(text));
    return s;
}

std::string commentLine(const std::string& c)
{
    return c.empty() ? "#" : "# " + c;
}

SpecPtr rawStmt(const Stmt& s, Ctx& ctx)
{
    std::vector<std::string> lines;
    for (const std::string& c : s.comments)
        lines.push_back(commentLine(c));
    if (s.kind != StmtKind::Comment)
        lines.push_back(python::stmtText(ctx.src, s));
    return raw(joinLines(lines));
}

SpecPtr withComments(SpecPtr spec, const std::vector<std::string>& comments, const std::optional<std::string>& trailing)
{
    if (!spec)
        return spec;
    std::vector<std::string> all = comments;
    if (trailing)
        all.push_back(*trailing);
    if (all.empty())
        return spec;
    if (spec->type() == "raw_python")
    {
        std::vector<std::string> lines;
        for (const std::string& c : comments)
            lines.push_back(commentLine(c));
        lines.push_back(spec->data().value_or(""));
        std::string data = joinLines(lines);
        if (trailing)
            data += "  # " + *trailing;
        spec->set("data", data);
        return spec;
    }
    std::string text = joinLines(all);
    if (spec->hasIcons())
        if (const Json& icons = spec->obj["icons"]; icons.contains("comment") && icons["comment"].contains("text"))
            if (const std::string prev = icons["comment"]["text"].get<std::string>(); !prev.empty())
                text += "\n" + prev;
    spec->set("icons", Json{{"comment", Json{{"text", text}, {"pinned", false}}}});
    return spec;
}

bool compatible(const Check& out, const Check& input)
{
    if (!out || !input)
        return true;
    for (const std::string& c : *out)
        if (std::ranges::find(*input, c) != input->end())
            return true;
    return false;
}

bool isLiteralType(const std::string& type)
{
    return type == "math_number" || type == "text" || type == "logic_boolean" || type == "color_literal";
}

SpecInput valueInput(const Built& b)
{
    if (isLiteralType(b.spec->type()))
        return {nullptr, b.spec};
    return {b.spec, nullptr};
}

std::string flatten(std::string_view text)
{
    // .replace(/\s*\n\s*/g, " ")
    std::string out;
    std::size_t i = 0;
    while (i < text.size())
    {
        std::size_t j = i;
        while (j < text.size() && std::isspace(static_cast<unsigned char>(text[j])) && text[j] != '\n')
            ++j;
        if (j < text.size() && text[j] == '\n')
        {
            while (j < text.size() && std::isspace(static_cast<unsigned char>(text[j])))
                ++j;
            // Trailing spaces before the line break went with it.
            while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back())))
                out.pop_back();
            out += ' ';
            i = j;
            continue;
        }
        out += text[i++];
    }
    return out;
}

Built rawExpr(const Expr& e, Ctx& ctx)
{
    return {withFields("raw_python_expr", Json{{"CODE", flatten(python::exprText(ctx.src, e))}}), std::nullopt};
}

/// Blocks nothing can follow (no next connection): `break` / `continue`, `quit the program`.
bool endsChain(const SpecPtr& spec, const Ctx& ctx)
{
    return spec->type() == "controls_flow_statements" || ctx.tpl->noNext.contains(spec->type());
}

int rawCount(const SpecPtr& spec)
{
    int n = 0;
    walkSpecs(spec, [&](const SpecPtr& b) {
        if (b->type() == "raw_python" || b->type() == "raw_python_expr")
            ++n;
    });
    return n;
}

bool less(const std::vector<double>& a, const std::vector<double>& b)
{
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i])
            return a[i] < b[i];
    return false;
}

bool isCall(const Stmt& s, std::string_view obj, std::string_view attr)
{
    if (s.kind != StmtKind::Expr || s.value->kind != ExprKind::Call)
        return false;
    const Expr& f = *s.value->left;
    return f.kind == ExprKind::Attribute && f.text == attr && f.left->kind == ExprKind::Name && f.left->text == obj;
}

bool hasScreenUpdate(const std::vector<StmtPtr>& body)
{
    return std::ranges::any_of(body, [](const StmtPtr& s) { return isCall(*s, "lv", "timer_handler"); });
}

bool hasLoopExit(const std::vector<StmtPtr>& stmts)
{
    for (const StmtPtr& s : stmts)
    {
        if (s->kind == StmtKind::Break || s->kind == StmtKind::Continue)
            return true;
        if (s->kind == StmtKind::If && (hasLoopExit(s->body) || hasLoopExit(s->orelse)))
            return true;
        if (s->kind == StmtKind::Raw && s->exits)
            return true;
    }
    return false;
}

// ── Templates ────────────────────────────────────────────────────────────────────────────────

/// Whether the generator leaves `child` unwrapped where it may add `wrapper(...)`.
bool keepsBare(const std::string& wrapper, const Built& child)
{
    if (wrapper == "str")
        return child.check && !child.check->empty() && std::ranges::all_of(*child.check, [](const std::string& c) { return c == "String"; });
    double num = NAN;
    if (child.spec->type() == "math_number" && child.spec->has("fields") && child.spec->obj["fields"].contains("NUM"))
    {
        const Json& v = child.spec->obj["fields"]["NUM"];
        num = v.is_number() ? v.get<double>() : NAN;
    }
    return wrapper == "int" ? (std::isfinite(num) && std::trunc(num) == num) : !std::isnan(num);
}

struct FromTemplate
{
    SpecPtr spec;
    bool ok = true;
    bool exact = true;
};

std::optional<FromTemplate> fromTemplate(const Template& tpl, const Bindings& b, Ctx& ctx)
{
    SpecPtr spec = makeSpec(tpl.type);
    Json fields = tpl.fields;
    for (const auto& [name, kind] : tpl.fieldCaptures)
    {
        const auto it = b.fields.find(name);
        if (it == b.fields.end())
            continue;
        const std::string& v = it->second;
        if (kind == 'v')
        {
            if (!isVar(ctx, v))
                return std::nullopt;
            const auto t = tpl.varTypes.find(name);
            const std::string type = t != tpl.varTypes.end() ? t->second : std::string();
            const auto prev = ctx.varTypes.find(v);
            if (!type.empty() && prev != ctx.varTypes.end() && prev->second != type)
                return std::nullopt;
            ctx.vars.add(v);
            if (!type.empty())
                ctx.varTypes[v] = type;
            fields[name] = Json{{"id", v}};
        }
        else if (kind == 'n')
            fields[name] = jsonNumber(jsStringToNumber(v).value_or(NAN));
        else
            fields[name] = v;
    }
    if (!fields.empty())
        spec->set("fields", fields);
    if (tpl.extraState)
        spec->set("extraState", *tpl.extraState);
    FromTemplate out{spec};
    std::vector<std::pair<std::string, SpecInput>> inputs;
    for (const auto& [ph, check] : tpl.valueInputs)
    {
        const auto e = b.values.find(ph);
        if (e == b.values.end())
            continue;
        Built child = translateExpr(e->second, ctx);
        if (!compatible(child.check, check))
        {
            out.ok = false;
            child = rawExpr(*e->second, ctx);
        }
        if (const auto wrapper = b.bare.find(ph); wrapper != b.bare.end() && !keepsBare(wrapper->second, child))
            out.exact = false;
        inputs.emplace_back(ph, valueInput(child));
    }
    for (const std::string& name : tpl.stmtInputs)
    {
        const auto body = b.stmts.find(name);
        if (body == b.stmts.end())
            continue;
        if (SpecPtr c = translateBody(body->second, ctx))
            inputs.emplace_back(name, SpecInput{c, nullptr});
        static const std::set<std::string, std::less<>> loops = {"controls_whileUntil", "controls_for", "controls_forEach", "controls_repeat_ext"};
        if (loops.contains(tpl.type))
            ctx.loopFixes.push_back({spec, name, hasScreenUpdate(body->second)});
    }
    for (auto& [name, input] : inputs)
        spec->setInput(name, std::move(input));
    return out;
}

/// Generated names may be renamed: only when the source uses them nowhere else.
bool localsFree(const Match& m, const std::vector<StmtPtr>& ss, const Ctx& ctx)
{
    if (m.b.locals.empty())
        return true;
    const std::string_view span = ss.empty() ? std::string_view() : std::string_view(ctx.src).substr(ss.front()->start, ss.back()->end - ss.front()->start);
    std::map<std::string, int, std::less<>> inSpan;
    for (const python::Tok& t : python::lexPython(span))
        if (t.type == python::TokType::Name)
            ++inSpan[t.value];
    for (const auto& [local, name] : m.b.locals)
    {
        const auto total = ctx.nameCounts.find(name);
        const auto here = inSpan.find(name);
        if ((total == ctx.nameCounts.end() ? 0 : total->second) != (here == inSpan.end() ? 0 : here->second))
            return false;
    }
    return true;
}

struct StmtMatch
{
    SpecPtr spec;
    std::size_t count = 0;
};

std::optional<StmtMatch> tryStmtTemplates(const std::vector<StmtPtr>& ss, Ctx& ctx, bool multi)
{
    if (ss.empty())
        return std::nullopt;
    std::vector<const Template*> cands;
    for (const std::string& k : lookupKeys(stmtSig(*ss[0])))
        if (const auto it = ctx.tpl->index.find("S|" + k); it != ctx.tpl->index.end())
            for (const Template* t : it->second)
                if ((t->stmts.size() > 1) == multi)
                    cands.push_back(t);
    if (cands.empty())
        return std::nullopt;
    std::optional<StmtMatch> best;
    std::vector<double> bestRank;
    const std::vector<Match> matches = matchStmtsAll(cands, ss, ctx.env);
    for (std::size_t i = 0; i < matches.size(); ++i)
    {
        const Match& m = matches[i];
        const std::size_t n = m.tpl->stmts.size();
        if (multi && std::any_of(ss.begin() + 1, ss.begin() + static_cast<std::ptrdiff_t>(n), [](const StmtPtr& x) { return !x->comments.empty(); }))
            continue;
        if (!localsFree(m, std::vector<StmtPtr>(ss.begin(), ss.begin() + static_cast<std::ptrdiff_t>(n)), ctx))
            continue;
        const auto built = fromTemplate(*m.tpl, m.b, ctx);
        if (!built || !built->ok)
            continue;
        const std::vector<double> rank = {-static_cast<double>(n), built->exact ? 0.0 : 1.0, static_cast<double>(rawCount(built->spec)), static_cast<double>(i)};
        if (!best || less(rank, bestRank))
        {
            best = StmtMatch{built->spec, n};
            bestRank = rank;
        }
    }
    return best;
}

// ── Expressions ──────────────────────────────────────────────────────────────────────────────

bool isNonDecimal(const std::string& raw)
{
    return raw.size() >= 2 && raw[0] == '0' && std::string_view("xXbBoO").find(raw[1]) != std::string_view::npos;
}

SpecPtr procCall(const Expr& c, Ctx& ctx, const char* type)
{
    const Proc& p = ctx.procs.at(c.left->text);
    if (!c.keywords.empty() || c.items.size() != p.params.size())
        return nullptr;
    SpecPtr spec = makeSpec(type);
    spec->set("extraState", Json{{"name", c.left->text}, {"params", p.params}});
    spec->ensureInputs();
    for (std::size_t i = 0; i < c.items.size(); ++i)
        spec->setInput("ARG" + std::to_string(i), valueInput(translateExpr(c.items[i], ctx)));
    return spec;
}

Built translateExprUncached(const ExprPtr& ep, Ctx& ctx)
{
    const Expr& e = *ep;
    switch (e.kind)
    {
    case ExprKind::Num:
    {
        if (e.raw.size() >= 2 && e.raw[0] == '0' && (e.raw[1] == 'x' || e.raw[1] == 'X') && e.number <= 0xffffff)
        {
            // e.value.toString(16).padStart(6, "0").toUpperCase()
            std::string hex;
            double m = e.number;
            if (m == 0)
                hex = "0";
            while (m >= 1)
            {
                hex.insert(hex.begin(), "0123456789ABCDEF"[static_cast<int>(std::fmod(m, 16))]);
                m = std::floor(m / 16);
            }
            while (hex.size() < 6)
                hex.insert(hex.begin(), '0');
            return {withFields("lvgl_hex_color", Json{{"HEX", hex}}), Check(std::vector<std::string>{"Number"})};
        }
        if (!isNonDecimal(e.raw))
            return {withFields("math_number", Json{{"NUM", jsonNumber(e.number)}}), Check(std::vector<std::string>{"Number"})};
        break;
    }
    case ExprKind::Str: return {withFields("text", Json{{"TEXT", e.text}}), Check(std::vector<std::string>{"String"})};
    case ExprKind::Const:
        if (e.text == "None")
            return {makeSpec("logic_null"), std::nullopt};
        return {withFields("logic_boolean", Json{{"BOOL", e.text == "True" ? "TRUE" : "FALSE"}}), Check(std::vector<std::string>{"Boolean"})};
    case ExprKind::UnaryOp:
        if (e.text == "-" && e.left->kind == ExprKind::Num && !isNonDecimal(e.left->raw))
            return {withFields("math_number", Json{{"NUM", jsonNumber(-e.left->number)}}), Check(std::vector<std::string>{"Number"})};
        break;
    case ExprKind::List:
    {
        SpecPtr spec = makeSpec("lists_create_with");
        spec->set("extraState", Json{{"itemCount", e.items.size()}});
        spec->ensureInputs();
        for (std::size_t i = 0; i < e.items.size(); ++i)
            spec->setInput("ADD" + std::to_string(i), valueInput(translateExpr(e.items[i], ctx)));
        return {spec, Check(std::vector<std::string>{"Array"})};
    }
    case ExprKind::Name:
        if (isVar(ctx, e.text))
        {
            ctx.vars.add(e.text);
            return {withFields("variables_get", Json{{"VAR", Json{{"id", e.text}}}}), std::nullopt};
        }
        break;
    case ExprKind::Call:
        if (e.left->kind == ExprKind::Name)
            if (const auto p = ctx.procs.find(e.left->text); p != ctx.procs.end() && p->second.returns)
                if (SpecPtr call = procCall(e, ctx, "procedures_callreturn"))
                    return {call, std::nullopt};
        break;
    case ExprKind::Opaque:
    case ExprKind::Tuple:
    case ExprKind::Dict:
    case ExprKind::Slice: return rawExpr(e, ctx);
    default: break;
    }
    std::vector<const Template*> cands;
    for (const std::string& k : lookupKeys(exprSig(e)))
        if (const auto it = ctx.tpl->index.find("E|" + k); it != ctx.tpl->index.end())
            cands.insert(cands.end(), it->second.begin(), it->second.end());
    // Prefer what the generator writes back exactly, then the least raw code, then a match
    // whose inputs all fit; ties keep the matcher's order.
    std::optional<Built> best;
    std::vector<double> bestRank;
    const std::vector<Match> matches = matchExprAll(cands, ep, ctx.env);
    for (std::size_t i = 0; i < matches.size(); ++i)
    {
        const Match& m = matches[i];
        const auto built = fromTemplate(*m.tpl, m.b, ctx);
        if (!built)
            continue;
        const std::vector<double> rank = {built->exact ? 0.0 : 1.0, static_cast<double>(rawCount(built->spec)), built->ok ? 0.0 : 1.0, static_cast<double>(i)};
        if (!best || less(rank, bestRank))
        {
            best = Built{built->spec, m.tpl->outputCheck};
            bestRank = rank;
        }
    }
    return best ? *best : rawExpr(e, ctx);
}

Built translateExpr(const ExprPtr& e, Ctx& ctx);

/// Value input of type `check` for `e`: a raw expression when its block doesn't fit there.
SpecInput checkedInput(const ExprPtr& e, Ctx& ctx, std::vector<std::string> check)
{
    const Built b = translateExpr(e, ctx);
    return valueInput(compatible(b.check, Check(std::move(check))) ? b : rawExpr(*e, ctx));
}

Built translateExpr(const ExprPtr& e, Ctx& ctx)
{
    if (const auto it = ctx.memo.find(e.get()); it != ctx.memo.end())
        return it->second.second;
    Built built = translateExprUncached(e, ctx);
    ctx.memo[e.get()] = {e, built};
    return built;
}

// ── Statements ───────────────────────────────────────────────────────────────────────────────

std::optional<double> intLit(const Expr& e)
{
    if (e.kind == ExprKind::Num && std::isfinite(e.number) && std::trunc(e.number) == e.number && e.raw.find_first_of(".eE") == std::string::npos)
        return e.number;
    if (e.kind == ExprKind::UnaryOp && e.text == "-" && e.left->kind == ExprKind::Num)
        if (const auto v = intLit(*e.left))
            return -*v;
    return std::nullopt;
}

std::string blocklyRange(double from, double to, double by)
{
    by = std::abs(by);
    if (from <= to)
    {
        const double stop = to + 1;
        std::string r = from == 0 && by == 1 ? jsNumberToString(stop) : jsNumberToString(from) + ", " + jsNumberToString(stop);
        if (by != 1)
            r += ", " + jsNumberToString(by);
        return r;
    }
    return jsNumberToString(from) + ", " + jsNumberToString(to - 1) + ", -" + jsNumberToString(by);
}

std::string noSpace(std::string_view s)
{
    std::string out;
    for (char c : s)
        if (!std::isspace(static_cast<unsigned char>(c)))
            out += c;
    return out;
}

SpecPtr translateFor(const StmtPtr& sp, Ctx& ctx)
{
    const Stmt& s = *sp;
    if (!s.orelse.empty() || s.target->kind != ExprKind::Name)
        return rawStmt(s, ctx);
    const std::string v = s.target->text;
    const Expr& it = *s.iter;
    if (it.kind == ExprKind::Call && it.left->kind == ExprKind::Name && it.left->text == "range" && it.keywords.empty() && !it.items.empty() && it.items.size() <= 3)
    {
        std::vector<std::optional<double>> nums;
        for (const ExprPtr& a : it.items)
            nums.push_back(intLit(*a));
        // `repeat N times` writes `for count in range(N)`.
        const bool countName = v.starts_with("count") && std::all_of(v.begin() + 5, v.end(), [](char c) { return c >= '0' && c <= '9'; });
        const auto nc = ctx.nameCounts.find(v);
        if (countName && nc != ctx.nameCounts.end() && nc->second == 1 && it.items.size() == 1)
        {
            const ExprPtr& a = it.items[0];
            ExprPtr times;
            if (nums[0])
                times = a;
            else if (a->kind == ExprKind::Call && a->left->kind == ExprKind::Name && a->left->text == "int" && a->items.size() == 1 && a->keywords.empty())
                times = a->items[0];
            if (times)
            {
                SpecPtr spec = makeSpec("controls_repeat_ext");
                spec->setInput("TIMES", checkedInput(times, ctx, {"Number"}));
                return loopBody(spec, s.body, ctx);
            }
        }
        if (std::ranges::all_of(nums, [](const auto& n) { return n.has_value(); }) && isVar(ctx, v))
        {
            const double a = *nums[0];
            const double start = it.items.size() == 1 ? 0 : a;
            const double stop = it.items.size() == 1 ? a : *nums[1];
            const double step = it.items.size() == 3 ? *nums[2] : 1;
            if (step != 0)
            {
                const double to = step > 0 ? stop - 1 : stop + 1;
                std::string srcRange;
                for (std::size_t i = 0; i < it.items.size(); ++i)
                    srcRange += (i ? "," : "") + noSpace(python::exprText(ctx.src, *it.items[i]));
                if (noSpace(blocklyRange(start, to, step)) == srcRange && (step > 0 ? start <= to : start >= to))
                {
                    ctx.vars.add(v);
                    const auto num = [](double n) { return SpecInput{nullptr, withFields("math_number", Json{{"NUM", jsonNumber(n)}})}; };
                    SpecPtr spec = withFields("controls_for", Json{{"VAR", Json{{"id", v}}}});
                    spec->setInput("FROM", num(start));
                    spec->setInput("TO", num(to));
                    spec->setInput("BY", num(std::abs(step)));
                    return loopBody(spec, s.body, ctx);
                }
            }
        }
    }
    if (!isVar(ctx, v))
        return rawStmt(s, ctx);
    ctx.vars.add(v);
    SpecPtr spec = withFields("controls_forEach", Json{{"VAR", Json{{"id", v}}}});
    spec->setInput("LIST", checkedInput(s.iter, ctx, {"Array"}));
    return loopBody(spec, s.body, ctx);
}

SpecPtr translateIf(const StmtPtr& s, Ctx& ctx)
{
    SpecPtr spec = makeSpec("controls_if");
    spec->ensureInputs();
    const Stmt* cur = s.get();
    int n = 0;
    bool hasElse = false;
    for (;;)
    {
        spec->setInput("IF" + std::to_string(n), checkedInput(cur->test, ctx, {"Boolean"}));
        if (SpecPtr body = translateBody(cur->body, ctx))
            spec->setInput("DO" + std::to_string(n), {body, nullptr});
        ++n;
        const auto& o = cur->orelse;
        if (o.size() == 1 && o[0]->kind == StmtKind::If && o[0]->elif)
        {
            cur = o[0].get();
            continue;
        }
        if (!o.empty())
        {
            hasElse = true;
            if (SpecPtr e = translateBody(o, ctx))
                spec->setInput("ELSE", {e, nullptr});
        }
        break;
    }
    if (n > 1 || hasElse)
    {
        Json state = Json::object();
        if (n > 1)
            state["elseIfCount"] = n - 1;
        if (hasElse)
            state["hasElse"] = true;
        spec->set("extraState", state);
    }
    return spec;
}

SpecPtr loopBody(SpecPtr spec, const std::vector<StmtPtr>& body, Ctx& ctx)
{
    if (SpecPtr c = translateBody(body, ctx))
        spec->setInput("DO", {c, nullptr});
    ctx.loopFixes.push_back({spec, "DO", hasScreenUpdate(body)});
    return spec;
}

SpecPtr translateStmt(const StmtPtr& sp, Ctx& ctx)
{
    const Stmt& s = *sp;
    switch (s.kind)
    {
    case StmtKind::Global:
        // The generator writes the `global` a function needs; at module level it does nothing.
        if (std::ranges::all_of(s.names, [&](const std::string& n) { return ctx.variableNames.contains(n); }) && s.comments.empty() && !s.trailing)
        {
            for (const std::string& n : s.names)
                if (ctx.globals)
                    ctx.globals->add(n);
            return nullptr;
        }
        return rawStmt(s, ctx);
    case StmtKind::Raw:
    case StmtKind::Comment:
    case StmtKind::Import:
    case StmtKind::ImportFrom:
    case StmtKind::FunctionDef:
    case StmtKind::Return:
    case StmtKind::Pass: return rawStmt(s, ctx);
    case StmtKind::Break:
    case StmtKind::Continue: return withFields("controls_flow_statements", Json{{"FLOW", s.kind == StmtKind::Break ? "BREAK" : "CONTINUE"}});
    case StmtKind::Expr:
    {
        const Expr& v = *s.value;
        if (v.kind == ExprKind::Call && v.left->kind == ExprKind::Name)
            if (const auto p = ctx.procs.find(v.left->text); p != ctx.procs.end() && !p->second.returns)
                if (SpecPtr call = procCall(v, ctx, "procedures_callnoreturn"))
                    return call;
        if (auto t = tryStmtTemplates({sp}, ctx, false))
            return t->spec;
        return rawStmt(s, ctx);
    }
    case StmtKind::Assign:
    {
        if (auto t = tryStmtTemplates({sp}, ctx, false))
            return t->spec;
        const Expr& target = *s.targets[0];
        if (s.targets.size() == 1 && target.kind == ExprKind::Name && isVar(ctx, target.text))
        {
            ctx.vars.add(target.text);
            SpecPtr spec = withFields("variables_set", Json{{"VAR", Json{{"id", target.text}}}});
            spec->setInput("VALUE", valueInput(translateExpr(s.value, ctx)));
            return spec;
        }
        return rawStmt(s, ctx);
    }
    case StmtKind::AugAssign:
    {
        if (auto t = tryStmtTemplates({sp}, ctx, false))
            return t->spec;
        static const std::map<std::string, std::string, std::less<>> ops = {{"+", "ADD"}, {"-", "MINUS"}, {"*", "MULTIPLY"}, {"/", "DIVIDE"}, {"**", "POWER"}};
        if (s.target->kind != ExprKind::Name || !isVar(ctx, s.target->text) || (!ops.contains(s.op) && s.op != "%"))
            return rawStmt(s, ctx);
        const std::string name = s.target->text;
        ctx.vars.add(name);
        SpecPtr get = withFields("variables_get", Json{{"VAR", Json{{"id", name}}}});
        const SpecInput rhs = checkedInput(s.value, ctx, {"Number"});
        SpecPtr value;
        if (s.op == "%")
        {
            value = makeSpec("math_modulo");
            value->setInput("DIVIDEND", {get, nullptr});
            value->setInput("DIVISOR", rhs);
        }
        else
        {
            value = withFields("math_arithmetic", Json{{"OP", ops.at(s.op)}});
            value->setInput("A", {get, nullptr});
            value->setInput("B", rhs);
        }
        SpecPtr spec = makeSpec("variables_set");
        spec->set("data", "aug");
        spec->set("fields", Json{{"VAR", Json{{"id", name}}}});
        spec->setInput("VALUE", {value, nullptr});
        return spec;
    }
    case StmtKind::If:
        if (auto t = tryStmtTemplates({sp}, ctx, false))
            return t->spec;
        return translateIf(sp, ctx);
    case StmtKind::While:
    {
        if (auto t = tryStmtTemplates({sp}, ctx, false))
            return t->spec;
        if (!s.orelse.empty())
            return rawStmt(s, ctx);
        const bool until = s.test->kind == ExprKind::UnaryOp && s.test->text == "not";
        const ExprPtr test = until ? s.test->left : s.test;
        SpecPtr spec = withFields("controls_whileUntil", Json{{"MODE", until ? "UNTIL" : "WHILE"}});
        spec->setInput("BOOL", checkedInput(test, ctx, {"Boolean"}));
        return loopBody(spec, s.body, ctx);
    }
    case StmtKind::For:
        if (auto t = tryStmtTemplates({sp}, ctx, false))
            return t->spec;
        return translateFor(sp, ctx);
    }
    return rawStmt(s, ctx);
}

SpecPtr translateBody(const std::vector<StmtPtr>& stmts, Ctx& ctx)
{
    std::vector<SpecPtr> specs;
    /// The statements each spec was made from.
    std::vector<std::vector<StmtPtr>> origins;
    std::function<void(SpecPtr, std::vector<StmtPtr>)> push = [&](SpecPtr b, std::vector<StmtPtr> from) {
        SpecPtr prev = specs.empty() ? nullptr : specs.back();
        if (prev && endsChain(prev, ctx))
        {
            // Code after `break` (or the like) has no place below its block: the block stays
            // as written Python, which may be followed.
            specs.pop_back();
            std::vector<StmtPtr> src = std::move(origins.back());
            origins.pop_back();
            std::vector<std::string> lines;
            for (const StmtPtr& x : src)
                lines.push_back(rawStmt(*x, ctx)->data().value_or(""));
            push(raw(joinLines(lines)), src);
            prev = specs.back();
        }
        if (b->type() == "raw_python" && prev && prev->type() == "raw_python" && !prev->hasIcons() && !b->hasIcons())
        {
            prev->set("data", prev->data().value_or("") + "\n" + b->data().value_or(""));
            origins.back().insert(origins.back().end(), from.begin(), from.end());
        }
        else
        {
            specs.push_back(b);
            origins.push_back(std::move(from));
        }
    };
    for (std::size_t i = 0; i < stmts.size();)
    {
        const StmtPtr& s = stmts[i];
        if (s->kind == StmtKind::Comment)
        {
            push(rawStmt(*s, ctx), {s});
            ++i;
            continue;
        }
        if (s->kind == StmtKind::Pass && s->comments.empty() && !s->trailing)
        {
            ++i;
            continue;
        }
        // Templates of several statements (LVGL widgets).
        if (auto multi = tryStmtTemplates(std::vector<StmtPtr>(stmts.begin() + static_cast<std::ptrdiff_t>(i), stmts.end()), ctx, true))
        {
            const std::size_t n = multi->count;
            std::vector<std::string> trailing;
            for (std::size_t k = i; k < i + n; ++k)
                if (stmts[k]->trailing)
                    trailing.push_back(*stmts[k]->trailing);
            std::optional<std::string> joined;
            if (!trailing.empty())
            {
                std::string t;
                for (std::size_t k = 0; k < trailing.size(); ++k)
                    t += (k ? " " : "") + trailing[k];
                joined = t;
            }
            push(withComments(multi->spec, s->comments, joined), std::vector<StmtPtr>(stmts.begin() + static_cast<std::ptrdiff_t>(i), stmts.begin() + static_cast<std::ptrdiff_t>(i + n)));
            i += n;
            continue;
        }
        if (SpecPtr b = translateStmt(s, ctx))
            push(b->type() == "raw_python" ? b : withComments(b, s->comments, s->trailing), {s});
        ++i;
    }
    return chain(specs);
}

// ── Functions ────────────────────────────────────────────────────────────────────────────────

SpecPtr functionBody(Ctx& ctx, const std::vector<StmtPtr>& stmts)
{
    OrderedSet* outer = ctx.globals;
    OrderedSet globals;
    ctx.globals = &globals;
    SpecPtr c = translateBody(stmts, ctx);
    ctx.globals = outer;
    std::set<std::string, std::less<>> written;
    walkSpecs(c, [&](const SpecPtr& b) {
        if (b->type() == "variables_get" || b->type() == "raw_python" || !b->has("fields"))
            return;
        for (const auto& [k, v] : b->obj["fields"].items())
            if (v.is_object() && v.contains("id") && v["id"].is_string())
                written.insert(v["id"].get<std::string>());
    });
    std::vector<std::string> rest;
    for (const std::string& n : globals.items)
        if (!written.contains(n))
            rest.push_back(n);
    if (rest.empty())
        return c;
    std::string g = "global " + joinLines(rest, ", ");
    if (c && c->type() == "raw_python" && !c->hasIcons())
    {
        c->set("data", g + "\n" + c->data().value_or(""));
        return c;
    }
    return c ? chain({raw(g), c}) : chain({raw(g)});
}

std::optional<std::string> functionData(Ctx& ctx, const Stmt& def, bool withName)
{
    std::vector<std::string> locals;
    if (const auto it = ctx.fnLocals.find(def.name); it != ctx.fnLocals.end())
        for (const std::string& n : it->second)
            if (ctx.vars.has(n))
                locals.push_back(n);
    if (!withName && locals.empty())
        return std::nullopt;
    Json data = Json::object();
    if (withName)
        data["name"] = def.name;
    if (!locals.empty())
        data["locals"] = locals;
    return jsonText(data);
}

std::map<std::string, std::vector<std::string>, std::less<>> functionLocals(const std::vector<StmtPtr>& body)
{
    std::map<std::string, std::vector<std::string>, std::less<>> out;
    for (const StmtPtr& d : body)
    {
        if (d->kind != StmtKind::FunctionDef)
            continue;
        std::set<std::string, std::less<>> declared;
        OrderedSet assigned;
        const std::function<void(const ExprPtr&)> add = [&](const ExprPtr& e) {
            if (e->kind == ExprKind::Name)
                assigned.add(e->text);
            else if (e->kind == ExprKind::Tuple || e->kind == ExprKind::List)
                for (const ExprPtr& x : e->items)
                    add(x);
        };
        walkStmts(d->body, [&](const StmtPtr& s) {
            if (s->kind == StmtKind::Global)
                declared.insert(s->names.begin(), s->names.end());
            else if (s->kind == StmtKind::Assign)
                for (const ExprPtr& t : s->targets)
                    add(t);
            else if (s->kind == StmtKind::AugAssign || s->kind == StmtKind::For)
                add(s->target);
        });
        std::vector<std::string> locals;
        for (const std::string& n : assigned.items)
            if (!declared.contains(n) && std::ranges::find(d->params, n) == d->params.end())
                locals.push_back(n);
        out[d->name] = locals;
    }
    return out;
}

std::optional<Hat> buttonHat(const Stmt& def, Ctx& ctx)
{
    if (def.decorators.size() != 1 || !def.params.empty())
        return std::nullopt;
    const Expr& d = *def.decorators[0];
    if (d.kind != ExprKind::Call || d.items.size() != 1 || !d.keywords.empty() || d.items[0]->kind != ExprKind::Str)
        return std::nullopt;
    const Expr& f = *d.left;
    if (f.kind != ExprKind::Attribute || f.text != "on" || f.left->kind != ExprKind::Attribute || f.left->text != "buttons" || f.left->left->kind != ExprKind::Name ||
        f.left->left->text != "hub")
        return std::nullopt;
    const std::string btn = d.items[0]->text;
    if (btn != "center" && btn != "up" && btn != "down" && btn != "left" && btn != "right")
        return std::nullopt;
    SpecPtr c = functionBody(ctx, def.body);
    return Hat{btn, functionData(ctx, def, true), withComments(c, def.comments, def.trailing)};
}

std::optional<Hat> netHat(const Stmt& def, Ctx& ctx)
{
    if (def.decorators.size() != 1 || def.params != netHandlerParams())
        return std::nullopt;
    const Expr& d = *def.decorators[0];
    if (d.kind != ExprKind::Call || d.items.size() != 1 || !d.keywords.empty() || d.items[0]->kind != ExprKind::Str)
        return std::nullopt;
    const Expr& f = *d.left;
    if (f.kind != ExprKind::Attribute || f.text != "on" || f.left->kind != ExprKind::Attribute || f.left->text != "net" || f.left->left->kind != ExprKind::Name ||
        f.left->left->text != "hub")
        return std::nullopt;
    const std::string msg = d.items[0]->text;
    if (msg.empty())
        return std::nullopt;
    SpecPtr c = functionBody(ctx, def.body);
    return Hat{msg, functionData(ctx, def, true), withComments(c, def.comments, def.trailing)};
}

std::optional<Hat> sceneHat(const Stmt& def, const std::string& module, const std::string& widget, Ctx& ctx)
{
    const SceneWidgetInfo* info = sceneWidget(ctx, module, widget);
    if (!info || !def.decorators.empty())
        return std::nullopt;
    std::vector<std::string> expected;
    for (const std::string& a : eventArgs(info->kind))
        expected.push_back("ev_" + a);
    if (def.params != expected)
        return std::nullopt;
    std::vector<StmtPtr> body;
    for (const StmtPtr& s : def.body)
    {
        const bool prelude = s->kind == StmtKind::Assign && s->targets.size() == 1 && s->targets[0]->kind == ExprKind::Name &&
                             (s->targets[0]->text == "ev_index" || s->targets[0]->text == "ev_text" || s->targets[0]->text == "ev_value") &&
                             std::ranges::find(expected, s->targets[0]->text) == expected.end();
        if (!prelude)
            body.push_back(s);
    }
    SpecPtr c = functionBody(ctx, body);
    return Hat{module + "." + widget, functionData(ctx, def, true), withComments(c, def.comments, def.trailing)};
}

SpecPtr procedure(const Stmt& def, Ctx& ctx)
{
    const Proc p = ctx.procs.at(def.name);
    for (const std::string& n : p.params)
        if (!ctx.variableNames.contains(n))
            return nullptr;
    for (const std::string& n : p.params)
        ctx.vars.add(n);
    std::vector<StmtPtr> body = def.body;
    SpecPtr spec = makeSpec(p.returns ? "procedures_defreturn" : "procedures_defnoreturn");
    spec->set("fields", Json{{"NAME", def.name}});
    if (!p.params.empty())
    {
        Json params = Json::array();
        for (const std::string& n : p.params)
            params.push_back(Json{{"name", n}, {"id", n}});
        spec->set("extraState", Json{{"params", params}});
    }
    spec->ensureInputs();
    if (p.returns)
    {
        std::size_t i = body.size();
        while (i-- > 0)
            if (body[i]->kind != StmtKind::Comment)
                break;
        const StmtPtr ret = body[i];
        body.erase(body.begin() + static_cast<std::ptrdiff_t>(i));
        spec->setInput("RETURN", valueInput(translateExpr(ret->value, ctx)));
    }
    if (SpecPtr c = functionBody(ctx, body))
        spec->setInput("STACK", {c, nullptr});
    if (const auto data = functionData(ctx, def, false))
        spec->set("data", *data);
    return withComments(spec, def.comments, def.trailing);
}

/// Body of a final `while True:` that is the `repeat forever` hat's loop, else nothing.
std::optional<std::vector<StmtPtr>> foreverBody(const Stmt& s, Ctx& ctx)
{
    if (s.test->kind != ExprKind::Const || s.test->text != "True" || !s.orelse.empty() || !s.comments.empty() || s.trailing)
        return std::nullopt;
    if (hasLoopExit(s.body))
        return std::nullopt;
    std::vector<StmtPtr> code;
    for (const StmtPtr& x : s.body)
        if (x->kind != StmtKind::Comment)
            code.push_back(x);
    if (code.empty())
        return std::nullopt;
    const StmtPtr tail = code.back();
    const auto without = [&](const StmtPtr& drop) {
        std::vector<StmtPtr> out;
        for (const StmtPtr& x : s.body)
            if (x != drop)
                out.push_back(x);
        return out;
    };
    if (isCall(*tail, "time", "sleep_ms") && tail->value->items.size() == 1 && tail->value->items[0]->kind == ExprKind::Num && tail->value->items[0]->number == 10 &&
        tail->comments.empty() && !tail->trailing)
        return without(tail);
    if (isCall(*tail, "time", "sleep"))
        return s.body;
    // LVGL adds its screen update after a final `wait`.
    const StmtPtr prev = code.size() >= 2 ? code[code.size() - 2] : nullptr;
    if (ctx.lvgl && isCall(*tail, "lv", "timer_handler") && prev && isCall(*prev, "time", "sleep") && tail->comments.empty())
        return without(tail);
    return std::nullopt;
}

struct Device
{
    std::string port;
    std::optional<std::string> kind;
};

/// `hub.ports.X.device(devices.cls)` / `hub.ports.X.device()`.
std::optional<Device> deviceCall(const Expr& e)
{
    if (e.kind != ExprKind::Call || !e.keywords.empty() || e.items.size() > 1)
        return std::nullopt;
    const Expr& f = *e.left;
    if (f.kind != ExprKind::Attribute || f.text != "device")
        return std::nullopt;
    const Expr& p = *f.left;
    if (p.kind != ExprKind::Attribute || p.text.size() != 1 || p.text[0] < 'A' || p.text[0] > 'D' || p.left->kind != ExprKind::Attribute || p.left->text != "ports" ||
        p.left->left->kind != ExprKind::Name || p.left->left->text != "hub")
        return std::nullopt;
    Device d{p.text, std::nullopt};
    if (e.items.empty())
        return d;
    const Expr& a = *e.items[0];
    std::optional<std::string> cls;
    if (a.kind == ExprKind::Attribute && a.left->kind == ExprKind::Name && a.left->text == "devices")
        cls = a.text;
    else if (a.kind == ExprKind::Attribute && a.left->kind == ExprKind::Attribute && a.left->text == "devices" && a.left->left->kind == ExprKind::Name &&
             a.left->left->text == "lpf2")
        cls = a.text;
    const auto kind = cls ? kindOfClass(*cls) : std::nullopt;
    if (!kind)
        return std::nullopt;
    d.kind = kind;
    return d;
}

struct Guard
{
    std::string name;
    std::string kind;
};

/// Older generated guard: `if not isinstance(dev_a, devices.cls):` + `raise TypeError(...)`.
std::optional<Guard> legacyGuard(const Stmt& s, std::string_view src)
{
    if (s.kind != StmtKind::If || !s.orelse.empty() || s.body.size() != 1)
        return std::nullopt;
    const Expr& t = *s.test;
    if (t.kind != ExprKind::UnaryOp || t.text != "not" || t.left->kind != ExprKind::Call)
        return std::nullopt;
    const Expr& c = *t.left;
    if (c.left->kind != ExprKind::Name || c.left->text != "isinstance" || c.items.size() != 2)
        return std::nullopt;
    const Expr& v = *c.items[0];
    const Expr& cls = *c.items[1];
    if (v.kind != ExprKind::Name || cls.kind != ExprKind::Attribute || cls.left->kind != ExprKind::Name || cls.left->text != "devices")
        return std::nullopt;
    std::optional<std::string> kind = kindOfClass(cls.text);
    if (!kind && cls.text == "motor")
        kind = "motor";
    if (!kind)
        return std::nullopt;
    const Stmt& b = *s.body[0];
    if (b.kind != StmtKind::Raw || !python::stmtText(src, b).starts_with("raise TypeError("))
        return std::nullopt;
    return Guard{v.text, *kind};
}

std::map<std::string, int, std::less<>> countAssignments(const std::vector<StmtPtr>& body)
{
    std::map<std::string, int, std::less<>> out;
    const std::function<void(const ExprPtr&)> add = [&](const ExprPtr& e) {
        if (e->kind == ExprKind::Name)
            ++out[e->text];
        else if (e->kind == ExprKind::Tuple || e->kind == ExprKind::List)
            for (const ExprPtr& x : e->items)
                add(x);
    };
    walkStmts(body, [&](const StmtPtr& s) {
        if (s->kind == StmtKind::Assign)
            for (const ExprPtr& t : s->targets)
                add(t);
        else if (s->kind == StmtKind::AugAssign || s->kind == StmtKind::For)
            add(s->target);
        else if (s->kind == StmtKind::FunctionDef)
            for (const std::string& p : s->params)
                ++out[p];
    });
    return out;
}

StmtPtr commentOnly(const Stmt& s)
{
    auto c = std::make_shared<Stmt>();
    c->kind = StmtKind::Comment;
    c->start = s.start;
    c->end = s.start;
    c->comments = s.comments;
    return c;
}

// ── Module ───────────────────────────────────────────────────────────────────────────────────

ModuleTranslation translateModule(const Module& mod, const TemplateSet& tpl, const CodegenContext& context)
{
    auto ctxPtr = std::make_shared<Ctx>();
    Ctx& ctx = *ctxPtr;
    ctx.src = mod.source;
    ctx.tpl = &tpl;
    ctx.context = &context;
    const std::string& src = ctx.src;
    for (const python::Tok& t : python::lexPython(src))
        if (t.type == python::TokType::Name)
            ++ctx.nameCounts[t.value];
    const std::vector<StmtPtr>& body = mod.body;

    std::set<std::string, std::less<>> importNames;
    walkStmts(body, [&](const StmtPtr& s) {
        if (s->kind == StmtKind::Import)
            for (const python::Alias& a : s->aliases)
                importNames.insert(a.asname ? *a.asname : a.name.substr(0, a.name.find('.')));
        if (s->kind == StmtKind::ImportFrom)
            for (const python::Alias& a : s->aliases)
                importNames.insert(a.asname ? *a.asname : a.name);
    });

    // Device handles: generated, user aliases, and the older generated form.
    std::map<std::string, std::string, std::less<>> aliases;
    std::vector<std::pair<std::string, std::vector<StmtPtr>>> aliasStmts;
    const auto setAliasStmts = [&](const std::string& name, std::vector<StmtPtr> stmts) {
        for (auto& [n, ss] : aliasStmts)
            if (n == name)
            {
                ss = std::move(stmts);
                return;
            }
        aliasStmts.emplace_back(name, std::move(stmts));
    };
    const auto assignCounts = countAssignments(body);
    std::map<std::string, std::string, std::less<>> legacy;
    for (const StmtPtr& s : body)
    {
        if (s->kind != StmtKind::Assign || s->targets.size() != 1 || s->targets[0]->kind != ExprKind::Name)
            continue;
        const std::string& name = s->targets[0]->text;
        if (const auto it = assignCounts.find(name); it == assignCounts.end() || it->second != 1)
            continue;
        const auto d = deviceCall(*s->value);
        if (!d)
            continue;
        if (d->kind)
        {
            const std::string canon = devVar(d->port, *d->kind);
            if (name != canon)
            {
                aliases[name] = canon;
                setAliasStmts(name, {s});
            }
        }
        else
            legacy[name] = d->port;
    }
    for (const StmtPtr& s : body)
    {
        const auto g = legacyGuard(*s, src);
        if (!g)
            continue;
        const auto port = legacy.find(g->name);
        if (port == legacy.end())
            continue;
        aliases[g->name] = devVar(port->second, g->kind);
        StmtPtr assign;
        for (const StmtPtr& x : body)
            if (x->kind == StmtKind::Assign && !x->targets.empty() && x->targets[0]->kind == ExprKind::Name && x->targets[0]->text == g->name)
            {
                assign = x;
                break;
            }
        setAliasStmts(g->name, {assign, s});
    }

    // Procedures, button / scene hats.
    struct SceneReg
    {
        std::string module;
        std::string widget;
        StmtPtr stmt;
    };
    std::map<std::string, SceneReg, std::less<>> sceneRegs;
    for (const StmtPtr& s : body)
    {
        if (s->kind != StmtKind::Expr || s->value->kind != ExprKind::Call)
            continue;
        const Expr& c = *s->value;
        if (c.left->kind != ExprKind::Attribute || c.left->text != "on" || c.left->left->kind != ExprKind::Name || c.items.size() != 2 || !c.keywords.empty())
            continue;
        const Expr& w = *c.items[0];
        const Expr& h = *c.items[1];
        const std::string module = c.left->left->text;
        if (w.kind != ExprKind::Str || h.kind != ExprKind::Name || !findScene(context, module) || !sceneWidget(ctx, module, w.text))
            continue;
        if (sceneRegs.contains(h.text))
            continue;
        sceneRegs[h.text] = SceneReg{module, w.text, s};
    }
    std::set<std::string, std::less<>> defNames;
    for (const StmtPtr& s : body)
    {
        if (s->kind != StmtKind::FunctionDef)
            continue;
        defNames.insert(s->name);
        if (!s->decorators.empty() || sceneRegs.contains(s->name))
            continue;
        if (isDeviceVarName(s->name) || isReserved(s->name))
            continue;
        if (tpl.knownDefs.contains(python::dump(*s, src)))
            continue;
        StmtPtr last;
        for (const StmtPtr& x : s->body)
            if (x->kind != StmtKind::Comment)
                last = x;
        ctx.procs[s->name] = Proc{s->params, last && last->kind == StmtKind::Return && last->value};
    }

    walkStmts(body, [&](const StmtPtr& s) {
        const std::function<void(const ExprPtr&)> add = [&](const ExprPtr& e) {
            if (e->kind == ExprKind::Name)
                ctx.variableNames.insert(e->text);
            else if (e->kind == ExprKind::Tuple || e->kind == ExprKind::List)
                for (const ExprPtr& x : e->items)
                    add(x);
        };
        if (s->kind == StmtKind::Assign)
            for (const ExprPtr& t : s->targets)
                add(t);
        else if (s->kind == StmtKind::AugAssign || s->kind == StmtKind::For)
            add(s->target);
        else if (s->kind == StmtKind::Global)
            ctx.variableNames.insert(s->names.begin(), s->names.end());
        else if (s->kind == StmtKind::FunctionDef && ctx.procs.contains(s->name))
            ctx.variableNames.insert(s->params.begin(), s->params.end());
    });
    for (const std::string& n : importNames)
        ctx.variableNames.erase(n);
    for (const std::string& n : defNames)
        ctx.variableNames.erase(n);
    for (const auto& [n, _] : aliases)
        ctx.variableNames.erase(n);
    for (const auto& [n, _] : legacy)
        ctx.variableNames.erase(n);
    for (const std::string& n : deviceVarNames())
        ctx.variableNames.erase(n);
    std::erase_if(ctx.variableNames, [](const std::string& n) { return isReserved(n); });
    // A procedure's parameters must be workspace variables.
    std::erase_if(ctx.procs, [&](const auto& entry) {
        return std::ranges::any_of(entry.second.params, [&](const std::string& n) { return !ctx.variableNames.contains(n); });
    });

    // Imported aliases match blocks as the full name, as long as nothing reassigns them.
    std::map<std::string, std::string, std::less<>> modAliases;
    for (const StmtPtr& s : body)
    {
        if (s->kind == StmtKind::Import)
        {
            for (const python::Alias& a : s->aliases)
                if (a.asname && *a.asname != a.name)
                    modAliases[*a.asname] = a.name;
        }
        else if (s->kind == StmtKind::ImportFrom && !s->module.starts_with('.'))
        {
            for (const python::Alias& a : s->aliases)
                if (a.name != "*")
                    modAliases[a.asname ? *a.asname : a.name] = s->module + "." + a.name;
        }
    }
    std::erase_if(modAliases, [&](const auto& entry) {
        const auto it = assignCounts.find(entry.first);
        return (it != assignCounts.end() && it->second > 0) || defNames.contains(entry.first);
    });

    ctx.env.aliases = aliases;
    ctx.env.modAliases = modAliases;
    ctx.env.source = ctx.src;
    ctx.fnLocals = functionLocals(body);
    bool importsLvgl = false;
    walkStmts(body, [&](const StmtPtr& s) {
        if (s->kind == StmtKind::Import)
            for (const python::Alias& a : s->aliases)
                if (a.name == "lvgl")
                    importsLvgl = true;
    });
    ctx.lvgl = importNames.contains("lv") || importsLvgl;

    ModuleTranslation out;
    out.ctx = ctxPtr;
    std::vector<StmtPtr> varDecls;
    std::vector<StmtPtr> mainStmts;
    std::set<const Stmt*> aliasSet;
    for (const auto& [n, ss] : aliasStmts)
        for (const StmtPtr& s : ss)
            aliasSet.insert(s.get());
    std::set<const Stmt*> sceneRegStmts;
    for (const auto& [n, r] : sceneRegs)
        sceneRegStmts.insert(r.stmt.get());
    bool inPreamble = true;
    std::size_t lastCode = body.size();
    for (std::size_t i = body.size(); i-- > 0;)
        if (body[i]->kind != StmtKind::Comment)
        {
            lastCode = i;
            break;
        }

    for (std::size_t i = 0; i < body.size(); ++i)
    {
        const StmtPtr& s = body[i];
        if (s->kind == StmtKind::Import || s->kind == StmtKind::ImportFrom)
        {
            if (!s->comments.empty())
                mainStmts.push_back(commentOnly(*s));
            out.preamble.push_back(s);
            continue;
        }
        if (aliasSet.contains(s.get()) || sceneRegStmts.contains(s.get()))
            continue;
        if (s->kind == StmtKind::Comment && std::ranges::all_of(s->comments, [](const std::string& c) {
                // /^WARN: port [A-D] used as/
                return c.size() >= 20 && c.starts_with("WARN: port ") && c[11] >= 'A' && c[11] <= 'D' && c.substr(12, 8) == " used as";
            }))
            continue;
        const std::string canon = python::dump(*s, src);
        if (tpl.knownDefs.contains(canon) && s->kind != StmtKind::FunctionDef)
        {
            if (!s->comments.empty())
                mainStmts.push_back(commentOnly(*s));
            out.preamble.push_back(s);
            continue;
        }
        if (inPreamble && s->kind == StmtKind::Assign && s->targets.size() == 1 && s->targets[0]->kind == ExprKind::Name && s->value->kind == ExprKind::Const &&
            s->value->text == "None" && ctx.variableNames.contains(s->targets[0]->text) && s->comments.empty() && !s->trailing)
        {
            // Blockly declares the variables it uses this way (re-added if unused).
            ctx.vars.add(s->targets[0]->text);
            varDecls.push_back(s);
            continue;
        }
        if (inPreamble && s->kind == StmtKind::Expr && s->value->kind == ExprKind::Call && s->value->left->kind == ExprKind::Attribute &&
            s->value->left->text == "setMode" && s->value->left->left->kind == ExprKind::Name && legacy.contains(s->value->left->left->text))
            continue; // older generated device setup
        if (s->kind == StmtKind::FunctionDef)
        {
            if (tpl.knownDefs.contains(canon))
            {
                out.preamble.push_back(s);
                continue;
            }
            if (auto hat = buttonHat(*s, ctx))
            {
                out.buttonHats.push_back(*hat);
                continue;
            }
            if (auto nh = netHat(*s, ctx))
            {
                out.netHats.push_back(*nh);
                continue;
            }
            const auto reg = sceneRegs.find(s->name);
            if (reg != sceneRegs.end())
                if (auto sh = sceneHat(*s, reg->second.module, reg->second.widget, ctx))
                {
                    out.sceneHats.push_back(*sh);
                    continue;
                }
            if (reg != sceneRegs.end())
                mainStmts.push_back(reg->second.stmt);
            if (ctx.procs.contains(s->name))
                if (SpecPtr p = procedure(*s, ctx))
                {
                    out.procedures.push_back(p);
                    continue;
                }
            ctx.procs.erase(s->name);
            mainStmts.push_back(s);
            continue;
        }
        if (i == lastCode && s->kind == StmtKind::While)
            if (auto fb = foreverBody(*s, ctx))
            {
                out.foreverHat = loopBody(makeSpec("program_forever"), *fb, ctx);
                continue;
            }
        if (s->kind != StmtKind::Comment)
            inPreamble = false;
        mainStmts.push_back(s);
    }
    out.main = translateBody(mainStmts, ctx);
    out.preamble.insert(out.preamble.end(), varDecls.begin(), varDecls.end());
    out.aliasStmts = std::move(aliasStmts);
    return out;
}

// ── Assembling (index.ts) ────────────────────────────────────────────────────────────────────

struct Translation
{
    SpecPtr main;
    bool forever = false;
    SpecPtr foreverChain;
    std::vector<Hat> buttonHats, sceneHats, netHats;
    std::vector<SpecPtr> procedures;
    Json variables = Json::array();
};

Translation assemble(const ModuleTranslation& t, SpecPtr main)
{
    Translation out;
    out.main = std::move(main);
    if (t.foreverHat)
    {
        out.forever = true;
        if (const SpecInput* doInput = t.foreverHat->input("DO"))
            out.foreverChain = doInput->block;
    }
    out.buttonHats = t.buttonHats;
    out.sceneHats = t.sceneHats;
    out.netHats = t.netHats;
    out.procedures = t.procedures;
    for (const std::string& name : t.ctx->vars.items)
    {
        Json v = {{"name", name}, {"id", name}};
        if (const auto type = t.ctx->varTypes.find(name); type != t.ctx->varTypes.end())
            v["type"] = type->second;
        out.variables.push_back(v);
    }
    return out;
}

void allSpecs(const Translation& t, const std::function<void(const SpecPtr&)>& visit)
{
    walkSpecs(t.main, visit);
    walkSpecs(t.foreverChain, visit);
    for (const Hat& h : t.buttonHats)
        walkSpecs(h.chain, visit);
    for (const Hat& h : t.sceneHats)
        walkSpecs(h.chain, visit);
    for (const Hat& h : t.netHats)
        walkSpecs(h.chain, visit);
    for (const SpecPtr& p : t.procedures)
        walkSpecs(p, visit);
}

bool hasRaw(const Translation& t)
{
    bool found = false;
    allSpecs(t, [&](const SpecPtr& b) { found = found || b->type() == "raw_python" || b->type() == "raw_python_expr"; });
    return found;
}

int blockCount(const SpecPtr& b)
{
    int n = 0;
    for (SpecPtr cur = b; cur; cur = cur->next)
    {
        ++n;
        for (const auto& [name, input] : cur->inputs)
        {
            const bool body = name == "ELSE" || name == "STACK" ||
                              (name.starts_with("DO") && std::all_of(name.begin() + 2, name.end(), [](char c) { return c >= '0' && c <= '9'; }));
            if (body)
                n += blockCount(input.block) + 1;
        }
    }
    return n;
}

Json translationToWorkspace(const Translation& t)
{
    Json top = Json::array();
    const auto hat = [&](const char* type, int x, int y, const SpecPtr& c, const Json& extra) {
        Json b = {{"type", type}, {"x", x}, {"y", y}};
        for (const auto& [k, v] : extra.items())
            b[k] = v;
        if (c)
            b["inputs"] = Json{{"DO", Json{{"block", c->toJson()}}}};
        top.push_back(b);
    };
    hat("when_program_starts", 40, 40, t.main, Json::object());
    int y = 40 + 80 + blockCount(t.main) * 40;
    if (t.forever)
        hat("program_forever", 40, y, t.foreverChain, Json::object());
    y = 40;
    const auto hats = [&](const std::vector<Hat>& list, const char* type, const char* field) {
        for (const Hat& h : list)
        {
            Json extra = {{"fields", Json{{field, h.key}}}};
            if (h.data && !h.data->empty())
                extra["data"] = *h.data;
            hat(type, 420, y, h.chain, extra);
            y += 80 + blockCount(h.chain) * 40;
        }
    };
    hats(t.buttonHats, "on_button_pressed", "BTN");
    hats(t.sceneHats, "scene_on_event", "WIDGET");
    hats(t.netHats, "net_on_message", "NAME");
    y = 40;
    for (const SpecPtr& p : t.procedures)
    {
        Json b = p->toJson();
        b["x"] = 800;
        b["y"] = y;
        top.push_back(b);
        const SpecInput* stack = p->input("STACK");
        y += 80 + blockCount(stack ? stack->block : nullptr) * 40;
    }
    Json workspace = {{"blocks", Json{{"languageVersion", 0}, {"blocks", top}}}};
    if (!t.variables.empty())
        workspace["variables"] = t.variables;
    return workspace;
}

std::string importKey(const std::string& name, const std::optional<std::string>& asname)
{
    return "import " + name + " as " + (asname ? *asname : name.substr(0, name.find('.')));
}

std::string fromKey(const std::string& module, const std::string& name, const std::optional<std::string>& asname)
{
    return "from " + module + " import " + name + " as " + (asname ? *asname : name);
}

SpecPtr importBlock(const std::string& line)
{
    return withFields("python_import", Json{{"CODE", line}});
}

std::string rawCode(const SpecPtr& b)
{
    if (b->type() == "raw_python")
        return b->data().value_or("");
    if (b->type() == "raw_python_expr" && b->has("fields") && b->obj["fields"].contains("CODE"))
        return jsString(b->obj["fields"]["CODE"]);
    return {};
}

bool isLegacyTag(std::string_view line)
{
    // /^#\s*b2op-hub-blocks\s+v\d/
    if (!line.starts_with('#'))
        return false;
    std::size_t i = 1;
    while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
        ++i;
    if (line.substr(i, 15) != "b2op-hub-blocks")
        return false;
    i += 15;
    const std::size_t spaces = i;
    while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
        ++i;
    return i > spaces && i + 1 < line.size() + 1 && line.substr(i, 1) == "v" && i + 1 < line.size() && std::isdigit(static_cast<unsigned char>(line[i + 1]));
}

std::string stripBlocksHeader(std::string_view content)
{
    static constexpr std::string_view prefix = "# __blocks__: ";
    if (!content.starts_with(prefix))
        return std::string(content);
    const std::size_t nl = content.find('\n');
    const std::string_view header = nl == std::string_view::npos ? content : content.substr(0, nl);
    if (!base::parseJson(header.substr(prefix.size())))
        return std::string(content);
    return nl == std::string_view::npos ? std::string() : std::string(content.substr(nl + 1));
}

} // namespace

// ── Entry ────────────────────────────────────────────────────────────────────────────────────

struct Translated
{
    Json workspace;
    bool hasRaw = false;
};

Translated translate(std::string_view source, const TemplateSet& tpl, const CodegenContext& context, const std::shared_ptr<const Library>& library)
{
    // The version tag older editors wrote is metadata, not a comment to keep.
    std::vector<std::string> lines = splitLines(stripBlocksHeader(source));
    for (std::string& l : lines)
        if (isLegacyTag(l))
            l.clear();
    const python::Module mod = python::parsePython(joinLines(lines));
    ModuleTranslation t = translateModule(mod, tpl, context);
    Translation first = assemble(t, t.main);
    // Imports and generator-made definitions were left out: put back the ones the blocks
    // don't make again by themselves.
    const auto regenText = pythonOfWorkspace(translationToWorkspace(first), context, library);
    const python::Module regen = python::parsePython(regenText ? *regenText : std::string());
    std::set<std::string, std::less<>> bindings;
    std::set<std::string, std::less<>> stmts;
    for (const StmtPtr& s : regen.body)
    {
        if (s->kind == StmtKind::Import)
            for (const python::Alias& a : s->aliases)
                bindings.insert(importKey(a.name, a.asname));
        else if (s->kind == StmtKind::ImportFrom)
            for (const python::Alias& a : s->aliases)
                bindings.insert(fromKey(s->module, a.name, a.asname));
        else
            stmts.insert(python::dump(*s, regen.source));
    }
    std::vector<SpecPtr> top;
    std::vector<std::string> raws;
    std::vector<std::string> rawParts;
    allSpecs(first, [&](const SpecPtr& b) {
        if (std::string code = rawCode(b); !code.empty())
            rawParts.push_back(code);
    });
    const std::string rawText = joinLines(rawParts);
    const auto redundant = [&](const std::string& module, const std::string& bound, bool alias) {
        return alias && bindings.contains(importKey(module, std::nullopt)) && !usedAsName(rawText, bound);
    };
    const std::string& src = t.ctx->src;
    for (const StmtPtr& s : t.preamble)
    {
        if (s->kind == StmtKind::Import)
        {
            std::vector<std::string> keep;
            for (const python::Alias& a : s->aliases)
                if (!bindings.contains(importKey(a.name, a.asname)) && !redundant(a.name, a.asname ? *a.asname : a.name, a.asname.has_value()))
                    keep.push_back(a.asname ? a.name + " as " + *a.asname : a.name);
            if (!keep.empty())
                top.push_back(importBlock("import " + joinLines(keep, ", ")));
        }
        else if (s->kind == StmtKind::ImportFrom)
        {
            std::vector<std::string> keep;
            for (const python::Alias& a : s->aliases)
                if (!bindings.contains(fromKey(s->module, a.name, a.asname)) && !redundant(s->module, a.asname ? *a.asname : a.name, a.name != "*"))
                    keep.push_back(a.asname ? a.name + " as " + *a.asname : a.name);
            if (!keep.empty())
                top.push_back(importBlock("from " + s->module + " import " + joinLines(keep, ", ")));
        }
        else if (!stmts.contains(python::dump(*s, src)))
            raws.push_back(python::stmtText(src, *s));
    }
    // Device aliases raw code still refers to.
    const std::string rawAll = rawText + "\n" + joinLines(raws);
    for (const auto& [name, aliasStmts] : t.aliasStmts)
        if (hasWord(rawAll, name))
            for (const StmtPtr& s : aliasStmts)
                raws.push_back(python::stmtText(src, *s));
    if (!raws.empty())
        top.push_back(raw(joinLines(raws)));
    if (!top.empty())
    {
        if (first.main)
            top.push_back(first.main);
        first.main = chain(top);
    }
    // Loops without a screen update while the blocks use LVGL: the generator would add one, so
    // mark them `don't update screen`.
    if (bindings.contains(importKey("lvgl", "lv")))
        for (const LoopFix& fix : t.ctx->loopFixes)
        {
            if (fix.hasUpdate)
                continue;
            SpecPtr marker = makeSpec("lvgl_no_screen_update");
            const SpecInput* in = fix.spec->input(fix.input);
            if (!in || !in->block)
                fix.spec->setInput(fix.input, {marker, nullptr});
            else
            {
                SpecPtr last = in->block;
                while (last->next)
                    last = last->next;
                if (endsChain(last, *t.ctx))
                {
                    // Nothing may follow `break`: the marker goes first.
                    marker->setNext(in->block);
                    fix.spec->setInput(fix.input, {marker, nullptr});
                }
                else
                    last->setNext(marker);
            }
        }
    Translation final = assemble(t, first.main);
    return {translationToWorkspace(final), hasRaw(final)};
}

} // namespace b2op::blocks::tob

namespace b2op::blocks
{

base::Result<std::string> pythonOfWorkspace(const Json& workspace, const CodegenContext& context, const std::shared_ptr<const Library>& library)
{
    Workspace ws(library);
    loadWorkspace(ws, migrateWorkspaceState(workspace));
    auto python = workspaceToPython(ws, context);
    if (!python)
        return base::fail(python.error());
    return python->code;
}

PythonTranslation pythonToBlocks(std::string_view source, const CodegenContext& context, const std::shared_ptr<const Library>& library)
{
    const auto templates = templatesFor(library, context);
    tob::Translated t = tob::translate(source, *templates, context, library);
    return {std::move(t.workspace), t.hasRaw};
}

} // namespace b2op::blocks
