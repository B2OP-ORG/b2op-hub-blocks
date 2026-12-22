// Blockly's own Python generators (blockly/generators/python/*.ts, Blockly 12), ported for
// the built-in blocks: logic, loops, math, text, lists, variables, functions. Blockly writes
// with STATEMENT_PREFIX, STATEMENT_SUFFIX and INFINITE_LOOP_TRAP unset and one-based indices
// (the workspace option the web app keeps at its default), so only those paths are here.

#include "CodegenCore.h"

#include "blocks/JsValue.h"
#include "blocks/PyText.h"

#include <cmath>

namespace b2op::blocks::codegen
{

namespace
{

using Table = std::unordered_map<std::string, BlockFunction>;

Code value(std::string text, double o)
{
    return Code::value(std::move(text), o);
}

Code statement(std::string text)
{
    return Code::statement(std::move(text));
}

std::string orDefault(std::string text, std::string_view fallback)
{
    return text.empty() ? std::string(fallback) : text;
}

/// getAdjustedInt()'s result: a number already adjusted, or code.
struct AdjustedInt
{
    bool isNumber = false;
    double number = 0;
    std::string code;

    std::string text() const { return isNumber ? jsNum(number) : code; }
};

AdjustedInt adjustedInt(Generator& gen, const Block& block, std::string_view at, double delta = 0, bool negate = false)
{
    // oneBasedIndex
    delta -= 1;
    const double atOrder = delta != 0 ? order::additive : order::none;
    const std::string code = orDefault(gen.valueToCode(block, at, atOrder), "1");
    AdjustedInt out;
    if (py::isNumber(code))
    {
        out.isNumber = true;
        out.number = py::parseInt(code).value_or(NAN) + delta;
        if (negate)
            out.number = -out.number;
        return out;
    }
    if (delta > 0)
        out.code = "int(" + code + " + " + jsNum(delta) + ")";
    else if (delta < 0)
        out.code = "int(" + code + " - " + jsNum(-delta) + ")";
    else
        out.code = "int(" + code + ")";
    if (negate)
        out.code = "-" + out.code;
    return out;
}

bool isZero(const AdjustedInt& a)
{
    return a.isNumber && a.number == 0;
}

// ── Logic ────────────────────────────────────────────────────────────────────────────────────

void logic(Table& t)
{
    t["controls_if"] = [](const Block& b, Generator& gen) {
        int n = 0;
        std::string code;
        do
        {
            const std::string cond = orDefault(gen.valueToCode(b, "IF" + std::to_string(n), order::none), "False");
            const std::string branch = orDefault(gen.statementToCode(b, "DO" + std::to_string(n)), gen.pass);
            code += (n == 0 ? "if " : "elif ") + cond + ":\n" + branch;
            ++n;
        } while (b.input("IF" + std::to_string(n)));
        if (b.input("ELSE"))
            code += "else:\n" + orDefault(gen.statementToCode(b, "ELSE"), gen.pass);
        return statement(code);
    };
    t["controls_ifelse"] = t["controls_if"];
    t["logic_compare"] = [](const Block& b, Generator& gen) {
        static const std::map<std::string, std::string, std::less<>> ops = {{"EQ", "=="}, {"NEQ", "!="}, {"LT", "<"}, {"LTE", "<="}, {"GT", ">"}, {"GTE", ">="}};
        const auto it = ops.find(fieldText(b, "OP"));
        const std::string op = it == ops.end() ? "undefined" : it->second;
        const std::string a = orDefault(gen.valueToCode(b, "A", order::relational), "0");
        const std::string c = orDefault(gen.valueToCode(b, "B", order::relational), "0");
        return value(a + " " + op + " " + c, order::relational);
    };
    t["logic_operation"] = [](const Block& b, Generator& gen) {
        const bool isAnd = fieldText(b, "OP") == "AND";
        const std::string op = isAnd ? "and" : "or";
        const double o = isAnd ? order::logicalAnd : order::logicalOr;
        std::string a = gen.valueToCode(b, "A", o);
        std::string c = gen.valueToCode(b, "B", o);
        if (a.empty() && c.empty())
            a = c = "False";
        else
        {
            const std::string def = isAnd ? "True" : "False";
            if (a.empty())
                a = def;
            if (c.empty())
                c = def;
        }
        return value(a + " " + op + " " + c, o);
    };
    t["logic_negate"] = [](const Block& b, Generator& gen) {
        return value("not " + orDefault(gen.valueToCode(b, "BOOL", order::logicalNot), "True"), order::logicalNot);
    };
    t["logic_boolean"] = [](const Block& b, Generator&) { return value(fieldText(b, "BOOL") == "TRUE" ? "True" : "False", order::atomic); };
    t["logic_null"] = [](const Block&, Generator&) { return value("None", order::atomic); };
    t["logic_ternary"] = [](const Block& b, Generator& gen) {
        const std::string cond = orDefault(gen.valueToCode(b, "IF", order::conditional), "False");
        const std::string then = orDefault(gen.valueToCode(b, "THEN", order::conditional), "None");
        const std::string other = orDefault(gen.valueToCode(b, "ELSE", order::conditional), "None");
        return value(then + " if " + cond + " else " + other, order::conditional);
    };
}

// ── Loops ────────────────────────────────────────────────────────────────────────────────────

std::string upRange(Generator& gen)
{
    return gen.provideFunction("upRange", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                              "(start, stop, step):\n  while start <= stop:\n    yield start\n    start += abs(step)\n");
}

std::string downRange(Generator& gen)
{
    return gen.provideFunction("downRange", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                                "(start, stop, step):\n  while start >= stop:\n    yield start\n    start -= abs(step)\n");
}

void loops(Table& t)
{
    t["controls_repeat_ext"] = [](const Block& b, Generator& gen) {
        std::string repeats;
        if (b.field("TIMES"))
            repeats = jsNum(py::parseInt(fieldText(b, "TIMES")).value_or(NAN));
        else
            repeats = orDefault(gen.valueToCode(b, "TIMES", order::none), "0");
        if (py::isNumber(repeats))
            repeats = jsNum(py::parseInt(repeats).value_or(NAN));
        else
            repeats = "int(" + repeats + ")";
        std::string branch = orDefault(gen.addLoopTrap(gen.statementToCode(b, "DO"), b), gen.pass);
        const std::string loopVar = gen.names().getDistinctName("count", Names::Type::Variable);
        return statement("for " + loopVar + " in range(" + repeats + "):\n" + branch);
    };
    t["controls_repeat"] = t["controls_repeat_ext"];
    t["controls_whileUntil"] = [](const Block& b, Generator& gen) {
        const bool until = fieldText(b, "MODE") == "UNTIL";
        std::string arg = orDefault(gen.valueToCode(b, "BOOL", until ? order::logicalNot : order::none), "False");
        const std::string branch = orDefault(gen.addLoopTrap(gen.statementToCode(b, "DO"), b), gen.pass);
        if (until)
            arg = "not " + arg;
        return statement("while " + arg + ":\n" + branch);
    };
    t["controls_for"] = [](const Block& b, Generator& gen) {
        const std::string var = gen.getVariableName(fieldText(b, "VAR"));
        const std::string a0 = orDefault(gen.valueToCode(b, "FROM", order::none), "0");
        const std::string a1 = orDefault(gen.valueToCode(b, "TO", order::none), "0");
        const std::string inc = orDefault(gen.valueToCode(b, "BY", order::none), "1");
        const std::string branch = orDefault(gen.addLoopTrap(gen.statementToCode(b, "DO"), b), gen.pass);
        std::string code;
        std::string range;
        if (py::isNumber(a0) && py::isNumber(a1) && py::isNumber(inc))
        {
            double start = jsStringToNumber(py::trim(a0)).value_or(NAN);
            double end = jsStringToNumber(py::trim(a1)).value_or(NAN);
            const double step = std::abs(jsStringToNumber(py::trim(inc)).value_or(NAN));
            if (std::fmod(start, 1) == 0 && std::fmod(end, 1) == 0 && std::fmod(step, 1) == 0)
            {
                if (start <= end)
                {
                    end += 1;
                    if (start == 0 && step == 1)
                        range = jsNum(end);
                    else
                        range = jsNum(start) + ", " + jsNum(end);
                    if (step != 1)
                        range += ", " + jsNum(step);
                }
                else
                {
                    end -= 1;
                    range = jsNum(start) + ", " + jsNum(end) + ", -" + jsNum(step);
                }
                range = "range(" + range + ")";
            }
            else
            {
                range = start < end ? upRange(gen) : downRange(gen);
                range += "(" + jsNum(start) + ", " + jsNum(end) + ", " + jsNum(step) + ")";
            }
        }
        else
        {
            // Values that aren't plain names go into variables first.
            struct Arg
            {
                bool isNumber = false;
                double number = 0;
                std::string text;
            };
            const auto scrubArg = [&](const std::string& arg, std::string_view suffix) {
                Arg out;
                if (py::isNumber(arg))
                {
                    // String(Number(arg)): a string again.
                    out.text = jsNum(jsStringToNumber(py::trim(arg)).value_or(NAN));
                }
                else if (!py::isWordText(arg))
                {
                    const std::string name = gen.names().getDistinctName(var + std::string(suffix), Names::Type::Variable);
                    code += name + " = " + arg + "\n";
                    out.text = name;
                }
                else
                    out.text = arg;
                return out;
            };
            const Arg s = scrubArg(a0, "_start");
            const Arg e = scrubArg(a1, "_end");
            const Arg i = scrubArg(inc, "_inc");
            // Both are strings here, so Blockly always takes the branch for unknown order.
            const std::string up = upRange(gen);
            const std::string down = downRange(gen);
            range = "(" + s.text + " <= " + e.text + ") and " + up + "(" + s.text + ", " + e.text + ", " + i.text + ") or " + down + "(" + s.text + ", " +
                    e.text + ", " + i.text + ")";
        }
        code += "for " + var + " in " + range + ":\n" + branch;
        return statement(code);
    };
    t["controls_forEach"] = [](const Block& b, Generator& gen) {
        const std::string var = gen.getVariableName(fieldText(b, "VAR"));
        const std::string list = orDefault(gen.valueToCode(b, "LIST", order::relational), "[]");
        const std::string branch = orDefault(gen.addLoopTrap(gen.statementToCode(b, "DO"), b), gen.pass);
        return statement("for " + var + " in " + list + ":\n" + branch);
    };
    t["controls_flow_statements"] = [](const Block& b, Generator&) {
        const std::string flow = fieldText(b, "FLOW");
        if (flow == "BREAK")
            return statement("break\n");
        if (flow == "CONTINUE")
            return statement("continue\n");
        throw GeneratorError("Unknown flow statement.");
    };
}

// ── Math ─────────────────────────────────────────────────────────────────────────────────────

void importMath(Generator& gen)
{
    gen.definitions().set("import_math", "import math");
}

void importNumber(Generator& gen)
{
    gen.definitions().set("from_numbers_import_Number", "from numbers import Number");
}

void importRandom(Generator& gen)
{
    gen.definitions().set("import_random", "import random");
}

Code mathSingle(const Block& b, Generator& gen)
{
    const std::string op = fieldText(b, "OP");
    if (op == "NEG")
        return value("-" + orDefault(gen.valueToCode(b, "NUM", order::unarySign), "0"), order::unarySign);
    importMath(gen);
    std::string arg;
    if (op == "SIN" || op == "COS" || op == "TAN")
        arg = orDefault(gen.valueToCode(b, "NUM", order::multiplicative), "0");
    else
        arg = orDefault(gen.valueToCode(b, "NUM", order::none), "0");
    static const std::map<std::string, std::pair<std::string, std::string>, std::less<>> calls = {
        {"ABS", {"math.fabs(", ")"}},
        {"ROOT", {"math.sqrt(", ")"}},
        {"LN", {"math.log(", ")"}},
        {"LOG10", {"math.log10(", ")"}},
        {"EXP", {"math.exp(", ")"}},
        {"POW10", {"math.pow(10,", ")"}},
        {"ROUND", {"round(", ")"}},
        {"ROUNDUP", {"math.ceil(", ")"}},
        {"ROUNDDOWN", {"math.floor(", ")"}},
        {"SIN", {"math.sin(", " / 180.0 * math.pi)"}},
        {"COS", {"math.cos(", " / 180.0 * math.pi)"}},
        {"TAN", {"math.tan(", " / 180.0 * math.pi)"}},
    };
    if (const auto it = calls.find(op); it != calls.end())
        return value(it->second.first + arg + it->second.second, order::functionCall);
    if (op == "ASIN")
        return value("math.asin(" + arg + ") / math.pi * 180", order::multiplicative);
    if (op == "ACOS")
        return value("math.acos(" + arg + ") / math.pi * 180", order::multiplicative);
    if (op == "ATAN")
        return value("math.atan(" + arg + ") / math.pi * 180", order::multiplicative);
    throw GeneratorError("Unknown math operator: " + op);
}

void math(Table& t)
{
    t["math_number"] = [](const Block& b, Generator&) {
        const Field* f = b.field("NUM");
        const double n = f ? f->number() : NAN;
        if (std::isinf(n) && n > 0)
            return value("float(\"inf\")", order::functionCall);
        if (std::isinf(n))
            return value("-float(\"inf\")", order::unarySign);
        return value(jsNum(n), n < 0 ? order::unarySign : order::atomic);
    };
    t["math_arithmetic"] = [](const Block& b, Generator& gen) {
        static const std::map<std::string, std::pair<std::string, double>, std::less<>> ops = {
            {"ADD", {" + ", order::additive}},
            {"MINUS", {" - ", order::additive}},
            {"MULTIPLY", {" * ", order::multiplicative}},
            {"DIVIDE", {" / ", order::multiplicative}},
            {"POWER", {" ** ", order::exponentiation}},
        };
        const auto it = ops.find(fieldText(b, "OP"));
        if (it == ops.end())
            throw GeneratorError("Cannot read properties of undefined (reading '0')");
        const auto& [op, o] = it->second;
        const std::string a = orDefault(gen.valueToCode(b, "A", o), "0");
        const std::string c = orDefault(gen.valueToCode(b, "B", o), "0");
        return value(a + op + c, o);
    };
    t["math_single"] = mathSingle;
    t["math_round"] = mathSingle;
    t["math_trig"] = mathSingle;
    t["math_constant"] = [](const Block& b, Generator& gen) {
        const std::string c = fieldText(b, "CONSTANT");
        if (c != "INFINITY")
            importMath(gen);
        if (c == "PI")
            return value("math.pi", order::member);
        if (c == "E")
            return value("math.e", order::member);
        if (c == "GOLDEN_RATIO")
            return value("(1 + math.sqrt(5)) / 2", order::multiplicative);
        if (c == "SQRT2")
            return value("math.sqrt(2)", order::member);
        if (c == "SQRT1_2")
            return value("math.sqrt(1.0 / 2)", order::member);
        if (c == "INFINITY")
            return value("float('inf')", order::atomic);
        throw GeneratorError("Unknown constant: " + c);
    };
    t["math_number_property"] = [](const Block& b, Generator& gen) {
        struct Property
        {
            const char* suffix;
            double in;
            double out;
        };
        static const std::map<std::string, Property, std::less<>> props = {
            {"EVEN", {" % 2 == 0", order::multiplicative, order::relational}},
            {"ODD", {" % 2 == 1", order::multiplicative, order::relational}},
            {"WHOLE", {" % 1 == 0", order::multiplicative, order::relational}},
            {"POSITIVE", {" > 0", order::relational, order::relational}},
            {"NEGATIVE", {" < 0", order::relational, order::relational}},
            {"DIVISIBLE_BY", {nullptr, order::multiplicative, order::relational}},
            {"PRIME", {nullptr, order::none, order::functionCall}},
        };
        const std::string prop = fieldText(b, "PROPERTY");
        const auto it = props.find(prop);
        if (it == props.end())
            throw GeneratorError("Unknown property: " + prop);
        const Property& p = it->second;
        const std::string number = orDefault(gen.valueToCode(b, "NUMBER_TO_CHECK", p.in), "0");
        std::string code;
        if (prop == "PRIME")
        {
            importMath(gen);
            importNumber(gen);
            const std::string fn = gen.provideFunction("math_isPrime", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                                                          "(n):\n"
                                                                          "  # https://en.wikipedia.org/wiki/Primality_test#Naive_methods\n"
                                                                          "  # If n is not a number but a string, try parsing it.\n"
                                                                          "  if not isinstance(n, Number):\n"
                                                                          "    try:\n"
                                                                          "      n = float(n)\n"
                                                                          "    except:\n"
                                                                          "      return False\n"
                                                                          "  if n == 2 or n == 3:\n"
                                                                          "    return True\n"
                                                                          "  # False if n is negative, is 1, or not whole, or if n is divisible by 2 or 3.\n"
                                                                          "  if n <= 1 or n % 1 != 0 or n % 2 == 0 or n % 3 == 0:\n"
                                                                          "    return False\n"
                                                                          "  # Check all the numbers of form 6k +/- 1, up to sqrt(n).\n"
                                                                          "  for x in range(6, int(math.sqrt(n)) + 2, 6):\n"
                                                                          "    if n % (x - 1) == 0 or n % (x + 1) == 0:\n"
                                                                          "      return False\n"
                                                                          "  return True\n");
            code = fn + "(" + number + ")";
        }
        else if (prop == "DIVISIBLE_BY")
        {
            const std::string divisor = orDefault(gen.valueToCode(b, "DIVISOR", order::multiplicative), "0");
            if (divisor == "0")
                return value("False", order::atomic);
            code = number + " % " + divisor + " == 0";
        }
        else
            code = number + p.suffix;
        return value(code, p.out);
    };
    t["math_change"] = [](const Block& b, Generator& gen) {
        importNumber(gen);
        const std::string delta = orDefault(gen.valueToCode(b, "DELTA", order::additive), "0");
        const std::string var = gen.getVariableName(fieldText(b, "VAR"));
        return statement(var + " = (" + var + " if isinstance(" + var + ", Number) else 0) + " + delta + "\n");
    };
    t["math_on_list"] = [](const Block& b, Generator& gen) {
        const std::string fn = fieldText(b, "OP");
        const std::string list = orDefault(gen.valueToCode(b, "LIST", order::none), "[]");
        const std::string ph(Generator::functionNamePlaceholder);
        std::string code;
        if (fn == "SUM")
            code = "sum(" + list + ")";
        else if (fn == "MIN")
            code = "min(" + list + ")";
        else if (fn == "MAX")
            code = "max(" + list + ")";
        else if (fn == "AVERAGE")
        {
            importNumber(gen);
            code = gen.provideFunction("math_mean", "\ndef " + ph +
                                                        "(myList):\n"
                                                        "  localList = [e for e in myList if isinstance(e, Number)]\n"
                                                        "  if not localList: return\n"
                                                        "  return float(sum(localList)) / len(localList)\n") +
                   "(" + list + ")";
        }
        else if (fn == "MEDIAN")
        {
            importNumber(gen);
            code = gen.provideFunction("math_median", "\ndef " + ph +
                                                          "(myList):\n"
                                                          "  localList = sorted([e for e in myList if isinstance(e, Number)])\n"
                                                          "  if not localList: return\n"
                                                          "  if len(localList) % 2 == 0:\n"
                                                          "    return (localList[len(localList) // 2 - 1] + localList[len(localList) // 2]) / 2.0\n"
                                                          "  else:\n"
                                                          "    return localList[(len(localList) - 1) // 2]\n") +
                   "(" + list + ")";
        }
        else if (fn == "MODE")
        {
            code = gen.provideFunction("math_modes", "\ndef " + ph +
                                                         "(some_list):\n"
                                                         "  modes = []\n"
                                                         "  # Using a lists of [item, count] to keep count rather than dict\n"
                                                         "  # to avoid \"unhashable\" errors when the counted item is itself a list or dict.\n"
                                                         "  counts = []\n"
                                                         "  maxCount = 1\n"
                                                         "  for item in some_list:\n"
                                                         "    found = False\n"
                                                         "    for count in counts:\n"
                                                         "      if count[0] == item:\n"
                                                         "        count[1] += 1\n"
                                                         "        maxCount = max(maxCount, count[1])\n"
                                                         "        found = True\n"
                                                         "    if not found:\n"
                                                         "      counts.append([item, 1])\n"
                                                         "  for counted_item, item_count in counts:\n"
                                                         "    if item_count == maxCount:\n"
                                                         "      modes.append(counted_item)\n"
                                                         "  return modes\n") +
                   "(" + list + ")";
        }
        else if (fn == "STD_DEV")
        {
            importMath(gen);
            code = gen.provideFunction("math_standard_deviation", "\ndef " + ph +
                                                                      "(numbers):\n"
                                                                      "  n = len(numbers)\n"
                                                                      "  if n == 0: return\n"
                                                                      "  mean = float(sum(numbers)) / n\n"
                                                                      "  variance = sum((x - mean) ** 2 for x in numbers) / n\n"
                                                                      "  return math.sqrt(variance)\n") +
                   "(" + list + ")";
        }
        else if (fn == "RANDOM")
        {
            importRandom(gen);
            code = "random.choice(" + list + ")";
        }
        else
            throw GeneratorError("Unknown operator: " + fn);
        return value(code, order::functionCall);
    };
    t["math_modulo"] = [](const Block& b, Generator& gen) {
        const std::string a = orDefault(gen.valueToCode(b, "DIVIDEND", order::multiplicative), "0");
        const std::string c = orDefault(gen.valueToCode(b, "DIVISOR", order::multiplicative), "0");
        return value(a + " % " + c, order::multiplicative);
    };
    t["math_constrain"] = [](const Block& b, Generator& gen) {
        const std::string v = orDefault(gen.valueToCode(b, "VALUE", order::none), "0");
        const std::string lo = orDefault(gen.valueToCode(b, "LOW", order::none), "0");
        const std::string hi = orDefault(gen.valueToCode(b, "HIGH", order::none), "float('inf')");
        return value("min(max(" + v + ", " + lo + "), " + hi + ")", order::functionCall);
    };
    t["math_random_int"] = [](const Block& b, Generator& gen) {
        importRandom(gen);
        const std::string a = orDefault(gen.valueToCode(b, "FROM", order::none), "0");
        const std::string c = orDefault(gen.valueToCode(b, "TO", order::none), "0");
        return value("random.randint(" + a + ", " + c + ")", order::functionCall);
    };
    t["math_random_float"] = [](const Block&, Generator& gen) {
        importRandom(gen);
        return value("random.random()", order::functionCall);
    };
    t["math_atan2"] = [](const Block& b, Generator& gen) {
        importMath(gen);
        const std::string x = orDefault(gen.valueToCode(b, "X", order::none), "0");
        const std::string y = orDefault(gen.valueToCode(b, "Y", order::none), "0");
        return value("math.atan2(" + y + ", " + x + ") / math.pi * 180", order::multiplicative);
    };
}

// ── Text ─────────────────────────────────────────────────────────────────────────────────────

/// /^\s*'([^']|\\')*'\s*$/
bool isQuoted(std::string_view v)
{
    const std::string_view t = py::trim(v);
    if (t.size() < 2 || t.front() != '\'' || t.back() != '\'')
        return false;
    // Between the quotes: no quote, except where a backslash comes before it.
    const std::string_view inner = t.substr(1, t.size() - 2);
    for (std::size_t i = 0; i < inner.size(); ++i)
        if (inner[i] == '\'' && (i == 0 || inner[i - 1] != '\\'))
            return false;
    return true;
}

std::pair<std::string, double> forceString(const std::string& v)
{
    if (isQuoted(v))
        return {v, order::atomic};
    return {"str(" + v + ")", order::functionCall};
}

int itemCount(const Block& b)
{
    return b.state().value("itemCount", 0);
}

void text(Table& t)
{
    t["text"] = [](const Block& b, Generator&) { return value(py::quote(fieldText(b, "TEXT")), order::atomic); };
    t["text_join"] = [](const Block& b, Generator& gen) {
        const int count = itemCount(b);
        if (count == 0)
            return value("''", order::atomic);
        if (count == 1)
        {
            const auto [code, o] = forceString(orDefault(gen.valueToCode(b, "ADD0", order::none), "''"));
            return value(code, o);
        }
        if (count == 2)
        {
            const std::string a = orDefault(gen.valueToCode(b, "ADD0", order::none), "''");
            const std::string c = orDefault(gen.valueToCode(b, "ADD1", order::none), "''");
            return value(forceString(a).first + " + " + forceString(c).first, order::additive);
        }
        std::vector<std::string> elements;
        for (int i = 0; i < count; ++i)
            elements.push_back(orDefault(gen.valueToCode(b, "ADD" + std::to_string(i), order::none), "''"));
        const std::string tmp = gen.names().getDistinctName("x", Names::Type::Variable);
        return value("''.join([str(" + tmp + ") for " + tmp + " in [" + joinLines(elements, ", ") + "]])", order::functionCall);
    };
    t["text_append"] = [](const Block& b, Generator& gen) {
        const std::string var = gen.getVariableName(fieldText(b, "VAR"));
        const std::string v = orDefault(gen.valueToCode(b, "TEXT", order::none), "''");
        return statement(var + " = str(" + var + ") + " + forceString(v).first + "\n");
    };
    t["text_length"] = [](const Block& b, Generator& gen) {
        return value("len(" + orDefault(gen.valueToCode(b, "VALUE", order::none), "''") + ")", order::functionCall);
    };
    t["text_isEmpty"] = [](const Block& b, Generator& gen) {
        return value("not len(" + orDefault(gen.valueToCode(b, "VALUE", order::none), "''") + ")", order::logicalNot);
    };
    t["text_indexOf"] = [](const Block& b, Generator& gen) {
        const std::string op = fieldText(b, "END") == "FIRST" ? "find" : "rfind";
        const std::string sub = orDefault(gen.valueToCode(b, "FIND", order::none), "''");
        const std::string text = orDefault(gen.valueToCode(b, "VALUE", order::member), "''");
        return value(text + "." + op + "(" + sub + ") + 1", order::additive);
    };
    t["text_charAt"] = [](const Block& b, Generator& gen) {
        std::string where = fieldText(b, "WHERE");
        if (where.empty())
            where = "FROM_START";
        const std::string text = orDefault(gen.valueToCode(b, "VALUE", where == "RANDOM" ? order::none : order::member), "''");
        if (where == "FIRST")
            return value(text + "[0]", order::member);
        if (where == "LAST")
            return value(text + "[-1]", order::member);
        if (where == "FROM_START")
            return value(text + "[" + adjustedInt(gen, b, "AT").text() + "]", order::member);
        if (where == "FROM_END")
            return value(text + "[" + adjustedInt(gen, b, "AT", 1, true).text() + "]", order::member);
        if (where == "RANDOM")
        {
            importRandom(gen);
            const std::string fn = gen.provideFunction("text_random_letter", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                                                                "(text):\n  x = int(random.random() * len(text))\n  return text[x]\n");
            return value(fn + "(" + text + ")", order::functionCall);
        }
        throw GeneratorError("Unhandled option (text_charAt).");
    };
    t["text_getSubstring"] = [](const Block& b, Generator& gen) {
        const std::string where1 = fieldText(b, "WHERE1");
        const std::string where2 = fieldText(b, "WHERE2");
        const std::string text = orDefault(gen.valueToCode(b, "STRING", order::member), "''");
        std::string at1;
        if (where1 == "FROM_START")
        {
            const AdjustedInt a = adjustedInt(gen, b, "AT1");
            at1 = isZero(a) ? std::string() : a.text();
        }
        else if (where1 == "FROM_END")
            at1 = adjustedInt(gen, b, "AT1", 1, true).text();
        else if (where1 == "FIRST")
            at1.clear();
        else
            throw GeneratorError("Unhandled option (text_getSubstring)");
        std::string at2;
        if (where2 == "FROM_START")
            at2 = adjustedInt(gen, b, "AT2", 1).text();
        else if (where2 == "FROM_END")
        {
            const AdjustedInt a = adjustedInt(gen, b, "AT2", 0, true);
            if (!py::isNumber(a.text()))
            {
                gen.definitions().set("import_sys", "import sys");
                at2 = a.text() + " or sys.maxsize";
            }
            else
                at2 = isZero(a) ? std::string() : a.text();
        }
        else if (where2 == "LAST")
            at2.clear();
        else
            throw GeneratorError("Unhandled option (text_getSubstring)");
        return value(text + "[" + at1 + " : " + at2 + "]", order::member);
    };
    t["text_changeCase"] = [](const Block& b, Generator& gen) {
        static const std::map<std::string, std::string, std::less<>> ops = {{"UPPERCASE", ".upper()"}, {"LOWERCASE", ".lower()"}, {"TITLECASE", ".title()"}};
        const auto it = ops.find(fieldText(b, "CASE"));
        const std::string text = orDefault(gen.valueToCode(b, "TEXT", order::member), "''");
        return value(text + (it == ops.end() ? std::string("undefined") : it->second), order::functionCall);
    };
    t["text_trim"] = [](const Block& b, Generator& gen) {
        static const std::map<std::string, std::string, std::less<>> ops = {{"LEFT", ".lstrip()"}, {"RIGHT", ".rstrip()"}, {"BOTH", ".strip()"}};
        const auto it = ops.find(fieldText(b, "MODE"));
        const std::string text = orDefault(gen.valueToCode(b, "TEXT", order::member), "''");
        return value(text + (it == ops.end() ? std::string("undefined") : it->second), order::functionCall);
    };
    t["text_print"] = [](const Block& b, Generator& gen) {
        return statement("print(" + orDefault(gen.valueToCode(b, "TEXT", order::none), "''") + ")\n");
    };
    t["text_prompt_ext"] = [](const Block& b, Generator& gen) {
        const std::string fn = gen.provideFunction("text_prompt", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                                                      "(msg):\n  try:\n    return raw_input(msg)\n  except NameError:\n    return input(msg)\n");
        std::string msg;
        if (b.field("TEXT"))
            msg = py::quote(fieldText(b, "TEXT"));
        else
            msg = orDefault(gen.valueToCode(b, "TEXT", order::none), "''");
        std::string code = fn + "(" + msg + ")";
        if (fieldText(b, "TYPE") == "NUMBER")
            code = "float(" + code + ")";
        return value(code, order::functionCall);
    };
    t["text_prompt"] = t["text_prompt_ext"];
    t["text_count"] = [](const Block& b, Generator& gen) {
        const std::string text = orDefault(gen.valueToCode(b, "TEXT", order::member), "''");
        const std::string sub = orDefault(gen.valueToCode(b, "SUB", order::none), "''");
        return value(text + ".count(" + sub + ")", order::functionCall);
    };
    t["text_replace"] = [](const Block& b, Generator& gen) {
        const std::string text = orDefault(gen.valueToCode(b, "TEXT", order::member), "''");
        const std::string from = orDefault(gen.valueToCode(b, "FROM", order::none), "''");
        const std::string to = orDefault(gen.valueToCode(b, "TO", order::none), "''");
        return value(text + ".replace(" + from + ", " + to + ")", order::member);
    };
    t["text_reverse"] = [](const Block& b, Generator& gen) {
        return value(orDefault(gen.valueToCode(b, "TEXT", order::member), "''") + "[::-1]", order::member);
    };
}

// ── Lists ────────────────────────────────────────────────────────────────────────────────────

void lists(Table& t)
{
    t["lists_create_empty"] = [](const Block&, Generator&) { return value("[]", order::atomic); };
    t["lists_create_with"] = [](const Block& b, Generator& gen) {
        std::vector<std::string> elements;
        for (int i = 0; i < itemCount(b); ++i)
            elements.push_back(orDefault(gen.valueToCode(b, "ADD" + std::to_string(i), order::none), "None"));
        return value("[" + joinLines(elements, ", ") + "]", order::atomic);
    };
    t["lists_repeat"] = [](const Block& b, Generator& gen) {
        const std::string item = orDefault(gen.valueToCode(b, "ITEM", order::none), "None");
        const std::string times = orDefault(gen.valueToCode(b, "NUM", order::multiplicative), "0");
        return value("[" + item + "] * " + times, order::multiplicative);
    };
    t["lists_length"] = [](const Block& b, Generator& gen) {
        return value("len(" + orDefault(gen.valueToCode(b, "VALUE", order::none), "[]") + ")", order::functionCall);
    };
    t["lists_isEmpty"] = [](const Block& b, Generator& gen) {
        return value("not len(" + orDefault(gen.valueToCode(b, "VALUE", order::none), "[]") + ")", order::logicalNot);
    };
    t["lists_indexOf"] = [](const Block& b, Generator& gen) {
        const std::string item = orDefault(gen.valueToCode(b, "FIND", order::none), "[]");
        const std::string list = orDefault(gen.valueToCode(b, "VALUE", order::none), "''");
        const std::string ph(Generator::functionNamePlaceholder);
        std::string fn;
        if (fieldText(b, "END") == "FIRST")
            fn = gen.provideFunction("first_index", "\ndef " + ph + "(my_list, elem):\n  try: index = my_list.index(elem) + 1\n  except: index = 0\n  return index\n");
        else
            fn = gen.provideFunction("last_index", "\ndef " + ph + "(my_list, elem):\n  try: index = len(my_list) - my_list[::-1].index(elem)\n  except: index = 0\n  return index\n");
        return value(fn + "(" + list + ", " + item + ")", order::functionCall);
    };
    t["lists_getIndex"] = [](const Block& b, Generator& gen) -> Code {
        std::string mode = fieldText(b, "MODE");
        if (mode.empty())
            mode = "GET";
        std::string where = fieldText(b, "WHERE");
        if (where.empty())
            where = "FROM_START";
        const std::string list = orDefault(gen.valueToCode(b, "VALUE", where == "RANDOM" ? order::none : order::member), "[]");
        const auto result = [&](const std::string& get, const std::string& pop) -> std::optional<Code> {
            if (mode == "GET")
                return value(list + get, order::member);
            if (mode == "GET_REMOVE")
                return value(list + pop, order::functionCall);
            if (mode == "REMOVE")
                return statement(list + pop + "\n");
            return std::nullopt;
        };
        std::optional<Code> out;
        if (where == "FIRST")
            out = result("[0]", ".pop(0)");
        else if (where == "LAST")
            out = result("[-1]", ".pop()");
        else if (where == "FROM_START")
        {
            const std::string at = adjustedInt(gen, b, "AT").text();
            out = result("[" + at + "]", ".pop(" + at + ")");
        }
        else if (where == "FROM_END")
        {
            const std::string at = adjustedInt(gen, b, "AT", 1, true).text();
            out = result("[" + at + "]", ".pop(" + at + ")");
        }
        else if (where == "RANDOM")
        {
            importRandom(gen);
            if (mode == "GET")
                out = value("random.choice(" + list + ")", order::functionCall);
            else
            {
                const std::string fn = gen.provideFunction("lists_remove_random_item", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                                                                          "(myList):\n  x = int(random.random() * len(myList))\n  return myList.pop(x)\n");
                const std::string code = fn + "(" + list + ")";
                if (mode == "GET_REMOVE")
                    out = value(code, order::functionCall);
                else if (mode == "REMOVE")
                    out = statement(code + "\n");
            }
        }
        if (!out)
            throw GeneratorError("Unhandled combination (lists_getIndex).");
        return *out;
    };
    t["lists_setIndex"] = [](const Block& b, Generator& gen) {
        std::string list = orDefault(gen.valueToCode(b, "LIST", order::member), "[]");
        std::string mode = fieldText(b, "MODE");
        if (mode.empty())
            mode = "GET";
        std::string where = fieldText(b, "WHERE");
        if (where.empty())
            where = "FROM_START";
        const std::string v = orDefault(gen.valueToCode(b, "TO", order::none), "None");
        const auto at = [&](const std::string& index) -> std::optional<std::string> {
            if (mode == "SET")
                return list + "[" + index + "] = " + v + "\n";
            if (mode == "INSERT")
                return list + ".insert(" + index + ", " + v + ")\n";
            return std::nullopt;
        };
        std::optional<std::string> out;
        if (where == "FIRST")
            out = at("0");
        else if (where == "LAST")
        {
            if (mode == "SET")
                out = list + "[-1] = " + v + "\n";
            else if (mode == "INSERT")
                out = list + ".append(" + v + ")\n";
        }
        else if (where == "FROM_START")
            out = at(adjustedInt(gen, b, "AT").text());
        else if (where == "FROM_END")
            out = at(adjustedInt(gen, b, "AT", 1, true).text());
        else if (where == "RANDOM")
        {
            importRandom(gen);
            std::string code;
            if (!py::isWordText(list))
            {
                const std::string listVar = gen.names().getDistinctName("tmp_list", Names::Type::Variable);
                code = listVar + " = " + list + "\n";
                list = listVar;
            }
            const std::string x = gen.names().getDistinctName("tmp_x", Names::Type::Variable);
            code += x + " = int(random.random() * len(" + list + "))\n";
            if (mode == "SET")
                out = code + list + "[" + x + "] = " + v + "\n";
            else if (mode == "INSERT")
                out = code + list + ".insert(" + x + ", " + v + ")\n";
        }
        if (!out)
            throw GeneratorError("Unhandled combination (lists_setIndex).");
        return statement(*out);
    };
    t["lists_getSublist"] = [](const Block& b, Generator& gen) {
        const std::string list = orDefault(gen.valueToCode(b, "LIST", order::member), "[]");
        const std::string where1 = fieldText(b, "WHERE1");
        const std::string where2 = fieldText(b, "WHERE2");
        std::string at1;
        if (where1 == "FROM_START")
        {
            const AdjustedInt a = adjustedInt(gen, b, "AT1");
            at1 = isZero(a) ? std::string() : a.text();
        }
        else if (where1 == "FROM_END")
            at1 = adjustedInt(gen, b, "AT1", 1, true).text();
        else if (where1 != "FIRST")
            throw GeneratorError("Unhandled option (lists_getSublist)");
        std::string at2;
        if (where2 == "FROM_START")
            at2 = adjustedInt(gen, b, "AT2", 1).text();
        else if (where2 == "FROM_END")
        {
            const AdjustedInt a = adjustedInt(gen, b, "AT2", 0, true);
            if (!py::isNumber(a.text()))
            {
                gen.definitions().set("import_sys", "import sys");
                at2 = a.text() + " or sys.maxsize";
            }
            else
                at2 = isZero(a) ? std::string() : a.text();
        }
        else if (where2 != "LAST")
            throw GeneratorError("Unhandled option (lists_getSublist)");
        return value(list + "[" + at1 + " : " + at2 + "]", order::member);
    };
    t["lists_sort"] = [](const Block& b, Generator& gen) {
        const std::string list = orDefault(gen.valueToCode(b, "LIST", order::none), "[]");
        const std::string type = fieldText(b, "TYPE");
        const std::string reverse = fieldText(b, "DIRECTION") == "1" ? "False" : "True";
        const std::string fn = gen.provideFunction("lists_sort", "\ndef " + std::string(Generator::functionNamePlaceholder) +
                                                                     "(my_list, type, reverse):\n"
                                                                     "  def try_float(s):\n"
                                                                     "    try:\n"
                                                                     "      return float(s)\n"
                                                                     "    except:\n"
                                                                     "      return 0\n"
                                                                     "  key_funcs = {\n"
                                                                     "    \"NUMERIC\": try_float,\n"
                                                                     "    \"TEXT\": str,\n"
                                                                     "    \"IGNORE_CASE\": lambda s: str(s).lower()\n"
                                                                     "  }\n"
                                                                     "  key_func = key_funcs[type]\n"
                                                                     "  list_cpy = list(my_list)\n"
                                                                     "  return sorted(list_cpy, key=key_func, reverse=reverse)\n");
        return value(fn + "(" + list + ", \"" + type + "\", " + reverse + ")", order::functionCall);
    };
    t["lists_split"] = [](const Block& b, Generator& gen) {
        const std::string mode = fieldText(b, "MODE");
        std::string code;
        if (mode == "SPLIT")
        {
            const std::string input = orDefault(gen.valueToCode(b, "INPUT", order::member), "''");
            const std::string delim = gen.valueToCode(b, "DELIM", order::none);
            code = input + ".split(" + delim + ")";
        }
        else if (mode == "JOIN")
        {
            const std::string input = orDefault(gen.valueToCode(b, "INPUT", order::none), "[]");
            const std::string delim = orDefault(gen.valueToCode(b, "DELIM", order::member), "''");
            code = delim + ".join(" + input + ")";
        }
        else
            throw GeneratorError("Unknown mode: " + mode);
        return value(code, order::functionCall);
    };
    t["lists_reverse"] = [](const Block& b, Generator& gen) {
        return value("list(reversed(" + orDefault(gen.valueToCode(b, "LIST", order::none), "[]") + "))", order::functionCall);
    };
}

// ── Variables and functions ──────────────────────────────────────────────────────────────────

void variablesAndProcedures(Table& t)
{
    t["variables_get"] = [](const Block& b, Generator& gen) { return value(gen.getVariableName(fieldText(b, "VAR")), order::atomic); };
    t["variables_set"] = [](const Block& b, Generator& gen) {
        const std::string arg = orDefault(gen.valueToCode(b, "VALUE", order::none), "0");
        const std::string var = gen.getVariableName(fieldText(b, "VAR"));
        return statement(var + " = " + arg + "\n");
    };
    t["variables_get_dynamic"] = t["variables_get"];
    t["variables_set_dynamic"] = t["variables_set"];

    t["procedures_defreturn"] = [](const Block& b, Generator& gen) {
        std::vector<std::string> globals;
        const std::vector<std::string> vars = blockVars(b);
        for (const Variable* v : gen.usedVariables())
            if (std::ranges::find(vars, v->name) == vars.end())
                globals.push_back(gen.getVariableName(v->name));
        const std::string globalString = globals.empty() ? std::string() : gen.indent + "global " + joinLines(globals, ", ") + "\n";
        const std::string name = gen.getProcedureName(fieldText(b, "NAME"));
        std::string branch;
        if (b.input("STACK"))
            branch = gen.statementToCode(b, "STACK");
        std::string returnValue;
        if (b.input("RETURN"))
            returnValue = gen.valueToCode(b, "RETURN", order::none);
        if (!returnValue.empty())
            returnValue = gen.indent + "return " + returnValue + "\n";
        else if (branch.empty())
            branch = gen.pass;
        std::vector<std::string> args;
        for (const std::string& v : vars)
            args.push_back(gen.getVariableName(v));
        std::string code = "def " + name + "(" + joinLines(args, ", ") + "):\n" + globalString + branch + returnValue;
        code = gen.scrub(b, code);
        gen.definitions().set("%" + name, code);
        return Code::null();
    };
    t["procedures_defnoreturn"] = t["procedures_defreturn"];
    t["procedures_callreturn"] = [](const Block& b, Generator& gen) {
        const std::string name = gen.getProcedureName(fieldText(b, "NAME"));
        std::vector<std::string> args;
        const std::size_t count = blockVars(b).size();
        for (std::size_t i = 0; i < count; ++i)
            args.push_back(orDefault(gen.valueToCode(b, "ARG" + std::to_string(i), order::none), "None"));
        return value(name + "(" + joinLines(args, ", ") + ")", order::functionCall);
    };
    t["procedures_callnoreturn"] = [](const Block& b, Generator& gen) {
        const Code call = blockFunctions().at("procedures_callreturn")(b, gen);
        return statement(call.text + "\n");
    };
    t["procedures_ifreturn"] = [](const Block& b, Generator& gen) {
        const std::string cond = orDefault(gen.valueToCode(b, "CONDITION", order::none), "False");
        std::string code = "if " + cond + ":\n";
        if (b.state().value("hasReturnValue", true))
            code += gen.indent + "return " + orDefault(gen.valueToCode(b, "VALUE", order::none), "None") + "\n";
        else
            code += gen.indent + "return\n";
        return statement(code);
    };
}

} // namespace

void registerBlockly(std::unordered_map<std::string, BlockFunction>& table)
{
    lists(table);
    logic(table);
    loops(table);
    math(table);
    variablesAndProcedures(table);
    text(table);
}

const std::unordered_map<std::string, BlockFunction>& blockFunctions()
{
    static const std::unordered_map<std::string, BlockFunction> table = [] {
        std::unordered_map<std::string, BlockFunction> t;
        registerBlockly(t);
        registerProject(t);
        return t;
    }();
    return table;
}

} // namespace b2op::blocks::codegen
