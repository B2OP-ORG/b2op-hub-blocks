#pragma once

#include "python/Ast.h"

#include <string>
#include <string_view>
#include <vector>

// Tokenizer and recursive-descent parser for Python → blocks (a port of the web app's
// src/codegen/pythonToBlocks/parser.ts). Never fails as a whole: a statement it can't read
// becomes Raw over its lines (and its indented block), expressions it doesn't model Opaque.
namespace b2op::python
{

enum class TokType
{
    Name,
    Number,
    String,
    Op,
    Newline,
    Indent,
    Dedent,
    Comment,
    Eof,
    Error,
};

struct Tok
{
    TokType type = TokType::Eof;
    std::string value;
    std::size_t start = 0;
    std::size_t end = 0;
    /// Comment: alone on its line.
    bool own = false;
    /// String: decoded value; nothing for f-strings and bytes.
    std::optional<std::string> str;
    /// Newline, Indent, own-line Comment: column of the line.
    int col = 0;
};

/// The tokens of the parser (the highlighter has its own tokenizer).
std::vector<Tok> lexPython(std::string_view source);

/// Parses Python ("\r\n" and "\r" become "\n" first). Never fails.
Module parsePython(std::string_view source);
/// Exactly one expression, or null.
ExprPtr parseExpression(std::string_view source);

} // namespace b2op::python
