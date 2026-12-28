#include "editor/CodeEditor.h"
#include "editor/Markdown.h"
#include "editor/TextSearch.h"

#include "UiHarness.h"

#include <doctest/doctest.h>

#include <random>

using namespace b2op;
using namespace b2op::ui;
using lsp::Position;
using lsp::Range;

namespace
{

/// Code points of a UTF-8 text, to make random positions.
std::vector<std::u32string> linesOf(const std::string& text)
{
    std::vector<std::u32string> lines{U""};
    for (const char32_t c : python::toCodePoints(text))
    {
        if (c == U'\n')
            lines.emplace_back();
        else
            lines.back() += c;
    }
    return lines;
}

} // namespace

TEST_CASE("the editor keeps the text exactly as given")
{
    test::UiHarness ui;
    CodeEditor editor;
    for (const char* text : {"", "a", "a\n", "a\n\n", "\n", "név = '😀'\n\tx\n", "no newline at the end"})
    {
        editor.setText(text);
        CHECK(editor.text() == text);
    }
}

TEST_CASE("edits in random order equal a simple string model, and undo returns every step")
{
    test::UiHarness ui;
    CodeEditor editor;
    std::string model = "def f():\n    return 'árvíztűrő'\n\n# 😀 emoji\n\tx = 1\n";
    editor.setText(model);
    REQUIRE(editor.text() == model);
    editor.applyEdits({{{{3, 2}, {3, 2}}, "x"}});
    REQUIRE(editor.text() == "def f():\n    return 'árvíztűrő'\n\n# x😀 emoji\n\tx = 1\n");
    editor.undo();
    REQUIRE(editor.text() == model);
    std::vector<std::string> history{model};
    std::mt19937 random(7);
    const std::string pieces[] = {"x", "ő", "😀", "\n", "\t", "    ", "()", "abc\ndef", ""};
    for (int round = 0; round < 300; ++round)
    {
        const std::vector<std::u32string> lines = linesOf(model);
        const auto randomPosition = [&] {
            const std::size_t line = random() % lines.size();
            return Position{line, random() % (lines[line].size() + 1)};
        };
        Position a = randomPosition();
        Position b = random() % 3 == 0 ? randomPosition() : a;
        if (b < a)
            std::swap(a, b);
        const std::string piece = pieces[random() % std::size(pieces)];
        if (a == b && piece.empty())
            continue; // nothing to do, and no step for undo
        editor.applyEdits({{{a, b}, piece}});
        const std::size_t from = lsp::offsetOf(model, a);
        const std::size_t to = lsp::offsetOf(model, b);
        model = model.substr(0, from) + piece + model.substr(to);
        INFO("round ", round, " ", a.line, ":", a.column, "-", b.line, ":", b.column, " [", piece, "]");
        REQUIRE(editor.text() == model);
        history.push_back(model); // also when nothing changed: it is a step all the same
    }
    // Back to the start, step by step, and forward again.
    for (std::size_t i = history.size() - 1; i > 0; --i)
    {
        editor.undo();
        REQUIRE(editor.text() == history[i - 1]);
    }
    for (std::size_t i = 1; i < history.size(); ++i)
    {
        editor.redo();
        REQUIRE(editor.text() == history[i]);
    }
}

TEST_CASE("several edits at once are one step, positions refer to the text before")
{
    test::UiHarness ui;
    CodeEditor editor;
    editor.setText("a = 1\nb = a + a\n");
    editor.applyEdits({{{{0, 0}, {0, 1}}, "speed"}, {{{1, 4}, {1, 5}}, "speed"}, {{{1, 8}, {1, 9}}, "speed"}});
    CHECK(editor.text() == "speed = 1\nb = speed + speed\n");
    editor.undo();
    CHECK(editor.text() == "a = 1\nb = a + a\n");
}

TEST_CASE("a change from outside keeps the cursor where it can")
{
    test::UiHarness ui;
    CodeEditor editor;
    editor.setText("one\ntwo\nthree\n");
    editor.setCursor({2, 3});
    ui.content = [&] { editor.draw("##e", {400, 300}); };
    ui.frames(2);
    editor.updateText("zero\none\ntwo\nthree\n");
    ui.frames(2);
    CHECK(editor.text() == "zero\none\ntwo\nthree\n");
    CHECK(editor.cursor() == Position{3, 3});
}

TEST_CASE("indentation comes from the file when asked")
{
    test::UiHarness ui;
    CodeEditor editor;
    CodeEditor::Options options;
    options.tabSize = 4;
    options.insertSpaces = true;
    options.detectIndentation = true;
    editor.setOptions(options);
    editor.setText("if a:\n  b()\n  if c:\n    d()\n");
    CHECK(editor.tabSize() == 2);
    CHECK(editor.insertsSpaces());
    editor.setText("if a:\n\tb()\n");
    CHECK(!editor.insertsSpaces());
    options.detectIndentation = false;
    editor.setOptions(options);
    CHECK(editor.insertsSpaces());
    CHECK(editor.tabSize() == 4);
}

TEST_CASE("words and lines count code points")
{
    test::UiHarness ui;
    CodeEditor editor;
    editor.setText("x = név😀 + y\n");
    CHECK(editor.wordAt({0, 5}) == "név");
    CHECK(editor.wordRange({0, 5}) == Range{{0, 4}, {0, 7}});
    CHECK(editor.wordAt({0, 11}) == "y");
    CHECK(editor.lineCount() == 2);
    CHECK(editor.line(0) == "x = név😀 + y");
}

TEST_CASE("typing goes in as one step, until the cursor moves")
{
    test::UiHarness ui;
    CodeEditor editor;
    editor.setText("");
    ui.content = [&] { editor.draw("##e", {400, 300}); };
    ui.frames(2);
    editor.focus();
    ui.frames(2);
    ui.type("print");
    ui.key(ImGuiKey_Enter);
    ui.type("x");
    ui.frames(2);
    CHECK(editor.text().starts_with("print\n"));
    CHECK(editor.text().ends_with("x"));
    editor.undo();
    editor.undo();
    CHECK(editor.text() == "print");
    editor.undo();
    CHECK(editor.text().empty());
}

TEST_CASE("a read-only editor records nothing, and a step that fits nowhere any more goes")
{
    test::UiHarness ui;
    const auto scope = undo::Scope::create();
    CodeEditor editor(scope);
    editor.setText("a\n");
    editor.applyEdits({{{{0, 0}, {0, 1}}, "b"}});
    CodeEditor::Options options;
    options.readOnly = true;
    editor.setOptions(options);
    editor.updateText("something else\n");
    options.readOnly = false;
    editor.setOptions(options);
    REQUIRE(scope->canUndo());
    editor.undo();
    CHECK(editor.text() == "something else\n");
    CHECK_FALSE(scope->canUndo());
    CHECK_FALSE(scope->canRedo());
    {
        CodeEditor other(scope);
        other.setText("x");
        other.applyEdits({{{{0, 0}, {0, 0}}, "y"}});
        CHECK(scope->canUndo());
    }
    CHECK_FALSE(scope->canUndo());
}

TEST_CASE("search finds text, words and regular expressions, per line")
{
    const std::string text = "speed = 50\nSpeed(speed)\nspeedy = ő + speed\n";
    const auto ranges = [&](const SearchQuery& q) {
        std::vector<Range> r;
        for (const SearchMatch& m : findMatches(text, q).value())
            r.push_back(m.range);
        return r;
    };
    CHECK(ranges({.text = "speed"}).size() == 5);
    CHECK(ranges({.text = "speed", .matchCase = true}).size() == 4);
    CHECK(ranges({.text = "speed", .wholeWord = true}).size() == 4);
    // Columns in code points: "ő" is two bytes.
    CHECK(ranges({.text = "speed", .matchCase = true, .wholeWord = true}).back() == Range{{2, 13}, {2, 18}});
    CHECK(ranges({.text = "s(p)eed\\(", .regex = true}).size() == 1);
    CHECK(ranges({.text = "a.b"}).empty()); // plain text: the dot is a dot
    CHECK(!findMatches(text, {.text = "(", .regex = true}));
    CHECK(findMatches(text, {}).value().empty());

    const std::vector<SearchMatch> matches = findMatches(text, {.text = "(s)peed", .matchCase = true, .regex = true}, "$1low").value();
    CHECK(replaceMatches(text, matches) == "slow = 50\nSpeed(slow)\nslowy = ő + slow\n");
    const std::vector<SearchMatch> plain = findMatches(text, {.text = "speed", .wholeWord = true}, "$1").value();
    CHECK(replaceMatches(text, plain) == "$1 = 50\n$1($1)\nspeedy = ő + $1\n");
}

TEST_CASE("replacements can keep the case of what they replace")
{
    CHECK(withCaseOf("motor", "SPEED") == "MOTOR");
    CHECK(withCaseOf("Motor", "speed") == "motor");
    CHECK(withCaseOf("motor", "Speed") == "Motor");
    CHECK(withCaseOf("Motor", "sPEED") == "motor");
    CHECK(withCaseOf("motor", "42") == "motor");
    CHECK(withCaseOf("", "Speed").empty());

    const std::string text = "speed Speed SPEED";
    const auto replaced = [&](bool preserve) {
        return replaceMatches(text, findMatches(text, {.text = "speed", .preserveCase = preserve}, "power").value());
    };
    CHECK(replaced(false) == "power power power");
    CHECK(replaced(true) == "power Power POWER");
}

TEST_CASE("file patterns work as in VS Code")
{
    CHECK(matchesGlobs("main.py", "*.py"));
    CHECK(matchesGlobs("lib/motor.py", "*.py"));
    CHECK_FALSE(matchesGlobs("lib/motor.json", "*.py"));
    CHECK(matchesGlobs("lib/motor.py", "lib"));
    CHECK(matchesGlobs("src/lib/motor.py", "lib/"));
    CHECK_FALSE(matchesGlobs("library.py", "lib"));
    CHECK(matchesGlobs("lib/motor.py", "./lib/*.py"));
    CHECK_FALSE(matchesGlobs("src/lib/motor.py", "./lib/*.py"));
    CHECK(matchesGlobs("a/b/c/scene.json", "**/*.json"));
    CHECK(matchesGlobs("Main.PY", "main.py"));
    CHECK(matchesGlobs("lib/x.txt", "*.py, *.txt"));
    CHECK(matchesGlobs("lib/x.txt", "*.{py,txt}"));
    CHECK(matchesGlobs("motor2.py", "motor[0-9].py"));
    CHECK_FALSE(matchesGlobs("motorx.py", "motor[0-9].py"));
    CHECK(matchesGlobs("motorx.py", "motor[!0-9].py"));
    CHECK(matchesGlobs("ő.py", "?.py"));
    CHECK_FALSE(matchesGlobs("lib/x.py", "lib*.py"));
    CHECK_FALSE(matchesGlobs("x.py", " , "));
}

TEST_CASE("documentation text becomes rich text")
{
    CHECK(markdownInline("Use ``sleep_us()`` or `x < 3`") == "Use <code>sleep_us()</code> or <code>x &lt; 3</code>");
    CHECK(markdownInline("**bold** and *it*, snake_case_name") == "<b>bold</b> and <i>it</i>, snake_case_name");
    CHECK(markdownInline("for *ms* will") == "for <i>ms</i> will");
    CHECK(markdownInline("see :func:`play_midi` & more") == "see <code>play_midi</code> &amp; more");
    CHECK(markdownInline("2 * 3 * 4") == "2 * 3 * 4");
}
