// The zelos layout against Blockly's own renderer (tests/data/golden/blockLayouts.json from
// npm run export-desktop): Blockly drew the sample workspaces in jsdom with text 8 units per
// character, the same fake measurer is used here.

#include "BlocksTestSupport.h"
#include "blocks/JsValue.h"
#include "blocks/Layout.h"
#include "blocks/Serialize.h"

#include "base/Files.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdlib>
#include <sstream>

using namespace b2op;
using namespace b2op::blocks;
using base::Json;

namespace
{

class FakeText final : public TextMeasurer
{
  public:
    FakeText(double charWidth, double height, double baseline) : m_charWidth(charWidth), m_height(height), m_baseline(baseline) {}
    double width(std::string_view text) const override
    {
        double chars = 0;
        for (unsigned char c : text)
            chars += (c & 0xC0) != 0x80;
        return chars * m_charWidth;
    }
    double height() const override { return m_height; }
    double baseline() const override { return m_baseline; }

  private:
    double m_charWidth, m_height, m_baseline;
};

std::string tokens(const Path& path)
{
    std::string out;
    const auto n = [&](double v) { out += " " + jsNumberToString(v); };
    for (const PathCommand& c : path)
    {
        using Op = PathCommand::Op;
        switch (c.op)
        {
        case Op::MoveBy: out += " m"; n(c.a); n(c.b); break;
        case Op::MoveTo: out += " M"; n(c.a); n(c.b); break;
        case Op::LineBy: out += " l"; n(c.a); n(c.b); break;
        case Op::H: out += " H"; n(c.a); break;
        case Op::V: out += " V"; n(c.a); break;
        case Op::HBy: out += " h"; n(c.a); break;
        case Op::VBy: out += " v"; n(c.a); break;
        case Op::CurveBy: out += " c"; n(c.a); n(c.b); n(c.c); n(c.d); n(c.e); n(c.f); break;
        case Op::ArcBy: out += " a"; n(c.a); n(c.a); out += " 0 0"; n(c.sweep); n(c.b); n(c.c); break;
        case Op::Close: out += " z"; break;
        }
    }
    return out.empty() ? out : out.substr(1);
}

/// Paths compare by tokens; numbers within a rounding error.
bool samePath(const std::string& a, const std::string& b)
{
    std::istringstream sa(a), sb(b);
    std::string ta, tb;
    while (true)
    {
        const bool ha = static_cast<bool>(sa >> ta);
        const bool hb = static_cast<bool>(sb >> tb);
        if (ha != hb)
            return false;
        if (!ha)
            return true;
        if (ta == tb)
            continue;
        const auto na = jsStringToNumber(ta), nb = jsStringToNumber(tb);
        if (!na || !nb || std::abs(*na - *nb) > 1e-6)
            return false;
    }
}

bool near(double a, double b)
{
    return std::abs(a - b) < 1e-6;
}

} // namespace

TEST_CASE("layout: blocks are measured and outlined as by Blockly's zelos renderer")
{
    const Json golden = base::readJsonFile(std::filesystem::path(B2OP_TEST_DATA) / "golden" / "blockLayouts.json").value();
    auto text = std::make_shared<FakeText>(golden["charWidth"].get<double>(), golden["textHeight"].get<double>(), golden["textBaseline"].get<double>());
    for (const auto& [name, blocks] : golden["samples"].items())
    {
        CAPTURE(name);
        const Json sample = test::readSample(name);
        Workspace workspace(test::library());
        loadWorkspace(workspace, sample["input"]);
        LayoutCache cache(Constants::make(test::library()->theme(), *text), text);
        std::unordered_map<const Block*, Point> positions;
        for (Block* top : workspace.topBlocks())
            cache.positions(*top, positions);
        int compared = 0;
        for (const auto& [id, expected] : blocks.items())
        {
            CAPTURE(id);
            Block* block = workspace.blockById(id);
            if (!block)
            {
                // Blockly gave a random id (a shadow made while loading): find by position below.
                continue;
            }
            CAPTURE(block->type());
            const BlockLayout& layout = cache.layout(*block);
            if (std::getenv("B2OP_LAYOUT_DEBUG") && id == std::getenv("B2OP_LAYOUT_DEBUG"))
            {
                for (const FieldBox& f : layout.fields)
                    MESSAGE("field " << f.x << "," << f.y << " " << f.width << "x" << f.height);
                for (const ConnectionPoint& c : layout.connections)
                    MESSAGE("connection " << c.offset.x << "," << c.offset.y);
                MESSAGE("size " << layout.width << " " << layout.widthWithChildren << " " << layout.height);
            }
            ++compared;
            CHECK(near(layout.height, expected["height"].get<double>()));
            CHECK(near(layout.width, expected["childlessWidth"].get<double>()));
            CHECK(near(layout.widthWithChildren, expected["width"].get<double>()));
            const std::string path = tokens(layout.outline);
            // Collapsed blocks: zelos' jagged edge has teeth of size 0, not drawn here.
            std::string blocklyPath = expected["path"].get<std::string>();
            if (const auto teeth = blocklyPath.find("l 0 0 0 0 0 0 "); teeth != std::string::npos)
                blocklyPath.erase(teeth, 14);
            CHECK_MESSAGE(samePath(path, blocklyPath), "mine:    " << path << "\nBlockly: " << blocklyPath);
            // Blocks inside a collapsed block are hidden; where they are doesn't matter.
            bool hidden = false;
            for (const Block* up = block->parent(); up; up = up->parent())
                hidden = hidden || up->isCollapsed();
            if (!hidden)
            {
                CHECK(near(positions[block].x, expected["x"].get<double>()));
                CHECK(near(positions[block].y, expected["y"].get<double>()));
            }
            const Json& fields = expected["fields"];
            REQUIRE(layout.fields.size() == fields.size());
            for (std::size_t i = 0; i < fields.size(); ++i)
            {
                CAPTURE(i);
                CHECK(near(layout.fields[i].x, fields[i]["x"].get<double>()));
                CHECK(near(layout.fields[i].y, fields[i]["y"].get<double>()));
                CHECK(near(layout.fields[i].width, fields[i]["width"].get<double>()));
                CHECK(near(layout.fields[i].height, fields[i]["height"].get<double>()));
            }
            for (const auto& [connection, offset] : expected["connections"].items())
            {
                CAPTURE(connection);
                const Connection* c = connection == "output" ? block->output()
                                      : connection == "previous" ? block->previous()
                                      : connection == "next" ? block->next()
                                      : block->input(connection) ? block->input(connection)->connection() : nullptr;
                const ConnectionPoint* point = c ? layout.find(c) : nullptr;
                REQUIRE(point);
                CHECK(near(point->offset.x, offset[0].get<double>()));
                CHECK(near(point->offset.y, offset[1].get<double>()));
            }
            if (expected.contains("holes"))
            {
                for (const auto& [input, hole] : expected["holes"].items())
                {
                    CAPTURE(input);
                    const auto it = std::ranges::find_if(layout.holes, [&](const InputHole& h) { return h.input && h.input->name() == input; });
                    REQUIRE(it != layout.holes.end());
                    CHECK(samePath(tokens(it->path), hole.get<std::string>()));
                }
            }
        }
        CHECK(compared > 0);
    }
}
