// Templates from the block generators (src/codegen/pythonToBlocks/templates.ts): every block
// type is generated once per dropdown combination, with placeholder blocks in its inputs and
// sentinel values in its free fields. The parsed code is a pattern Python is matched against.

#include "CodegenCore.h"
#include "ToBlocksCore.h"

#include "blocks/JsValue.h"
#include "blocks/PyText.h"
#include "blocks/Serialize.h"
#include "python/Parser.h"

#include <cmath>
#include <mutex>

namespace b2op::blocks::tob
{

using namespace codegen;

// ── Specs ────────────────────────────────────────────────────────────────────────────────────

SpecPtr makeSpec(std::string type)
{
    return std::make_shared<Spec>(std::move(type));
}

Json Spec::toJson() const
{
    Json out = Json::object();
    for (const auto& [key, value] : obj.items())
    {
        if (key == "inputs")
        {
            Json in = Json::object();
            for (const auto& [name, input] : inputs)
            {
                Json entry = Json::object();
                if (input.block)
                    entry["block"] = input.block->toJson();
                if (input.shadow)
                    entry["shadow"] = input.shadow->toJson();
                in[name] = std::move(entry);
            }
            out["inputs"] = std::move(in);
        }
        else if (key == "next")
            out["next"] = next ? Json{{"block", next->toJson()}} : Json(nullptr);
        else
            out[key] = value;
    }
    return out;
}

SpecPtr chain(const std::vector<SpecPtr>& specs)
{
    if (specs.empty())
        return nullptr;
    for (std::size_t i = specs.size() - 1; i > 0; --i)
        specs[i - 1]->setNext(specs[i]);
    return specs[0];
}

void walkSpecs(const SpecPtr& spec, const std::function<void(const SpecPtr&)>& visit)
{
    for (SpecPtr b = spec; b; b = b->next)
    {
        visit(b);
        for (const auto& [name, input] : b->inputs)
        {
            if (input.block)
                walkSpecs(input.block, visit);
            if (input.shadow)
                walkSpecs(input.shadow, visit);
        }
    }
}

// ── Signatures ───────────────────────────────────────────────────────────────────────────────

namespace
{

bool isSentinelName(std::string_view id)
{
    return id.starts_with(kFieldPh) || id.starts_with(kVarPh) || id.starts_with(kValuePh);
}

} // namespace

std::string exprSig(const Expr& e)
{
    switch (e.kind)
    {
    case ExprKind::Name: return "Name:" + (isSentinelName(e.text) ? std::string("*") : e.text);
    case ExprKind::Attribute: return "Attr:" + (e.text.starts_with(kFieldPh) ? std::string("*") : e.text);
    case ExprKind::Call:
    {
        const Expr& f = *e.left;
        const std::string name = f.kind == ExprKind::Name || f.kind == ExprKind::Attribute ? f.text : std::string("*");
        return "Call:" + (isSentinelName(name) ? std::string("*") : name);
    }
    case ExprKind::BinOp: return "BinOp:" + e.text;
    case ExprKind::UnaryOp: return "UnaryOp:" + e.text;
    case ExprKind::BoolOp: return "BoolOp:" + e.text;
    case ExprKind::Compare:
    {
        std::string ops;
        for (std::size_t i = 0; i < e.ops.size(); ++i)
            ops += (i ? "," : "") + e.ops[i];
        return "Compare:" + ops;
    }
    case ExprKind::Num: return "Num:*";
    case ExprKind::Str: return "Str:*";
    case ExprKind::Const: return "Const:*";
    case ExprKind::Subscript: return "Subscript:*";
    case ExprKind::Slice: return "Slice:*";
    case ExprKind::List: return "List:*";
    case ExprKind::Tuple: return "Tuple:*";
    case ExprKind::Dict: return "Dict:*";
    case ExprKind::IfExp: return "IfExp:*";
    case ExprKind::Opaque: return "Opaque:*";
    }
    return "*";
}

std::string stmtSig(const Stmt& s)
{
    static const char* names[] = {"Expr", "Assign", "AugAssign", "If", "While", "For", "FunctionDef", "Return",
                                  "Pass", "Break", "Continue", "Global", "Import", "ImportFrom", "Raw", "Comment"};
    switch (s.kind)
    {
    case StmtKind::Expr: return "Expr/" + exprSig(*s.value);
    case StmtKind::Assign: return "Assign/" + exprSig(*s.value);
    case StmtKind::AugAssign: return "AugAssign/" + s.op;
    default: return names[static_cast<int>(s.kind)];
    }
}

std::vector<std::string> lookupKeys(const std::string& sig)
{
    const std::size_t i = sig.rfind(':');
    if (i == std::string::npos)
        return {sig};
    const std::string wild = sig.substr(0, i + 1) + "*";
    return wild == sig ? std::vector<std::string>{sig} : std::vector<std::string>{sig, wild};
}

// ── Building ─────────────────────────────────────────────────────────────────────────────────

namespace
{

/// Blocks the translator builds by hand.
const std::set<std::string, std::less<>> kHandBuilt = {
    "math_number", "text", "logic_boolean", "logic_null", "variables_get", "variables_set", "math_change",
    "lists_create_with", "controls_if", "controls_ifelse", "controls_repeat", "controls_repeat_ext", "controls_for",
    "controls_forEach", "controls_whileUntil", "controls_flow_statements",
    "procedures_defnoreturn", "procedures_defreturn", "procedures_callnoreturn", "procedures_callreturn", "procedures_ifreturn",
    "raw_python", "raw_python_expr", "python_import", "lvgl_hex_color", "lvgl_no_screen_update",
    "when_program_starts", "program_forever", "on_button_pressed", "scene_on_event", "net_on_message",
    "variables_get_dynamic", "variables_set_dynamic",
    "tpl_value", "tpl_stmt",
};

constexpr std::size_t kMaxCombos = 256;
/// A dropdown value standing for "any text" (the target hub of messages).
const std::string kTextCapture = "\x01text";

struct FieldPlan
{
    std::vector<std::pair<std::string, std::vector<std::string>>> enumerated;
    std::vector<std::string> text;
    std::vector<std::string> number;
    std::vector<std::string> variable;
};

/// The values a dropdown offers, as the web app's field classes list them (getOptions(false)),
/// without "".
std::vector<std::string> dropdownValues(const Block& block, const Field& field, const CodegenContext& context, const GeneratorInfo& info)
{
    std::vector<std::string> values;
    const std::string current = field.value();
    const auto addCurrent = [&] {
        if (!current.empty() && std::ranges::find(values, current) == values.end())
            values.push_back(current);
    };
    switch (field.kind())
    {
    case FieldKind::Dropdown:
        if (const BlockType* type = block.definition())
            if (const auto it = type->options.find(field.name()); it != type->options.end())
                for (const auto& [label, value] : it->second)
                    values.push_back(value);
        break;
    case FieldKind::Pin:
        // The board's pins; only the pin number blocks have them, and those make no template.
        values.push_back(current.empty() ? "0" : current);
        break;
    case FieldKind::RemoteName:
    {
        const std::string& role = field.spec()->role;
        const std::string& kind = field.spec()->valueKind;
        for (const RemoteSymbol& s : context.remotes)
        {
            if (role != "any" && s.role != (role == "indicator" ? "indicator" : "control"))
                continue;
            const std::string k = s.type == RemoteType::Bool ? "bool" : s.type == RemoteType::Str ? "text" : "number";
            if (!kind.empty() && k != kind)
                continue;
            values.push_back(s.name);
        }
        addCurrent();
        break;
    }
    case FieldKind::SceneRef:
    {
        if (field.spec()->what == "scene")
            for (const SceneInfo& s : context.scenes)
                values.push_back(s.module);
        else
        {
            const auto allowed = info.sceneFieldKinds.find(field.spec()->kinds.empty() ? std::string("any") : field.spec()->kinds);
            for (const SceneInfo& s : context.scenes)
                for (const SceneWidgetInfo& w : s.widgets)
                {
                    if (allowed != info.sceneFieldKinds.end() && allowed->second && std::ranges::find(*allowed->second, w.kind) == allowed->second->end())
                        continue;
                    values.push_back(s.module + "." + w.name);
                }
        }
        addCurrent();
        break;
    }
    default:
        break;
    }
    std::erase(values, std::string());
    return values;
}

FieldPlan planFields(const Block& block, const CodegenContext& context, const GeneratorInfo& info)
{
    FieldPlan plan;
    for (const auto& input : block.inputs())
        for (const auto& field : input->fields())
        {
            if (!field->isSerializable())
                continue;
            const std::string& name = field->name();
            switch (field->kind())
            {
            case FieldKind::Variable: plan.variable.push_back(name); break;
            case FieldKind::HubName: plan.enumerated.push_back({name, {"", kTextCapture}}); break;
            case FieldKind::Dropdown:
            case FieldKind::Pin:
            case FieldKind::RemoteName:
            case FieldKind::SceneRef:
                if (auto values = dropdownValues(block, *field, context, info); !values.empty())
                    plan.enumerated.push_back({name, std::move(values)});
                break;
            case FieldKind::Checkbox: plan.enumerated.push_back({name, {"TRUE", "FALSE"}}); break;
            case FieldKind::Number: plan.number.push_back(name); break;
            case FieldKind::Text: plan.text.push_back(name); break;
            default: break;
            }
        }
    return plan;
}

std::vector<Json> combos(const FieldPlan& plan)
{
    std::vector<Json> out{Json::object()};
    for (const auto& [name, values] : plan.enumerated)
    {
        std::vector<Json> next;
        for (const Json& c : out)
        {
            for (const std::string& v : values)
            {
                Json combo = c;
                combo[name] = v;
                next.push_back(std::move(combo));
                if (next.size() >= kMaxCombos)
                    break;
            }
            if (next.size() >= kMaxCombos)
                break;
        }
        out = std::move(next);
    }
    return out;
}

bool isTrivialExpr(const Expr& e)
{
    return e.kind == ExprKind::Num || e.kind == ExprKind::Str || e.kind == ExprKind::Const || (e.kind == ExprKind::Name && e.text.starts_with(kValuePh));
}

std::string codeOf(const Code& code)
{
    return code.text;
}

struct Builder
{
    std::shared_ptr<const Library> library;
    const CodegenContext& context;
    std::set<std::string, std::less<>>& knownDefs;
    std::set<std::string, std::less<>> toolbox;
};

std::shared_ptr<Template> buildVariant(Builder& builder, const std::string& type, const Json& fields, const std::optional<Json>& extraStateIn, int id, bool literal)
{
    Workspace ws(builder.library);
    Json state = {{"type", type}};
    if (!fields.empty())
        state["fields"] = fields;
    if (extraStateIn)
        state["extraState"] = *extraStateIn;
    Block* blockPtr = nullptr;
    try
    {
        blockPtr = &loadBlockState(ws, state, nullptr, false);
    }
    catch (const std::exception&)
    {
        return nullptr;
    }
    Block& block = *blockPtr;
    if (block.isPlaceholder())
        return nullptr;
    // The dropdowns may have reshaped the block (mutators): plan the rest now.
    for (const auto& [name, v] : fields.items())
        if (block.fieldValue(name) != v.get<std::string>())
            return nullptr;
    const GeneratorInfo& info = builder.library->generators();
    const FieldPlan plan = planFields(block, builder.context, info);
    auto tpl = std::make_shared<Template>();
    for (const auto& [name, v] : fields.items())
    {
        if (v != kTextCapture)
            continue;
        block.setFieldValue(name, std::string(kFieldPh) + name + "__");
        tpl->fieldCaptures.push_back({name, 't'});
    }
    for (const std::string& name : plan.text)
    {
        const std::string sentinel = std::string(kFieldPh) + name + "__";
        block.setFieldValue(name, sentinel);
        if (block.fieldValue(name) == sentinel)
            tpl->fieldCaptures.push_back({name, 't'});
    }
    for (std::size_t i = 0; i < plan.number.size(); ++i)
    {
        const std::string& name = plan.number[i];
        const double sentinel = kNumSentinel + static_cast<double>(i);
        block.setFieldValue(name, sentinel);
        if (const Field* f = block.field(name); f && f->number() == sentinel)
        {
            tpl->fieldCaptures.push_back({name, 'n'});
            tpl->numSentinels[sentinel] = name;
        }
    }
    for (const std::string& name : plan.variable)
    {
        const Field* f = block.field(name);
        const auto& types = f->spec()->variableTypes;
        const std::string varType = types && !types->empty() ? types->front() : std::string();
        if (!varType.empty())
            tpl->varTypes[name] = varType;
        const Variable& v = ws.getOrCreateVariable({}, std::string(kVarPh) + name + "__", varType);
        block.setFieldValue(name, v.id);
        tpl->fieldCaptures.push_back({name, 'v'});
    }

    // Mutator state after the dropdowns took effect.
    std::optional<Json> extraState = extraStateIn;
    if (const Json saved = saveBlockState(block, false); saved.contains("extraState"))
        extraState = saved["extraState"];

    for (const auto& input : block.inputs())
    {
        Connection* conn = input->connection();
        if (!conn || input->name().empty())
            continue;
        if (input->type() == InputType::Value)
        {
            const Check& check = conn->check();
            tpl->valueInputs.push_back({input->name(), check});
            if (literal && (!check || std::ranges::find(*check, "Number") != check->end()))
            {
                const double base = kLitSentinel + 1000.0 * static_cast<double>(tpl->litInputs.size());
                Block& num = ws.newBlock("math_number");
                num.setFieldValue("NUM", base);
                ws.connect(*conn, num);
                tpl->litInputs.push_back({base, input->name()});
                continue;
            }
            Block& ph = ws.newBlock("tpl_value");
            ph.setData(input->name());
            ws.connect(*conn, ph);
        }
        else if (input->type() == InputType::Statement)
        {
            Block& ph = ws.newBlock("tpl_stmt");
            ph.setData(input->name());
            ws.connect(*conn, ph);
            tpl->stmtInputs.push_back(input->name());
        }
    }

    std::string code;
    std::string code2;
    Generator gen(ws, builder.context, false);
    try
    {
        gen.init();
        code = postProcessPython(codeOf(gen.blockToCode(&block)));
        if (!block.output())
        {
            // A second copy in the same run: names that differ are made per block (widget
            // variables) and may be anything in the source.
            Block& copy = loadBlockState(ws, saveBlockState(block, false), nullptr, false);
            code2 = codeOf(gen.blockToCode(&copy));
        }
    }
    catch (const std::exception&)
    {
        return nullptr;
    }
    for (const auto& [key, def] : gen.definitions().entries())
    {
        if (key == "variables")
            continue;
        const std::string dd = postProcessPython(def);
        const python::Module m = python::parsePython(dd);
        for (const StmtPtr& s : m.body)
            if (s->kind != StmtKind::Comment)
                builder.knownDefs.insert(python::dump(*s, m.source));
    }
    if (py::trim(code).empty())
        return nullptr;
    if (literal)
    {
        // Only worth a template when the generator changed a literal (folded an offset in).
        bool folded = false;
        for (std::size_t i = 0; i < code.size() && !folded;)
        {
            if (!std::isdigit(static_cast<unsigned char>(code[i])))
            {
                ++i;
                continue;
            }
            std::size_t j = i;
            double n = 0;
            while (j < code.size() && std::isdigit(static_cast<unsigned char>(code[j])))
                n = n * 10 + (code[j++] - '0');
            for (const auto& [base, input] : tpl->litInputs)
                if (n != base && std::abs(n - base) <= kLitMaxOffset)
                    folded = true;
            i = j;
        }
        if (!folded)
            return nullptr;
    }

    tpl->id = id;
    tpl->type = type;
    tpl->fields = fields;
    tpl->extraState = extraState;
    tpl->source = code;
    tpl->inToolbox = builder.toolbox.contains(type);
    tpl->hasOutput = block.output() != nullptr;
    if (block.output())
    {
        tpl->outputCheck = block.output()->check();
        python::ExprPtr expr = python::parseExpression(code);
        if (!expr || isTrivialExpr(*expr))
            return nullptr;
        tpl->expr = expr;
        return tpl;
    }
    const python::Module m = python::parsePython(code);
    for (const StmtPtr& s : m.body)
        if (s->kind != StmtKind::Comment)
            tpl->stmts.push_back(s);
    if (tpl->stmts.empty() || std::ranges::any_of(tpl->stmts, [](const StmtPtr& s) { return s->kind == StmtKind::Raw || s->kind == StmtKind::Pass; }))
        return nullptr;
    // The parsed module keeps its own source; templates match against `source`.
    tpl->source = m.source;
    const python::Module m2 = python::parsePython(code2);
    std::vector<StmtPtr> stmts2;
    for (const StmtPtr& s : m2.body)
        if (s->kind != StmtKind::Comment)
            stmts2.push_back(s);
    for (std::size_t i = 0; i < tpl->stmts.size(); ++i)
    {
        const Stmt& s = *tpl->stmts[i];
        if (s.kind != StmtKind::Assign || i >= stmts2.size() || stmts2[i]->kind != StmtKind::Assign)
            continue;
        for (std::size_t j = 0; j < s.targets.size(); ++j)
        {
            const Expr& t = *s.targets[j];
            if (j >= stmts2[i]->targets.size())
                continue;
            const Expr& t2 = *stmts2[i]->targets[j];
            if (t.kind == ExprKind::Name && t2.kind == ExprKind::Name && t.text != t2.text)
                tpl->locals.insert(t.text);
        }
    }
    return tpl;
}

BlockType placeholderType(const std::string& name, bool value)
{
    BlockType t;
    t.name = name;
    if (value)
        t.output = ConnectionSpec{};
    else
    {
        t.previous = ConnectionSpec{};
        t.next = ConnectionSpec{};
    }
    t.style = "logic_blocks";
    return t;
}

} // namespace

} // namespace b2op::blocks::tob

namespace b2op::blocks
{

std::shared_ptr<const TemplateSet> buildTemplates(const std::shared_ptr<const Library>& base, const CodegenContext& context)
{
    using namespace tob;
    auto set = std::make_shared<TemplateSet>();
    const auto library = base->withTypes({placeholderType("tpl_value", true), placeholderType("tpl_stmt", false)});
    Builder builder{library, context, set->knownDefs, {}};
    for (const std::string& t : library->generators().toolboxTypes)
        builder.toolbox.insert(t);
    std::set<std::string, std::less<>> seen;
    for (const std::string& type : library->generators().order)
    {
        if (kHandBuilt.contains(type) || !library->type(type))
            continue;
        FieldPlan plan;
        {
            Workspace ws(library);
            plan = planFields(ws.newBlock(type), context, library->generators());
        }
        // 3+ items generate a comprehension: not invertible.
        const std::vector<std::optional<Json>> extraStates =
            type == "text_join" ? std::vector<std::optional<Json>>{Json{{"itemCount", 2}}} : std::vector<std::optional<Json>>{std::nullopt};
        for (const auto& extraState : extraStates)
            for (const Json& fields : combos(plan))
                for (const bool literal : {false, true})
                {
                    std::shared_ptr<Template> tpl = buildVariant(builder, type, fields, extraState, static_cast<int>(set->templates.size()), literal);
                    if (!tpl)
                        continue;
                    // The first block wins identical patterns.
                    const std::string key = tpl->expr ? "e" + python::dump(tpl->expr.get(), tpl->source) : "s" + python::dump(tpl->stmts, tpl->source);
                    if (!seen.insert(key).second)
                        continue;
                    set->templates.push_back(tpl);
                }
    }
    for (const auto& [name, type] : library->types())
        if (type.previous && !type.next)
            set->noNext.insert(name);
    for (const auto& t : set->templates)
    {
        const std::string key = t->expr ? "E|" + exprSig(*t->expr) : "S|" + stmtSig(*t->stmts[0]);
        set->index[key].push_back(t.get());
    }
    return set;
}

std::shared_ptr<const TemplateSet> templatesFor(const std::shared_ptr<const Library>& library, const CodegenContext& context)
{
    static std::mutex mutex;
    static std::vector<std::tuple<const Library*, CodegenContext, std::shared_ptr<const TemplateSet>>> cache;
    std::lock_guard lock(mutex);
    for (const auto& [lib, ctx, set] : cache)
        if (lib == library.get() && ctx == context)
            return set;
    auto set = buildTemplates(library, context);
    cache.emplace_back(library.get(), context, set);
    if (cache.size() > 4)
        cache.erase(cache.begin());
    return set;
}

} // namespace b2op::blocks
