// Remote controller layouts. The golden file comes from the web app (npm run export-desktop):
// files as src/remote/layout.ts reads and writes them, the names they define, the conflicts,
// widgets made one after another, name checks and preview values. The other tests are ports of
// tests/remote.spec.ts ("remote layout").

#include "remote/Layout.h"

#include "base/Files.h"
#include "base/JsValue.h"
#include "base/Strings.h"
#include "i18n/Translations.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::remote;
using base::Json;

namespace
{

const bool translations = [] {
    i18n::setTranslations(i18n::Translations::load(std::filesystem::path(B2OP_SOURCE_DIR) / "data" / "generated" / "i18n").value());
    return true;
}();

const Json& golden()
{
    static const Json data = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "remote.json").value();
    return data;
}

Layout layoutOf(std::initializer_list<std::string_view> kinds)
{
    Layout l = emptyLayout();
    for (std::string_view k : kinds)
        l.widgets.push_back(makeWidget(k, 0, 0, layoutSymbols(l, kDefaultFile)));
    return l;
}

} // namespace

TEST_CASE("layouts read and write as in the web app")
{
    REQUIRE(golden()["cases"].size() > 40);
    for (const Json& c : golden()["cases"])
    {
        CAPTURE(c["name"].get<std::string>());
        const std::string content = c["content"].get<std::string>();
        base::Result<Layout> parsed = parseLayout(content);
        if (c["layout"].is_null())
        {
            CHECK_FALSE(parsed.has_value());
            continue;
        }
        REQUIRE(parsed.has_value());
        // Widgets without a uid get a new one: "<new>" in the golden file.
        if (!base::trim(content).empty())
        {
            const Json raw = Json::parse(content)["widgets"];
            std::size_t i = 0;
            for (const Json& w : raw)
            {
                if (!w.is_object() || !w.contains("kind") || !w["kind"].is_string() || !isKnownKind(w["kind"].get<std::string>()) || !w.contains("name") ||
                    !w["name"].is_string())
                    continue;
                if (!(w.contains("uid") && w["uid"].is_string() && !w["uid"].get<std::string>().empty()))
                    parsed->widgets[i].json["uid"] = "<new>";
                ++i;
            }
        }
        CHECK(serializeLayout(*parsed) == c["layout"].get<std::string>());
        Json symbols = Json::array();
        for (const Symbol& s : layoutSymbols(*parsed, kDefaultFile))
            symbols.push_back(Json::array({s.role, s.name, s.id, static_cast<int>(s.type), s.kind}));
        CHECK(base::jsonStringify(symbols) == base::jsonStringify(c["symbols"]));
        const Conflicts conflicts = symbolConflicts(layoutSymbols(*parsed, kDefaultFile));
        CHECK(Json(conflicts.names) == c["conflicts"]["names"]);
        CHECK(Json(conflicts.ids) == c["conflicts"]["ids"]);
    }
}

TEST_CASE("widgets get free names and ids as in the web app")
{
    for (const Json& m : golden()["made"])
    {
        CAPTURE(m["name"].get<std::string>());
        Layout l = emptyLayout();
        int i = 0;
        for (const Json& kind : m["kinds"])
        {
            Widget w = makeWidget(kind.get<std::string>(), 8 * i + 3, 5 * i - 4, layoutSymbols(l, kDefaultFile));
            w.json["uid"] = "u" + std::to_string(i);
            l.widgets.push_back(std::move(w));
            ++i;
        }
        CHECK(serializeLayout(l) == m["layout"].get<std::string>());
    }
}

TEST_CASE("names, preview values and the files a layout is for, as in the web app")
{
    for (const Json& n : golden()["names"])
    {
        CAPTURE(n["name"].get<std::string>());
        CAPTURE(n["kind"].get<std::string>());
        const std::string problem = nameProblem(n["name"].get<std::string>(), n["kind"].get<std::string>());
        CHECK(problem == (n["problem"].is_null() ? std::string() : n["problem"].get<std::string>()));
    }
    for (const Json& p : golden()["previews"])
    {
        const std::optional<Json> value = previewIndicatorValue(Widget{p["widget"]});
        CHECK(base::jsonStringify(value.value_or(Json())) == base::jsonStringify(p["value"]));
    }
    for (const Json& a : golden()["applies"])
    {
        Layout l;
        if (a["files"].is_array())
            l.files = a["files"].get<std::vector<std::string>>();
        CHECK(layoutAppliesTo(l, a["entry"].is_null() ? std::nullopt : std::optional(a["entry"].get<std::string>())) == a["applies"].get<bool>());
    }
}

TEST_CASE("remote layout (tests/remote.spec.ts)")
{
    SUBCASE("round-trips through JSON and fills defaults")
    {
        const Layout l = layoutOf({"slider", "joystick", "gauge"});
        const std::string text = serializeLayout(l);
        // Deep equality as in the web test: reading puts the defaults' keys first.
        CHECK(nlohmann::json::parse(serializeLayout(*parseLayout(text))) == nlohmann::json::parse(text));
        const Layout partial = *parseLayout(R"({"format":"b2op-remote","version":1,"widgets":[{"kind":"slider","name":"s","id":3,"x":0,"y":0}]})");
        CHECK(partial.widgets[0].numberOr("min", 0) == -100);
        CHECK(partial.widgets[0].w() == 240);
        CHECK(partial.widgets[0].text("valueType") == "int");
        CHECK(parseLayout("")->widgets.empty());
        CHECK(parseLayout("{").error().key == "scene.errors.badJson");
        CHECK(parseLayout(R"({"format":"x"})").error().key == "remote.errors.notLayout");
    }
    SUBCASE("gives new widgets unique names and free ids across controls and indicators")
    {
        const Layout l = layoutOf({"slider", "slider", "joystick", "display", "led"});
        const std::vector<Symbol> syms = layoutSymbols(l, kDefaultFile);
        std::vector<std::tuple<std::string, std::string, int, ValueType>> got;
        for (const Symbol& s : syms)
            got.emplace_back(s.role, s.name, s.id, s.type);
        CHECK(got == std::vector<std::tuple<std::string, std::string, int, ValueType>>{{"control", "speed", 0, ValueType::Int},
                                                                                       {"control", "speed2", 1, ValueType::Int},
                                                                                       {"control", "stick_x", 2, ValueType::Int},
                                                                                       {"control", "stick_y", 3, ValueType::Int},
                                                                                       {"indicator", "value", 4, ValueType::Float},
                                                                                       {"indicator", "lamp", 5, ValueType::Bool}});
        const Conflicts c = symbolConflicts(syms);
        CHECK(c.names.empty());
        CHECK(c.ids.empty());
    }
    SUBCASE("reports a control and an indicator sharing an id or name (one id space)")
    {
        Layout l = layoutOf({"slider", "display"});
        l.widgets[1].json["id"] = l.widgets[0].id();
        Conflicts c = symbolConflicts(layoutSymbols(l, kDefaultFile));
        CHECK(c.ids.contains(l.widgets[0].id()));
        CHECK(c.names.empty());
        l.widgets[1].json["id"] = 9;
        l.widgets[1].json["name"] = l.widgets[0].name();
        c = symbolConflicts(layoutSymbols(l, kDefaultFile));
        CHECK(c.names.contains(l.widgets[0].name()));
        CHECK(c.ids.empty());
    }
    SUBCASE("validates names")
    {
        CHECK(nameProblem("speed", "slider").empty());
        CHECK(nameProblem("", "slider").contains("empty"));
        CHECK(nameProblem("2x", "slider").contains("letters"));
        CHECK(nameProblem("get", "slider").contains("remote function"));
        CHECK(nameProblem("while", "slider").contains("keyword"));
        CHECK(nameProblem(std::string(31, 'a'), "joystick").contains("too long"));
        CHECK_FALSE(isAttrName("items"));
    }
    SUBCASE("files not given or empty: every hub")
    {
        Layout l;
        CHECK(layoutAppliesTo(l, std::nullopt));
        l.files = {"a.py"};
        CHECK(layoutAppliesTo(l, "a.py"));
        CHECK_FALSE(layoutAppliesTo(l, "b.py"));
        CHECK_FALSE(layoutAppliesTo(l, std::nullopt));
    }
}
