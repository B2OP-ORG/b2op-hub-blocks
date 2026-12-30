// Blocks that change their inputs with their extra state, compared with what Blockly makes of
// the same states (tests/data/golden/blockShapes.json from npm run export-desktop).

#include "BlocksTestSupport.h"
#include "blocks/JsValue.h"
#include "blocks/Serialize.h"

#include "base/Files.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

const char* typeName(InputType type)
{
    switch (type)
    {
    case InputType::Value:
        return "value";
    case InputType::Statement:
        return "statement";
    case InputType::Dummy:
        return "dummy";
    case InputType::EndRow:
        return "end_row";
    }
    return "";
}

Json describe(const Block& block)
{
    Json inputs = Json::array();
    for (const auto& input : block.inputs())
    {
        Json row = Json::object();
        row["type"] = typeName(input->type());
        if (!input->name().empty())
            row["name"] = input->name();
        if (input->align() != Align::Left)
            row["align"] = input->align() == Align::Right ? "right" : "centre";
        if (input->connection())
            row["check"] = input->connection()->check() ? Json(*input->connection()->check()) : Json();
        Json items = Json::array();
        for (const auto& field : input->fields())
        {
            if (!field->name().empty())
                items.push_back(Json{{"field", field->name()}});
            else if (field->kind() == FieldKind::Image)
            {
                const bool button = field->value() == "plus" || field->value() == "minus";
                items.push_back(Json{{"image", Json{{"width", jsonNumber(field->width())}, {"height", jsonNumber(field->height())},
                                                    {"alt", button ? "" : field->value()}, {"src", button ? field->value() : ""}}}});
            }
            else
                items.push_back(field->value());
        }
        row["items"] = items;
        inputs.push_back(row);
    }
    return inputs;
}

} // namespace

TEST_CASE("shapes: blocks with extra state look as in Blockly")
{
    const Json golden = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "blockShapes.json").value();
    REQUIRE(golden.size() > 30);
    for (const Json& entry : golden)
    {
        const std::string type = entry["type"];
        CAPTURE(type);
        CAPTURE(entry["extraState"].dump());
        Workspace workspace(test::library());
        workspace.variables().add({"x", "vx", ""});
        workspace.variables().add({"y", "vy", ""});
        Block& block = loadBlockState(workspace, Json{{"type", type}, {"id", "b"}, {"extraState", entry["extraState"]}}, nullptr, false);
        // A parameter without argId gets a random one, there and here.
        std::string mine = describe(block).dump();
        std::string theirs = entry["inputs"].dump();
        const Json savedMine = saveBlockState(block, false).value("extraState", Json());
        Json savedTheirs = entry["saved"];
        if (type.starts_with("procedures_def") && savedTheirs.is_object() && savedTheirs.contains("params"))
            for (std::size_t i = 0; i < savedTheirs["params"].size(); ++i)
            {
                const std::string generated = savedTheirs["params"][i].value("argId", "");
                const std::string own = savedMine["params"][i].value("argId", "");
                if (generated == own)
                    continue;
                const auto replace = [](std::string& text, const std::string& from, const std::string& to) {
                    for (std::size_t at; !from.empty() && (at = text.find(from)) != std::string::npos;)
                        text.replace(at, from.size(), to);
                };
                const std::string placeholder = "arg" + std::to_string(i);
                replace(mine, own, placeholder);
                replace(theirs, generated, placeholder);
                savedTheirs["params"][i]["argId"] = own;
            }
        CHECK(mine == theirs);
        const Json output = block.output() ? Json{{"check", block.output()->check() ? Json(*block.output()->check()) : Json()}} : Json();
        CHECK(output == entry["output"]);
        CHECK(savedMine == savedTheirs);
    }
}
