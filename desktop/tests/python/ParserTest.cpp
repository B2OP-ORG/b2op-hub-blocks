// The parser of Python → blocks. Its results are checked as part of the Python → blocks golden
// files (tests/blocks/ToBlocksTest.cpp); here: it never fails, never loses text, and reads
// what it should.

#include "python/Parser.h"

#include "base/Files.h"
#include "base/Json.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <functional>
#include <random>

using namespace b2op;
using namespace b2op::python;

namespace
{

/// Every Python source of the golden files.
std::vector<std::string> sources()
{
    std::vector<std::string> out;
    for (const char* file : {"toBlocks", "toBlocksTests"})
    {
        const auto golden = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "codegen" / (std::string(file) + ".json"));
        REQUIRE(golden.has_value());
        for (const auto& c : (*golden)["cases"])
            out.push_back(c["python"].get<std::string>());
    }
    return out;
}

void checkSpans(const std::vector<StmtPtr>& stmts, std::size_t size)
{
    std::size_t last = 0;
    for (const StmtPtr& s : stmts)
    {
        CHECK(s->start <= s->end);
        CHECK(s->end <= size);
        CHECK(s->start >= last);
        last = s->start;
        checkSpans(s->body, size);
        checkSpans(s->orelse, size);
    }
}

/// Code lines (not blank, not comments) that no top-level statement covers.
std::vector<std::string> uncovered(const Module& m)
{
    std::vector<bool> covered(m.source.size() + 1, false);
    for (const StmtPtr& s : m.body)
        for (std::size_t i = s->start; i < s->end && i < covered.size(); ++i)
            covered[i] = true;
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start < m.source.size())
    {
        std::size_t nl = m.source.find('\n', start);
        if (nl == std::string::npos)
            nl = m.source.size();
        const std::string line = m.source.substr(start, nl - start);
        // A lone line continuation is no code.
        const std::size_t first = line.find_first_not_of(" \t\\");
        if (first != std::string::npos && line[first] != '#' && !covered[start + first])
            out.push_back(line);
        start = nl + 1;
    }
    return out;
}

} // namespace

TEST_CASE("statements, comments and raw code")
{
    const Module m = parsePython("import hub\n# says hello\nx = 1  # one\nif x:\n    print(x)\nelif y:\n    pass\nelse:\n    class A:\n        pass\n");
    REQUIRE(m.body.size() == 3);
    CHECK(m.body[0]->kind == StmtKind::Import);
    CHECK(m.body[1]->kind == StmtKind::Assign);
    CHECK(m.body[1]->comments == std::vector<std::string>{"says hello"});
    CHECK(m.body[1]->trailing == "one");
    const Stmt& i = *m.body[2];
    REQUIRE(i.kind == StmtKind::If);
    REQUIRE(i.orelse.size() == 1);
    CHECK(i.orelse[0]->elif);
    REQUIRE(i.orelse[0]->orelse.size() == 1);
    CHECK(i.orelse[0]->orelse[0]->kind == StmtKind::Raw);
    CHECK(stmtText(m.source, *i.orelse[0]->orelse[0]) == "class A:\n    pass");
}

TEST_CASE("expressions keep Python's precedence and their text")
{
    const ExprPtr e = parseExpression("not a + b * -c ** 2 < 3 and d or (e if f else g)");
    REQUIRE(e);
    CHECK(dump(e.get(), "") == dump(parseExpression("((not (((a + (b * (-(c ** 2))))) < 3)) and d) or (e if f else g)").get(), ""));
    const ExprPtr call = parseExpression("f(1, 'x\\n', k=[1, 2], *rest)");
    REQUIRE(call);
    CHECK(call->kind == ExprKind::Opaque);
    // Adjacent literals stay as written (the web app's parser does the same).
    CHECK(parseExpression("'a' \"b\"")->kind == ExprKind::Opaque);
    const ExprPtr s = parseExpression("r'\\n'");
    REQUIRE(s);
    CHECK(s->kind == ExprKind::Str);
    CHECK(s->text == "\\n");
    CHECK(parseExpression("'\\x41\\u00e9'")->text == "A\xc3\xa9");
    CHECK(parseExpression("0x1F")->number == 31);
    CHECK(parseExpression("1_000.5")->number == 1000.5);
    CHECK(parseExpression("lambda x: x")->kind == ExprKind::Opaque);
    CHECK(parseExpression("[x for x in y]")->kind == ExprKind::Opaque);
    CHECK_FALSE(parseExpression("x = 1"));
}

TEST_CASE("the golden sources parse without losing code")
{
    for (const std::string& src : sources())
    {
        const Module m = parsePython(src);
        INFO(src.substr(0, 300));
        checkSpans(m.body, m.source.size());
        CHECK(uncovered(m).empty());
    }
}

TEST_CASE("damaged Python never makes the parser fail or lose code")
{
    std::mt19937 random(20261222);
    const std::vector<std::string> all = sources();
    const std::string noise = "()[]{}:'\"\\\n\t #=,.+-*/@é";
    int runs = 0;
    for (std::size_t k = 0; k < all.size(); k += 3)
    {
        std::string src = all[k];
        if (src.empty())
            continue;
        for (int edit = 0; edit < 6; ++edit)
        {
            const std::size_t at = std::uniform_int_distribution<std::size_t>(0, src.size() - 1)(random);
            switch (random() % 3)
            {
            case 0: src.erase(at, 1 + random() % 4); break;
            case 1: src.insert(at, 1, noise[random() % noise.size()]); break;
            default: src[at] = noise[random() % noise.size()]; break;
            }
            if (src.empty())
                break;
        }
        const Module m = parsePython(src);
        ++runs;
        INFO(src);
        checkSpans(m.body, m.source.size());
        CHECK(uncovered(m).empty());
    }
    CHECK(runs > 100);
}
