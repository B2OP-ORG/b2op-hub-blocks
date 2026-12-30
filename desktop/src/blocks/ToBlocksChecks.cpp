// Whether two Python texts are the same program (src/codegen/translate.ts), and
// checkTranslation(): Python → blocks → Python.

#include "CodegenCore.h"
#include "ToBlocksCore.h"

#include "python/Parser.h"

#include <algorithm>
#include <functional>

namespace b2op::blocks
{

namespace
{

using namespace tob;
using namespace codegen;

bool isLegacyTagLine(std::string_view line)
{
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
    return i > spaces && i + 1 < line.size() && line[i] == 'v' && std::isdigit(static_cast<unsigned char>(line[i + 1]));
}

std::string stripHeader(std::string_view content)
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

std::string aliasKey(const Stmt& s, const python::Alias& a)
{
    if (s.kind == StmtKind::Import)
        return "import " + a.name + " as " + (a.asname ? *a.asname : a.name);
    return "from " + s.module + " import " + a.name + " as " + (a.asname ? *a.asname : a.name);
}

std::set<std::string, std::less<>> importSet(const std::vector<StmtPtr>& body)
{
    std::set<std::string, std::less<>> out;
    for (const StmtPtr& s : body)
        if (s->kind == StmtKind::Import || s->kind == StmtKind::ImportFrom)
            for (const python::Alias& a : s->aliases)
                out.insert(aliasKey(*s, a));
    return out;
}

void collectComments(const std::vector<StmtPtr>& stmts, std::vector<std::string>& out)
{
    for (const StmtPtr& s : stmts)
    {
        out.insert(out.end(), s->comments.begin(), s->comments.end());
        if (s->trailing)
            out.push_back(*s->trailing);
        if (s->kind == StmtKind::If || s->kind == StmtKind::While || s->kind == StmtKind::For)
        {
            collectComments(s->body, out);
            collectComments(s->orelse, out);
        }
        else if (s->kind == StmtKind::FunctionDef)
            collectComments(s->body, out);
    }
}

bool isHandlerRegistration(const Stmt& s, const std::set<std::string, std::less<>>& defNames)
{
    if (s.kind != StmtKind::Expr || s.value->kind != ExprKind::Call)
        return false;
    const Expr& c = *s.value;
    return c.left->kind == ExprKind::Attribute && c.left->text == "on" && c.items.size() == 2 && c.items[0]->kind == ExprKind::Str &&
           c.items[1]->kind == ExprKind::Name && defNames.contains(c.items[1]->text);
}

/// A function's structure: `global` statements count only for names the function assigns.
std::string functionKey(const Stmt& def, std::string_view source)
{
    std::set<std::string, std::less<>> declared;
    std::set<std::string, std::less<>> assigned;
    const std::function<void(const ExprPtr&)> addTarget = [&](const ExprPtr& e) {
        if (e->kind == ExprKind::Name)
            assigned.insert(e->text);
        else if (e->kind == ExprKind::Tuple || e->kind == ExprKind::List)
            for (const ExprPtr& x : e->items)
                addTarget(x);
    };
    const std::function<std::vector<StmtPtr>(const std::vector<StmtPtr>&)> strip = [&](const std::vector<StmtPtr>& stmts) {
        std::vector<StmtPtr> out;
        for (const StmtPtr& s : stmts)
        {
            switch (s->kind)
            {
            case StmtKind::Global: declared.insert(s->names.begin(), s->names.end()); break;
            case StmtKind::Assign:
                for (const ExprPtr& t : s->targets)
                    addTarget(t);
                out.push_back(s);
                break;
            case StmtKind::AugAssign:
                addTarget(s->target);
                out.push_back(s);
                break;
            case StmtKind::For:
            {
                addTarget(s->target);
                auto copy = std::make_shared<Stmt>(*s);
                copy->body = strip(s->body);
                copy->orelse = strip(s->orelse);
                out.push_back(copy);
                break;
            }
            case StmtKind::If:
            case StmtKind::While:
            {
                auto copy = std::make_shared<Stmt>(*s);
                copy->body = strip(s->body);
                copy->orelse = strip(s->orelse);
                out.push_back(copy);
                break;
            }
            case StmtKind::Raw:
            {
                // Names in verbatim code may be assigned there.
                const std::string_view text = source.substr(s->start, s->end - s->start);
                for (std::size_t i = 0; i < text.size();)
                {
                    const char c = text[i];
                    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_')
                    {
                        std::size_t j = i + 1;
                        while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_'))
                            ++j;
                        assigned.insert(std::string(text.substr(i, j - i)));
                        i = j;
                    }
                    else
                        ++i;
                }
                out.push_back(s);
                break;
            }
            default: out.push_back(s);
            }
        }
        return out;
    };
    Stmt copy = def;
    copy.body.clear();
    for (const StmtPtr& s : strip(def.body))
        if (s->kind != StmtKind::Comment)
            copy.body.push_back(s);
    std::string needed;
    for (const std::string& n : declared)
        if (assigned.contains(n))
            needed += (needed.empty() ? "" : ",") + n;
    return python::dump(copy, source) + "|global:" + needed;
}

struct Structure
{
    std::string key;
    std::set<std::string, std::less<>> decls;
};

Structure structure(const python::Module& mod, const std::vector<StmtPtr>* only = nullptr, const std::set<std::string, std::less<>>* ignoreImports = nullptr)
{
    const std::vector<StmtPtr>& body = only ? *only : mod.body;
    std::set<std::string, std::less<>> imports;
    std::vector<std::string> comments;
    std::vector<StmtPtr> rest;
    Structure out;
    std::vector<std::string> defs;
    std::set<std::string, std::less<>> defNames;
    for (const StmtPtr& s : body)
        if (s->kind == StmtKind::FunctionDef)
            defNames.insert(s->name);
    bool decls = true;
    for (const StmtPtr& s : body)
    {
        if (s->kind == StmtKind::FunctionDef)
        {
            defs.push_back(functionKey(*s, mod.source));
            collectComments({s}, comments);
            continue;
        }
        if (isHandlerRegistration(*s, defNames))
        {
            defs.push_back(python::dump(*s, mod.source));
            collectComments({s}, comments);
            continue;
        }
        if (s->kind == StmtKind::Import || s->kind == StmtKind::ImportFrom)
        {
            for (const python::Alias& a : s->aliases)
                if (const std::string key = aliasKey(*s, a); !ignoreImports || !ignoreImports->contains(key))
                    imports.insert(key);
            comments.insert(comments.end(), s->comments.begin(), s->comments.end());
            if (s->trailing)
                comments.push_back(*s->trailing);
            continue;
        }
        const bool isDecl = s->kind == StmtKind::Assign && s->targets.size() == 1 && s->targets[0]->kind == ExprKind::Name && s->value->kind == ExprKind::Const &&
                            s->value->text == "None" && s->comments.empty() && !s->trailing;
        if (decls && isDecl)
        {
            out.decls.insert(s->targets[0]->text);
            continue;
        }
        if (s->kind != StmtKind::Comment)
            decls = false;
        rest.push_back(s);
    }
    collectComments(rest, comments);
    // JavaScript sorts strings by UTF-16 code units; byte order of UTF-8 is the same for
    // everything but characters outside the BMP against U+E000–U+FFFF.
    std::ranges::sort(defs);
    std::ranges::sort(comments);
    std::string importText;
    for (const std::string& i : imports)
        importText += (importText.empty() ? "" : "\n") + i;
    std::vector<StmtPtr> code;
    for (const StmtPtr& s : rest)
        if (s->kind != StmtKind::Comment)
            code.push_back(s);
    out.key = importText + "\n" + joinLines(defs) + "\n" + python::dump(code, mod.source) + "\n" + joinLines(comments);
    return out;
}

bool sameStructure(const Structure& a, const Structure& b)
{
    return a.key == b.key && std::ranges::all_of(b.decls, [&](const std::string& d) { return a.decls.contains(d); });
}

} // namespace

std::string normalizePython(std::string_view src)
{
    std::string text;
    for (std::size_t i = 0; i < src.size(); ++i)
    {
        if (src[i] == '\r')
        {
            text += '\n';
            if (i + 1 < src.size() && src[i + 1] == '\n')
                ++i;
        }
        else
            text += src[i];
    }
    std::vector<std::string> lines;
    for (std::string& l : splitLines(text))
    {
        if (isLegacyTagLine(l))
            continue;
        while (!l.empty() && std::isspace(static_cast<unsigned char>(l.back())))
            l.pop_back();
        lines.push_back(std::move(l));
    }
    std::string joined = joinLines(lines);
    // .replace(/\n{3,}/g, "\n\n").trim()
    std::string out;
    for (std::size_t i = 0; i < joined.size();)
    {
        if (joined[i] == '\n')
        {
            std::size_t j = i;
            while (j < joined.size() && joined[j] == '\n')
                ++j;
            out.append(j - i >= 3 ? 2 : j - i, '\n');
            i = j;
            continue;
        }
        out += joined[i++];
    }
    std::size_t a = 0;
    while (a < out.size() && std::isspace(static_cast<unsigned char>(out[a])))
        ++a;
    std::size_t b = out.size();
    while (b > a && std::isspace(static_cast<unsigned char>(out[b - 1])))
        --b;
    return out.substr(a, b - a);
}

bool samePython(std::string_view a, std::string_view b)
{
    const std::string na = normalizePython(stripHeader(a));
    const std::string nb = normalizePython(stripHeader(b));
    if (na == nb)
        return true;
    return sameStructure(structure(python::parsePython(na)), structure(python::parsePython(nb)));
}

bool sameProgram(std::string_view regen, std::string_view source, const TemplateSet& templates)
{
    if (samePython(regen, source))
        return true;
    const python::Module src = python::parsePython(normalizePython(stripHeader(source)));
    std::set<std::string, std::less<>> srcKeys;
    for (const StmtPtr& s : src.body)
        srcKeys.insert(python::dump(*s, src.source));
    const auto srcImports = importSet(src.body);
    const python::Module rm = python::parsePython(normalizePython(stripHeader(regen)));
    std::vector<StmtPtr> keep;
    for (const StmtPtr& s : rm.body)
    {
        const bool boilerplate = templates.knownDefs.contains(python::dump(*s, rm.source));
        if (s->kind == StmtKind::Import || s->kind == StmtKind::ImportFrom || !(boilerplate && !srcKeys.contains(python::dump(*s, rm.source))))
            keep.push_back(s);
    }
    std::set<std::string, std::less<>> extraImports;
    for (const std::string& k : importSet(rm.body))
        if (!srcImports.contains(k))
            extraImports.insert(k);
    return sameStructure(structure(rm, &keep, &extraImports), structure(src));
}

TranslationCheck checkTranslation(std::string_view source, const CodegenContext& context, const std::shared_ptr<const Library>& library)
{
    const std::string body = stripHeader(source);
    PythonTranslation t = pythonToBlocks(body, context, library);
    TranslationCheck out;
    out.hasRaw = t.hasRaw;
    out.workspace = std::move(t.workspace);
    const auto regen = pythonOfWorkspace(out.workspace, context, library);
    out.regen = regen ? *regen : std::string();
    out.roundTripOk = regen && sameProgram(out.regen, body, *templatesFor(library, context));
    return out;
}

} // namespace b2op::blocks
