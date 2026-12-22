#pragma once

// Python → blocks, private to the blocks module: block specs, templates and matching
// (ports of src/codegen/pythonToBlocks/{types,templates,match}.ts).

#include "blocks/PythonToBlocks.h"
#include "python/Ast.h"

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace b2op::blocks::tob
{

using python::Expr;
using python::ExprKind;
using python::ExprPtr;
using python::Stmt;
using python::StmtKind;
using python::StmtPtr;

struct Spec;
using SpecPtr = std::shared_ptr<Spec>;

struct SpecInput
{
    SpecPtr block;
    SpecPtr shadow;
};

/// A block as the web app's BlockSpec: Blockly JSON with its keys in the order JavaScript
/// would write them. "inputs" and "next" are filled in by toJson().
struct Spec
{
    explicit Spec(std::string type) { obj["type"] = std::move(type); }

    std::string type() const { return obj["type"].get<std::string>(); }
    bool has(const char* key) const { return obj.contains(key); }
    void set(const char* key, Json value) { obj[key] = std::move(value); }
    void erase(const char* key) { obj.erase(key); }
    /// The "inputs" member exists (perhaps empty).
    void ensureInputs()
    {
        if (!obj.contains("inputs"))
            obj["inputs"] = Json::object();
    }
    void setInput(const std::string& name, SpecInput input)
    {
        ensureInputs();
        for (auto& [n, in] : inputs)
            if (n == name)
            {
                in = std::move(input);
                return;
            }
        inputs.emplace_back(name, std::move(input));
    }
    const SpecInput* input(std::string_view name) const
    {
        for (const auto& [n, in] : inputs)
            if (n == name)
                return &in;
        return nullptr;
    }
    void setNext(SpecPtr n)
    {
        if (n)
            obj["next"] = Json::object();
        else
            obj.erase("next");
        next = std::move(n);
    }
    std::optional<std::string> data() const { return obj.contains("data") ? std::optional(obj["data"].get<std::string>()) : std::nullopt; }
    bool hasIcons() const { return obj.contains("icons"); }
    Json toJson() const;

    Json obj = Json::object();
    std::vector<std::pair<std::string, SpecInput>> inputs;
    SpecPtr next;
};

SpecPtr makeSpec(std::string type);
/// Links specs with "next"; the first, or null.
SpecPtr chain(const std::vector<SpecPtr>& specs);
/// Every spec of a chain: blocks in inputs (block, then shadow), then the next ones.
void walkSpecs(const SpecPtr& spec, const std::function<void(const SpecPtr&)>& visit);

// ── Templates ────────────────────────────────────────────────────────────────────────────────

inline constexpr std::string_view kValuePh = "__tplv_";
inline constexpr std::string_view kStmtPh = "__tpls_";
inline constexpr std::string_view kFieldPh = "__tplf_";
inline constexpr std::string_view kVarPh = "__tplvar_";
inline constexpr double kNumSentinel = 7310000;
inline constexpr double kLitSentinel = 7320000;
inline constexpr double kLitMaxOffset = 50;

struct Template
{
    int id = 0;
    std::string type;
    /// The enumerated field values of this variant (ordered).
    Json fields = Json::object();
    std::optional<Json> extraState;
    ExprPtr expr;
    std::vector<StmtPtr> stmts;
    /// Value inputs (the placeholder is the input's name) and their checks.
    std::vector<std::pair<std::string, Check>> valueInputs;
    std::vector<std::string> stmtInputs;
    /// Field name → 't' (text), 'n' (number), 'v' (variable), in the order they were captured.
    std::vector<std::pair<std::string, char>> fieldCaptures;
    std::map<std::string, std::string, std::less<>> varTypes;
    std::map<double, std::string> numSentinels;
    /// Literal-input sentinel base → input name, in input order.
    std::vector<std::pair<double, std::string>> litInputs;
    Check outputCheck;
    bool hasOutput = false;
    /// Names the template assigns per block (widget variables): match any name.
    std::set<std::string, std::less<>> locals;
    std::string source;
    bool inToolbox = false;
};

std::string exprSig(const Expr& e);
std::string stmtSig(const Stmt& s);
std::vector<std::string> lookupKeys(const std::string& sig);

} // namespace b2op::blocks::tob

namespace b2op::blocks
{

class TemplateSet
{
  public:
    std::vector<std::shared_ptr<tob::Template>> templates;
    /// "E|sig" / "S|sig" → templates in build order.
    std::unordered_map<std::string, std::vector<const tob::Template*>> index;
    /// Canonical dumps of every statement the generators put in the preamble.
    std::set<std::string, std::less<>> knownDefs;
    /// Statement blocks without a next connection (nothing can follow them).
    std::set<std::string, std::less<>> noNext;
};

/// Builds templates now (templatesFor() keeps them).
std::shared_ptr<const TemplateSet> buildTemplates(const std::shared_ptr<const Library>& library, const CodegenContext& context);

} // namespace b2op::blocks

namespace b2op::blocks::tob
{

// ── Matching ─────────────────────────────────────────────────────────────────────────────────

struct Bindings
{
    std::map<std::string, ExprPtr, std::less<>> values;
    std::map<std::string, std::vector<StmtPtr>, std::less<>> stmts;
    std::map<std::string, std::string, std::less<>> fields;
    /// Template-local name → source name.
    std::map<std::string, std::string, std::less<>> locals;
    /// Inputs matched without the str() / int() the generator may add → that wrapper.
    std::map<std::string, std::string, std::less<>> bare;
    int score = 0;
};

struct MatchEnv
{
    /// Source name → device handle it stands for.
    std::map<std::string, std::string, std::less<>> aliases;
    /// Imported name → the dotted path it stands for.
    std::map<std::string, std::string, std::less<>> modAliases;
    std::string_view source;
};

struct Match
{
    const Template* tpl = nullptr;
    Bindings b;
};

bool matchExpr(const Template& tpl, const Expr& t, ExprPtr s, Bindings& b, const MatchEnv& env);
std::vector<Match> matchExprAll(const std::vector<const Template*>& cands, const ExprPtr& e, const MatchEnv& env);
std::vector<Match> matchStmtsAll(const std::vector<const Template*>& cands, const std::vector<StmtPtr>& ss, const MatchEnv& env);

/// Shared with Codegen.cpp.
std::string postProcessPython(std::string_view code);

} // namespace b2op::blocks::tob
