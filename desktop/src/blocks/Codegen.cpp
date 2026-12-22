#include "CodegenCore.h"
#include "ToBlocksCore.h"

#include "blocks/JsValue.h"
#include "blocks/PyText.h"
#include "blocks/ErrorKeys.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace b2op::blocks
{

namespace codegen
{

// ── Lines ────────────────────────────────────────────────────────────────────────────────────

std::vector<std::string> splitLines(std::string_view text)
{
    std::vector<std::string> out;
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t nl = text.find('\n', start);
        if (nl == std::string_view::npos)
        {
            out.emplace_back(text.substr(start));
            return out;
        }
        out.emplace_back(text.substr(start, nl - start));
        start = nl + 1;
    }
}

std::string joinLines(const std::vector<std::string>& lines, std::string_view separator)
{
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        if (i)
            out += separator;
        out += lines[i];
    }
    return out;
}

// ── Names ────────────────────────────────────────────────────────────────────────────────────

Names::Names(const std::string& reservedWords)
{
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t comma = reservedWords.find(',', start);
        m_reserved.insert(reservedWords.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
}

void Names::reset()
{
    m_db.clear();
    m_reverse.clear();
    m_variables = nullptr;
}

std::string Names::getName(std::string_view nameOrId, Type type)
{
    std::string name(nameOrId);
    if (type == Type::Variable && m_variables)
        if (const Variable* v = m_variables->byId(nameOrId))
            name = v->name;
    const std::string normalized = py::lower(name);
    auto& db = m_db[type];
    if (const auto it = db.find(normalized); it != db.end())
        return it->second;
    std::string safe = getDistinctName(name, type);
    db[normalized] = safe;
    return safe;
}

std::string Names::getDistinctName(std::string_view name, Type)
{
    const std::string safe = py::safeName(name);
    std::string candidate = safe;
    for (int i = 2; m_reverse.contains(candidate) || m_reserved.contains(candidate); ++i)
        candidate = safe + std::to_string(i);
    m_reverse.insert(candidate);
    return candidate;
}

// ── Definitions ──────────────────────────────────────────────────────────────────────────────

void Definitions::set(const std::string& key, std::string value)
{
    if (const auto it = m_index.find(key); it != m_index.end())
    {
        m_entries[it->second].second = std::move(value);
        return;
    }
    m_index[key] = m_entries.size();
    m_entries.emplace_back(key, std::move(value));
}

const std::string& Definitions::get(std::string_view key) const
{
    static const std::string empty;
    const auto it = m_index.find(std::string(key));
    return it == m_index.end() ? empty : m_entries[it->second].second;
}

// ── Helpers ──────────────────────────────────────────────────────────────────────────────────

const Block* inputTarget(const Block& block, std::string_view input)
{
    const Input* in = block.input(input);
    return in && in->connection() ? in->connection()->target() : nullptr;
}

std::string fieldText(const Block& block, std::string_view name)
{
    return block.fieldValue(name);
}

std::string fieldNumber(const Block& block, std::string_view name)
{
    const Field* f = block.field(name);
    return f ? jsNumberToString(f->number()) : std::string("NaN");
}

namespace
{

bool isDefinition(const Block& b)
{
    return b.type() == "procedures_defnoreturn" || b.type() == "procedures_defreturn";
}

bool isCall(const Block& b)
{
    return b.type() == "procedures_callnoreturn" || b.type() == "procedures_callreturn";
}

bool checkHas(const Check& check, std::string_view type)
{
    return check && std::ranges::find(*check, type) != check->end();
}

} // namespace

std::vector<std::string> blockVars(const Block& block)
{
    std::vector<std::string> out;
    if (isDefinition(block))
    {
        for (const Json& arg : block.state().value("args", Json::array()))
        {
            const Variable* v = block.workspace().variables().byId(arg.value("varId", ""));
            out.push_back(v ? v->name : std::string());
        }
    }
    else if (isCall(block))
    {
        for (const Json& name : block.state().value("arguments", Json::array()))
            out.push_back(name.is_string() ? name.get<std::string>() : jsString(name));
    }
    return out;
}

bool outputsString(const Block* block)
{
    if (!block || !block->output())
        return false;
    const Check& check = block->output()->check();
    return check && !check->empty() && std::ranges::all_of(*check, [](const std::string& c) { return c == "String"; });
}

std::string commentText(const Block& block)
{
    return block.comment() ? block.comment()->text : std::string();
}

std::vector<const Block*> descendants(const Block& block)
{
    std::vector<const Block*> out;
    const std::function<void(const Block&)> visit = [&](const Block& b) {
        out.push_back(&b);
        for (const Block* child : b.children())
            visit(*child);
    };
    visit(block);
    return out;
}

std::string pyString(std::string_view text)
{
    return py::quote(text);
}

std::string jsNum(double value)
{
    return jsNumberToString(value);
}

// ── Generator ────────────────────────────────────────────────────────────────────────────────

namespace
{

/// PythonGenerator's reserved words, Blockly's 'math,random,Number' and the web app's.
std::string reservedWords(const CodegenContext& context)
{
    std::string words =
        "False,None,True,and,as,assert,break,class,continue,def,del,elif,else,"
        "except,exec,finally,for,from,global,if,import,in,is,lambda,nonlocal,"
        "not,or,pass,print,raise,return,try,while,with,yield,"
        "NotImplemented,Ellipsis,__debug__,quit,exit,copyright,license,credits,"
        "ArithmeticError,AssertionError,AttributeError,BaseException,"
        "BlockingIOError,BrokenPipeError,BufferError,BytesWarning,"
        "ChildProcessError,ConnectionAbortedError,ConnectionError,"
        "ConnectionRefusedError,ConnectionResetError,DeprecationWarning,"
        "EOFError,Ellipsis,EnvironmentError,Exception,FileExistsError,"
        "FileNotFoundError,FloatingPointError,FutureWarning,GeneratorExit,"
        "IOError,ImportError,ImportWarning,IndentationError,IndexError,"
        "InterruptedError,IsADirectoryError,KeyError,KeyboardInterrupt,"
        "LookupError,MemoryError,ModuleNotFoundError,NameError,"
        "NotADirectoryError,NotImplemented,NotImplementedError,OSError,"
        "OverflowError,PendingDeprecationWarning,PermissionError,"
        "ProcessLookupError,RecursionError,ReferenceError,ResourceWarning,"
        "RuntimeError,RuntimeWarning,StandardError,StopAsyncIteration,"
        "StopIteration,SyntaxError,SyntaxWarning,SystemError,SystemExit,"
        "TabError,TimeoutError,TypeError,UnboundLocalError,UnicodeDecodeError,"
        "UnicodeEncodeError,UnicodeError,UnicodeTranslateError,UnicodeWarning,"
        "UserWarning,ValueError,Warning,ZeroDivisionError,_,__build_class__,"
        "__debug__,__doc__,__import__,__loader__,__name__,__package__,__spec__,"
        "abs,all,any,apply,ascii,basestring,bin,bool,buffer,bytearray,bytes,"
        "callable,chr,classmethod,cmp,coerce,compile,complex,copyright,credits,"
        "delattr,dict,dir,divmod,enumerate,eval,exec,execfile,exit,file,filter,"
        "float,format,frozenset,getattr,globals,hasattr,hash,help,hex,id,input,"
        "int,intern,isinstance,issubclass,iter,len,license,list,locals,long,"
        "map,max,memoryview,min,next,object,oct,open,ord,pow,print,property,"
        "quit,range,raw_input,reduce,reload,repr,reversed,round,set,setattr,"
        "slice,sorted,staticmethod,str,sum,super,tuple,type,unichr,unicode,"
        "vars,xrange,zip,"
        "math,random,Number,";
    for (const std::string& name : deviceVarNames())
        words += name + ",";
    for (const std::string& name : netHandlerParams())
        words += name + ",";
    if (context.reservedModules)
    {
        for (const std::string& m : *context.reservedModules)
            words += m + ",";
    }
    else
    {
        std::vector<std::string> modules;
        for (const SceneInfo& s : context.scenes)
        {
            std::string first = s.module.substr(0, s.module.find('.'));
            if (std::ranges::find(modules, first) == modules.end())
                modules.push_back(first);
        }
        for (const std::string& m : modules)
            words += m + ",";
    }
    return words;
}

bool isImport(std::string_view def)
{
    // /^(from\s+\S+\s+)?import\s+\S+/
    const auto spaces = [&](std::size_t& i) {
        const std::size_t start = i;
        while (i < def.size() && std::isspace(static_cast<unsigned char>(def[i])))
            ++i;
        return i > start;
    };
    const auto token = [&](std::size_t& i) {
        const std::size_t start = i;
        while (i < def.size() && !std::isspace(static_cast<unsigned char>(def[i])))
            ++i;
        return i > start;
    };
    const auto importAt = [&](std::size_t i) {
        if (def.substr(i, 6) != "import")
            return false;
        i += 6;
        return spaces(i) && token(i);
    };
    if (def.starts_with("from"))
    {
        std::size_t i = 4;
        if (spaces(i) && token(i) && spaces(i) && importAt(i))
            return true;
    }
    return importAt(0);
}

} // namespace

Generator::Generator(const Workspace& workspace, const CodegenContext& context, bool marks)
    : m_workspace(workspace), m_context(context), m_names(reservedWords(context)), m_marks(marks)
{
}

std::vector<const Block*> Generator::allBlocks() const
{
    std::vector<const Block*> out(m_workspace.topBlocks().begin(), m_workspace.topBlocks().end());
    for (std::size_t i = 0; i < out.size(); ++i)
        for (const Block* child : out[i]->children())
            out.push_back(child);
    std::erase_if(out, [](const Block* b) { return b->isInsertionMarker(); });
    return out;
}

std::vector<const Variable*> Generator::usedVariables() const
{
    std::vector<const Variable*> out;
    const VariableMap& vars = m_workspace.variables();
    const auto add = [&](const Variable* v) {
        if (v && std::ranges::find(out, v) == out.end())
            out.push_back(v);
    };
    for (const Block* b : allBlocks())
    {
        if (isDefinition(*b))
        {
            for (const Json& arg : b->state().value("args", Json::array()))
                add(vars.byId(arg.value("varId", "")));
        }
        else if (isCall(*b))
        {
            for (const std::string& name : blockVars(*b))
                add(vars.byName(name, ""));
        }
        else
        {
            for (const auto& input : b->inputs())
                for (const auto& field : input->fields())
                    if (field->kind() == FieldKind::Variable)
                        add(vars.byId(field->value()));
        }
    }
    return out;
}

void Generator::init()
{
    m_definitions.clear();
    m_functionNames.clear();
    pass = indent + "pass\n";
    m_names.reset();
    m_names.setVariables(&m_workspace.variables());
    const std::vector<const Variable*> used = usedVariables();
    for (const Variable* v : used)
        m_names.getName(v->id, Names::Type::Variable);
    // populateProcedures(): definitions without a return value first.
    for (const char* type : {"procedures_defnoreturn", "procedures_defreturn"})
        for (const Block* b : allBlocks())
            if (b->type() == type)
                m_names.getName(b->fieldValue("NAME"), Names::Type::Procedure);
    std::vector<std::string> defvars;
    for (const Variable* v : used)
        defvars.push_back(getVariableName(v->id) + " = None");
    m_definitions.set("variables", joinLines(defvars));
}

std::string Generator::finish(std::string_view code)
{
    std::vector<std::string> imports;
    std::vector<std::string> definitions;
    for (const auto& [name, def] : m_definitions.entries())
        (isImport(def) ? imports : definitions).push_back(def);
    m_definitions.clear();
    m_functionNames.clear();
    std::string all = joinLines(imports) + "\n\n" + joinLines(definitions, "\n\n");
    // .replace(/\n\n+/g, '\n\n').replace(/\n*$/, '\n\n\n')
    std::string collapsed;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        if (all[i] == '\n' && i + 1 < all.size() && all[i + 1] == '\n')
        {
            collapsed += "\n\n";
            while (i < all.size() && all[i] == '\n')
                ++i;
            --i;
            continue;
        }
        collapsed += all[i];
    }
    while (!collapsed.empty() && collapsed.back() == '\n')
        collapsed.pop_back();
    return collapsed + "\n\n\n" + std::string(code);
}

std::string Generator::startMark(const Block& block)
{
    if (!m_marks)
        return {};
    std::size_t index;
    if (const auto it = m_markIndex.find(&block); it != m_markIndex.end())
        index = it->second;
    else
    {
        index = m_markedIds.size();
        m_markIndex[&block] = index;
        m_markedIds.push_back(block.id());
    }
    return "\x01" + std::to_string(index) + "\x02";
}

std::string Generator::endMark(const Block& block)
{
    if (!m_marks)
        return {};
    const auto it = m_markIndex.find(&block);
    return it == m_markIndex.end() ? std::string() : "\x03" + std::to_string(it->second) + "\x02";
}

Code Generator::blockToCode(const Block* block, bool thisOnly)
{
    if (!block)
        return Code::statement("");
    if (!block->isEnabled())
        return thisOnly ? Code::statement("") : blockToCode(block->nextBlock());
    if (block->isInsertionMarker())
    {
        if (thisOnly)
            return Code::statement("");
        const auto children = block->children();
        return blockToCode(children.empty() ? nullptr : children.front());
    }
    const auto& table = blockFunctions();
    const auto it = table.find(block->type());
    if (it == table.end())
        throw GeneratorError("Python generator does not know how to generate code for block type \"" + block->type() + "\".");
    Code code = it->second(*block, *this);
    if (code.kind == Code::Kind::Value)
    {
        if (!block->output())
            throw GeneratorError("Expecting string from statement block: " + block->type());
        return Code::value(scrub(*block, std::move(code.text), thisOnly), code.order);
    }
    if (code.kind == Code::Kind::Null)
        return Code::statement("");
    std::string text = std::move(code.text);
    if (m_marks && !text.empty() && block->type() != "lvgl_no_screen_update")
    {
        // Around the block's own lines (comment included), not the blocks below it; the end
        // before its last line break, so that indenting the text stays the same.
        std::string comment = scrub(*block, std::string(), true);
        const bool newline = text.back() == '\n';
        if (newline)
            text.pop_back();
        std::string marked = startMark(*block);
        marked += comment + text + endMark(*block) + (newline ? "\n" : "");
        std::string next = thisOnly ? std::string() : statementText(block->nextBlock());
        return Code::statement(marked + next);
    }
    return Code::statement(scrub(*block, std::move(text), thisOnly));
}

std::string Generator::statementText(const Block* block)
{
    Code code = blockToCode(block);
    return code.kind == Code::Kind::Value ? code.text : code.text;
}

std::string Generator::valueToCode(const Block& block, std::string_view input, double outerOrder)
{
    // registerTextGenerators' wrapper: text inputs get str() around values that aren't
    // strings for sure.
    const Block* target = inputTarget(block, input);
    const Input* in = block.input(input);
    const bool textInput = in && in->connection() && checkHas(in->connection()->check(), "String") && !checkHas(in->connection()->check(), "Array");
    if (!target || outputsString(target) || !textInput)
        return valueToCodeInner(block, input, outerOrder);
    std::string code = valueToCodeInner(block, input, order::none);
    return code.empty() ? code : "str(" + code + ")";
}

std::string Generator::valueToCodeInner(const Block& block, std::string_view input, double outerOrder)
{
    const Block* target = inputTarget(block, input);
    if (!target && !block.input(input))
        throw GeneratorError("Input \"" + std::string(input) + "\" doesn't exist on \"" + block.type() + "\"");
    if (!target)
        return {};
    Code tuple = blockToCode(target);
    if (tuple.kind != Code::Kind::Value)
    {
        if (tuple.text.empty())
            return {};
        throw GeneratorError("Expecting tuple from value block: " + target->type());
    }
    std::string code = std::move(tuple.text);
    if (code.empty())
        return {};
    const double inner = tuple.order;
    bool parens = false;
    const double outerClass = std::floor(outerOrder);
    const double innerClass = std::floor(inner);
    if (outerClass <= innerClass)
    {
        if (!(outerClass == innerClass && (outerClass == 0 || outerClass == 99)))
        {
            parens = true;
            static const std::pair<double, double> overrides[] = {
                {order::functionCall, order::member},   {order::functionCall, order::functionCall}, {order::member, order::member},
                {order::member, order::functionCall},   {order::logicalNot, order::logicalNot},     {order::logicalAnd, order::logicalAnd},
                {order::logicalOr, order::logicalOr},
            };
            for (const auto& [o, i] : overrides)
                if (o == outerOrder && i == inner)
                {
                    parens = false;
                    break;
                }
        }
    }
    return parens ? "(" + code + ")" : code;
}

std::string Generator::statementToCode(const Block& block, std::string_view input)
{
    const Block* target = inputTarget(block, input);
    if (!target && !block.input(input))
        throw GeneratorError("Input \"" + std::string(input) + "\" doesn't exist on \"" + block.type() + "\"");
    Code code = blockToCode(target);
    if (code.kind == Code::Kind::Value)
        throw GeneratorError("Expecting code from statement block: " + (target ? target->type() : std::string()));
    return code.text.empty() ? code.text : py::prefixLines(code.text, indent);
}

std::string Generator::scrub(const Block& block, std::string code, bool thisOnly)
{
    std::string commentCode;
    if (!block.output() || !block.output()->target())
    {
        const std::string comment = commentText(block);
        if (!comment.empty())
            commentCode += py::prefixLines(py::wrap(comment, 10000 - 3) + "\n", "# ");
        for (const auto& input : block.inputs())
        {
            if (input->type() != InputType::Value || !input->connection())
                continue;
            const Block* child = input->connection()->target();
            if (!child)
                continue;
            // allNestedComments()
            std::vector<std::string> comments;
            for (const Block* d : descendants(*child))
                if (const std::string c = commentText(*d); !c.empty())
                    comments.push_back(c);
            if (!comments.empty())
            {
                comments.emplace_back();
                commentCode += py::prefixLines(joinLines(comments), "# ");
            }
        }
    }
    const std::string next = thisOnly ? std::string() : statementText(block.nextBlock());
    return commentCode + code + next;
}

std::string Generator::provideFunction(const std::string& desiredName, std::string_view code)
{
    if (m_definitions.get(desiredName).empty())
    {
        const std::string name = m_names.getDistinctName(desiredName, Names::Type::Procedure);
        m_functionNames[desiredName] = name;
        std::string text(py::trim(code));
        for (std::size_t at = text.find(functionNamePlaceholder); at != std::string::npos; at = text.find(functionNamePlaceholder, at + name.size()))
            text.replace(at, functionNamePlaceholder.size(), name);
        // Every two leading spaces become one INDENT.
        std::vector<std::string> lines = splitLines(text);
        for (std::string& line : lines)
        {
            std::size_t spaces = 0;
            while (spaces < line.size() && line[spaces] == ' ')
                ++spaces;
            std::string lead;
            for (std::size_t k = 0; k < spaces / 2; ++k)
                lead += indent;
            if (spaces % 2)
                lead += ' ';
            line = lead + line.substr(spaces);
        }
        m_definitions.set(desiredName, joinLines(lines));
    }
    const auto it = m_functionNames.find(desiredName);
    return it == m_functionNames.end() ? std::string("undefined") : it->second;
}

// ── workspaceToPython (src/codegen/pythonGen.ts) ─────────────────────────────────────────────

namespace
{

const std::set<std::string, std::less<>> pyKeywords = {
    "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif",
    "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or",
    "pass", "raise", "return", "try", "while", "with", "yield",
};

bool isIdentifier(std::string_view name)
{
    // /^[A-Za-z_]\w*$/
    if (name.empty() || (name[0] >= '0' && name[0] <= '9'))
        return false;
    return py::isWordText(name);
}

std::string indentBody(std::string_view text)
{
    const std::string_view t = py::trimEnd(text);
    if (t.empty())
        return "    pass";
    std::vector<std::string> lines = splitLines(t);
    for (std::string& l : lines)
        if (!l.empty())
            l = "    " + l;
    return joinLines(lines);
}

const Block* lastStatement(const Block* first)
{
    const Block* last = nullptr;
    for (const Block* b = first; b; b = b->nextBlock())
        if (b->isEnabled() && b->type() != "lvgl_no_screen_update")
            last = b;
    return last;
}

struct FunctionInfo
{
    std::optional<std::string> name;
    std::vector<std::string> locals;
};

FunctionInfo functionInfo(const Block& block)
{
    FunctionInfo out;
    if (!block.data() || !block.data()->starts_with("{"))
        return out;
    auto parsed = base::parseJson(*block.data());
    if (!parsed || !parsed->is_object())
        return out;
    const Json& o = *parsed;
    if (o.contains("name") && o["name"].is_string())
        out.name = o["name"].get<std::string>();
    if (o.contains("locals") && o["locals"].is_array())
        for (const Json& l : o["locals"])
            if (l.is_string())
                out.locals.push_back(l.get<std::string>());
    return out;
}

bool usesStripOnly(std::string_view type)
{
    return type.starts_with("neopixel_") && type != "neopixel_init" && type != "neopixel_init_pin";
}

std::vector<std::string> assignedVars(Generator& gen, const Block* first, const std::vector<std::string>& exclude)
{
    std::vector<std::string> out;
    for (const Block* b = first; b; b = b->nextBlock())
    {
        for (const Block* d : descendants(*b))
        {
            if (d->type() == "variables_get" || d->type() == "raw_python" || usesStripOnly(d->type()) || !d->isEnabled())
                continue;
            for (const auto& input : d->inputs())
                for (const auto& f : input->fields())
                {
                    if (f->kind() != FieldKind::Variable)
                        continue;
                    const std::string name = gen.getVariableName(f->value());
                    if (std::ranges::find(out, name) == out.end() && std::ranges::find(exclude, name) == exclude.end())
                        out.push_back(name);
                }
        }
    }
    return out;
}

std::string globalLine(Generator& gen, const Block* first, const std::vector<std::string>& exclude)
{
    const std::vector<std::string> names = assignedVars(gen, first, exclude);
    return names.empty() ? std::string() : "global " + joinLines(names, ", ") + "\n";
}

void patchProcedureGlobals(Generator& gen, const Block& block, const std::string& name)
{
    const std::string key = "%" + name;
    const std::string code = gen.definitions().get(key);
    if (code.empty())
        return;
    std::vector<std::string> exclude;
    for (const std::string& v : blockVars(block))
    {
        const Variable* variable = block.workspace().variables().byName(v, "");
        exclude.push_back(gen.getVariableName(variable ? variable->id : v));
    }
    for (const std::string& l : functionInfo(block).locals)
        exclude.push_back(l);
    const std::string line = globalLine(gen, inputTarget(block, "STACK"), exclude);
    std::vector<std::string> lines = splitLines(code);
    const auto defAt = std::ranges::find_if(lines, [&](const std::string& l) { return l.starts_with("def " + name + "("); });
    if (defAt == lines.end())
        return;
    const std::size_t at = static_cast<std::size_t>(defAt - lines.begin());
    const bool hasGlobal = at + 1 < lines.size() && lines[at + 1].starts_with(gen.indent + "global ");
    if (hasGlobal)
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(at + 1));
    if (!line.empty())
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at + 1), gen.indent + std::string(py::trimEnd(line)));
    gen.definitions().set(key, joinLines(lines));
}

std::string foreverLoop(Generator& gen, const std::vector<const Block*>& children)
{
    const Block* last = nullptr;
    std::string text;
    for (const Block* child : children)
    {
        text += gen.statementText(child);
        if (const Block* l = lastStatement(child))
            last = l;
    }
    const std::string_view trimmed = py::trimEnd(text);
    std::vector<std::string> lines;
    if (!trimmed.empty())
        lines = splitLines(trimmed);
    for (std::string& l : lines)
        if (!l.empty())
            l = gen.indent + l;
    std::vector<std::string> body = finishLoopBody(std::move(lines), gen.indent, gen);
    if (!last || last->type() != "hub_wait")
    {
        needsTime(gen);
        std::erase(body, gen.indent + "pass");
        body.push_back(gen.indent + "time.sleep_ms(10)");
    }
    return "while True:\n" + joinLines(body) + "\n";
}

} // namespace

/// MicroPython has no `numbers` module: Blockly's `Number` checks become `(int, float)`.
std::string postProcess(std::string_view code)
{
    // .replace(/^from numbers import Number\n?/gm, "")
    std::string a;
    static constexpr std::string_view numbers = "from numbers import Number";
    for (std::size_t i = 0; i < code.size();)
    {
        const bool lineStart = i == 0 || code[i - 1] == '\n';
        if (lineStart && code.substr(i, numbers.size()) == numbers)
        {
            i += numbers.size();
            if (i < code.size() && code[i] == '\n')
                ++i;
            continue;
        }
        a += code[i++];
    }
    // .replace(/isinstance\(([^,]+),\s*Number\)/g, "isinstance($1, (int, float))")
    std::string out;
    static constexpr std::string_view open = "isinstance(";
    std::size_t i = 0;
    while (i < a.size())
    {
        if (a.compare(i, open.size(), open) == 0)
        {
            const std::size_t argStart = i + open.size();
            const std::size_t comma = a.find(',', argStart);
            if (comma != std::string::npos && comma > argStart)
            {
                std::size_t j = comma + 1;
                while (j < a.size() && std::isspace(static_cast<unsigned char>(a[j])))
                    ++j;
                if (a.compare(j, 7, "Number)") == 0)
                {
                    out += "isinstance(" + a.substr(argStart, comma - argStart) + ", (int, float))";
                    i = j + 7;
                    continue;
                }
            }
        }
        out += a[i++];
    }
    return out;
}

namespace
{

/// Blockly's getTopBlocks(true): top to bottom, with a slight bias for left (SCAN_ANGLE 3°).
std::vector<const Block*> sortedTopBlocks(const Workspace& workspace)
{
    std::vector<const Block*> blocks(workspace.topBlocks().begin(), workspace.topBlocks().end());
    const double offset = std::sin(3 * 3.14159265358979323846 / 180);
    std::ranges::stable_sort(blocks, [&](const Block* a, const Block* b) {
        return a->position().y + offset * a->position().x < b->position().y + offset * b->position().x;
    });
    return blocks;
}

GeneratedPython generate(const Workspace& workspace, const CodegenContext& context, bool marks)
{
    Generator gen(workspace, context, marks);
    gen.init();

    std::vector<std::string> allVarNames;
    for (const Variable* v : workspace.variables().all())
        allVarNames.push_back(gen.getVariableName(v->id));
    const std::vector<const Block*> tops = sortedTopBlocks(workspace);
    std::set<std::string, std::less<>> procNames;
    for (const Block* top : tops)
    {
        if (!isDefinition(*top))
            continue;
        gen.blockToCode(top);
        const std::string name = gen.getProcedureName(top->fieldValue("NAME"));
        procNames.insert(name);
        patchProcedureGlobals(gen, *top, name);
    }

    std::vector<std::string> mainBodies;
    std::vector<std::string> handlerDefs;
    std::map<std::string, int> buttonCounts;
    std::set<std::string, std::less<>> handlerNames;
    const auto handlerName = [&](const Block& top, const std::function<std::string()>& fallback) {
        const std::string wanted = functionInfo(top).name.value_or("");
        const auto free = [&](const std::string& n) {
            return !handlerNames.contains(n) && !procNames.contains(n) && std::ranges::find(allVarNames, n) == allVarNames.end() && !pyKeywords.contains(n);
        };
        std::string name = isIdentifier(wanted) && free(wanted) ? wanted : fallback();
        const std::string base = name;
        for (int n = 2; !free(name); ++n)
            name = base + "_" + std::to_string(n);
        handlerNames.insert(name);
        return name;
    };
    const auto marked = [&](const Block& top, std::string text) {
        std::string start = gen.startMark(top);
        return start + text + gen.endMark(top);
    };
    std::vector<const Block*> foreverChildren;
    bool hasForever = false;

    for (const Block* top : tops)
    {
        const std::string& type = top->type();
        if (type == "when_program_starts")
        {
            if (const Block* child = inputTarget(*top, "DO"))
            {
                std::string text = gen.statementText(child);
                if (!text.empty())
                    mainBodies.push_back(std::move(text));
            }
        }
        else if (type == "program_forever")
        {
            if (const Block* child = inputTarget(*top, "DO"))
                foreverChildren.push_back(child);
            hasForever = true;
        }
        else if (type == "on_button_pressed")
        {
            const std::string btn = top->fieldValue("BTN");
            if (btn != "center" && btn != "up" && btn != "down" && btn != "left" && btn != "right")
                continue;
            const Block* child = inputTarget(*top, "DO");
            const std::string body = child ? gen.statementText(child) : std::string();
            const int n = ++buttonCounts[btn];
            const std::string name = handlerName(*top, [&] { return "_on_btn_" + btn + (n == 1 ? std::string() : "_" + std::to_string(n)); });
            handlerDefs.push_back(marked(*top, "@hub.buttons.on(\"" + btn + "\")\ndef " + name + "():\n" + indentBody(globalLine(gen, child, functionInfo(*top).locals) + body)));
        }
        else if (type == netHat)
        {
            const std::string msg = top->fieldValue("NAME");
            if (msg.empty())
                continue;
            needsLpf2(gen);
            const Block* child = inputTarget(*top, "DO");
            const std::string body = child ? gen.statementText(child) : std::string();
            const std::string name = handlerName(*top, [&] {
                // msg.replace(/\W+/g, "_").replace(/^_+|_+$/g, "") || "message"
                std::string s;
                for (char c : msg)
                {
                    if (py::isWord(c))
                        s += c;
                    else if (s.empty() || s.back() != '\x7f')
                        s += '\x7f';
                }
                for (char& c : s)
                    if (c == '\x7f')
                        c = '_';
                const std::size_t a = s.find_first_not_of('_');
                s = a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of('_') - a + 1);
                return "_on_msg_" + (s.empty() ? std::string("message") : s);
            });
            std::vector<std::string> exclude = functionInfo(*top).locals;
            for (const std::string& p : netHandlerParams())
                exclude.push_back(p);
            handlerDefs.push_back(marked(*top, "@hub.net.on(" + pyString(msg) + ")\ndef " + name + "(" + joinLines(netHandlerParams(), ", ") + "):\n" +
                                                   indentBody(globalLine(gen, child, exclude) + body)));
        }
        else if (type == "scene_on_event")
        {
            const auto [module, widget] = splitWidgetRef(top->fieldValue("WIDGET"));
            const SceneWidgetInfo* info = !module.empty() && !widget.empty() ? findSceneWidget(context, module, widget) : nullptr;
            if (!info)
                continue;
            needsScene(gen, module);
            const Block* child = inputTarget(*top, "DO");
            const std::string body = child ? gen.statementText(child) : std::string();
            const auto [params, prelude] = eventParams(&info->kind, body);
            const std::string name = handlerName(*top, [&] {
                std::string m = module;
                std::ranges::replace(m, '.', '_');
                return "_on_" + m + "_" + widget;
            });
            handlerDefs.push_back(marked(*top, "def " + name + "(" + params + "):\n" + indentBody(globalLine(gen, child, functionInfo(*top).locals) + prelude + body) +
                                                   "\n\n\n" + module + ".on(\"" + widget + "\", " + name + ")"));
        }
    }

    if (!buttonCounts.empty())
        gen.definitions().set("hub_lpf2_import", "import hub, lpf2");

    const std::string foreverCode = hasForever ? foreverLoop(gen, foreverChildren) : std::string();

    std::vector<std::string> emitParts = handlerDefs;
    std::string main;
    for (const std::string& b : mainBodies)
        main += b;
    main += foreverCode;
    main = std::string(py::trimEnd(main));
    if (!main.empty())
        emitParts.push_back(main);

    const std::string body(py::trimEnd(stripNoScreenUpdate(joinLines(emitParts, "\n\n\n"))));
    const std::string combined = gen.finish("");
    const std::size_t sep = combined.find("\n\n\n");
    const std::string preamble = sep != std::string::npos ? combined.substr(0, sep) : std::string(py::trimEnd(combined));

    std::vector<std::string> parts;
    if (!preamble.empty())
        parts.push_back(preamble);
    if (!body.empty())
        parts.push_back(body);
    GeneratedPython out;
    if (parts.empty())
        return out;
    // Markers left in functions (not directly in a loop) go too.
    out.code = postProcess(stripNoScreenUpdate(joinLines(parts, "\n\n"))) + "\n";
    if (marks)
    {
        // Lines of each marked block; the markers themselves go.
        std::vector<std::pair<int, int>> ranges(gen.markedIds().size(), {-1, -1});
        std::string plain;
        int line = 0;
        for (std::size_t i = 0; i < out.code.size(); ++i)
        {
            const char c = out.code[i];
            if (c == '\x01' || c == '\x03')
            {
                const std::size_t end = out.code.find('\x02', i);
                if (end == std::string::npos)
                    break;
                const std::size_t index = std::stoul(out.code.substr(i + 1, end - i - 1));
                if (index < ranges.size())
                    (c == '\x01' ? ranges[index].first : ranges[index].second) = line;
                i = end;
                continue;
            }
            if (c == '\n')
                ++line;
            plain += c;
        }
        out.code = std::move(plain);
        for (std::size_t i = 0; i < ranges.size(); ++i)
            if (ranges[i].first >= 0 && ranges[i].second >= ranges[i].first)
                out.lines.push_back({gen.markedIds()[i], ranges[i].first, ranges[i].second});
        std::ranges::stable_sort(out.lines, [](const BlockLines& a, const BlockLines& b) { return a.first != b.first ? a.first < b.first : a.last > b.last; });
    }
    return out;
}

} // namespace

} // namespace codegen

namespace tob
{
std::string postProcessPython(std::string_view code)
{
    return codegen::postProcess(code);
}
} // namespace tob

base::Result<GeneratedPython> workspaceToPython(const Workspace& workspace, const CodegenContext& context, bool withLines)
{
    try
    {
        GeneratedPython out = codegen::generate(workspace, context, false);
        if (withLines)
        {
            // A second run with markers around statements; used only when it wrote the same.
            GeneratedPython markedRun = codegen::generate(workspace, context, true);
            if (markedRun.code == out.code)
                out.lines = std::move(markedRun.lines);
        }
        return out;
    }
    catch (const codegen::GeneratorError& e)
    {
        return base::fail(errors::kCodegenFailed, e.what(), {{"error", e.what()}});
    }
    catch (const std::exception& e)
    {
        return base::fail(errors::kCodegenFailed, e.what(), {{"error", e.what()}});
    }
}

} // namespace b2op::blocks
