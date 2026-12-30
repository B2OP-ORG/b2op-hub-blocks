#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The Python subset Python → blocks understands (a port of the web app's
// src/codegen/pythonToBlocks/ast.ts). Every node keeps its source span, [start, end) byte
// offsets, so anything without a block can be kept as it was written.
namespace b2op::python
{

enum class ExprKind
{
    Name,
    Num,
    Str,
    Const,
    BinOp,
    UnaryOp,
    BoolOp,
    Compare,
    Call,
    Attribute,
    Subscript,
    Slice,
    List,
    Tuple,
    Dict,
    IfExp,
    /// Valid Python never mapped (lambda, comprehension, f-string, …).
    Opaque,
};

struct Expr;
using ExprPtr = std::shared_ptr<Expr>;

struct Keyword
{
    std::string arg;
    ExprPtr value;
};

struct Expr
{
    ExprKind kind = ExprKind::Opaque;
    std::size_t start = 0;
    std::size_t end = 0;
    /// Name: the name. Attribute: the attribute. Str: the decoded text. Const: "True",
    /// "False" or "None". BinOp, UnaryOp, BoolOp: the operator.
    std::string text;
    /// Num: as written, and its value.
    std::string raw;
    double number = 0;
    /// BinOp, BoolOp, Compare: the left side. UnaryOp: the operand. Call: the function.
    /// Attribute, Subscript: the object. IfExp: the value if true.
    ExprPtr left;
    /// BinOp, BoolOp: the right side. Subscript: the index.
    ExprPtr right;
    /// IfExp: test and value if false. Slice: its three parts (each may be null).
    ExprPtr test, orelse;
    ExprPtr lower, upper, step;
    /// Call: arguments. List, Tuple: elements. Compare: right sides. Dict: keys.
    std::vector<ExprPtr> items;
    /// Dict: values.
    std::vector<ExprPtr> values;
    /// Compare: operators.
    std::vector<std::string> ops;
    std::vector<Keyword> keywords;
};

struct Alias
{
    std::string name;
    std::optional<std::string> asname;
};

enum class StmtKind
{
    Expr,
    Assign,
    AugAssign,
    If,
    While,
    For,
    FunctionDef,
    Return,
    Pass,
    Break,
    Continue,
    Global,
    Import,
    ImportFrom,
    /// Anything else (class, try, with, code that doesn't parse): kept as written.
    Raw,
    /// Comment lines with no statement after them in their block.
    Comment,
};

struct Stmt;
using StmtPtr = std::shared_ptr<Stmt>;

struct Stmt
{
    StmtKind kind = StmtKind::Raw;
    std::size_t start = 0;
    std::size_t end = 0;
    /// Column of the statement's first line.
    int indent = 0;
    /// Comment lines right above it (without "# ").
    std::vector<std::string> comments;
    /// Comment at the end of its (first) line.
    std::optional<std::string> trailing;

    /// Expr, Assign, AugAssign: the value. Return: the value or null.
    ExprPtr value;
    /// Assign: targets.
    std::vector<ExprPtr> targets;
    /// AugAssign, For: target.
    ExprPtr target;
    /// AugAssign: the operator without "=".
    std::string op;
    /// If, While: condition. For: what it iterates.
    ExprPtr test;
    ExprPtr iter;
    std::vector<StmtPtr> body;
    std::vector<StmtPtr> orelse;
    /// If: written as `elif`.
    bool elif = false;
    /// FunctionDef: name, parameters, decorators.
    std::string name;
    std::vector<std::string> params;
    std::vector<ExprPtr> decorators;
    /// Global: names.
    std::vector<std::string> names;
    /// Import, ImportFrom.
    std::vector<Alias> aliases;
    std::string module;
    /// Raw: a `break` / `continue` in it may leave an enclosing loop.
    bool exits = false;
};

struct Module
{
    std::string source;
    std::vector<StmtPtr> body;
};

/// Source of a statement, whole lines, dedented to column 0, without trailing whitespace.
std::string stmtText(std::string_view source, const Stmt& s);
std::string exprText(std::string_view source, const Expr& e);

/// Canonical structure of a node: no spans, comments or spelling (parentheses, quotes,
/// number formatting). Raw and Opaque nodes compare by their whitespace-collapsed text.
std::string dump(const Expr* e, std::string_view source);
std::string dump(const Stmt& s, std::string_view source);
std::string dump(const std::vector<StmtPtr>& stmts, std::string_view source);

/// A deep copy with every span moved by `offset`.
ExprPtr shiftSpans(const Expr& e, std::ptrdiff_t offset);

} // namespace b2op::python
