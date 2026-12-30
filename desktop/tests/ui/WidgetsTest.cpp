#include "ui/Widgets.h"

#include "MainUiHarness.h"
#include "UiHarness.h"
#include "ui/Look.h"
#include "ui/RichText.h"
#include "ui/Textures.h"

#include <doctest/doctest.h>

using namespace b2op;
using namespace b2op::ui;

namespace
{

/// One widget in a window that fills the screen.
struct Fixture
{
    explicit Fixture(std::function<void()> widget) : content(std::move(widget))
    {
        ui.content = [this] {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::Begin("window", nullptr, ImGuiWindowFlags_NoDecoration);
            ImGui::PopStyleVar();
            content();
            ImGui::End();
        };
        ui.frames(3);
    }
    test::UiHarness ui{{400, 300}};
    std::function<void()> content;
};

} // namespace

TEST_CASE("Text fields change on Enter or when they are left")
{
    std::string value = "old";
    int changes = 0;
    Fixture f([&] {
        changes +=
            textField("##name", value, {.validate = [](const std::string& s) { return s == "bad" ? "wrong" : ""; }});
    });
    const ImVec2 field(50, 12);
    const ImVec2 elsewhere(200, 250);
    const auto enter = [&](const char* text) {
        f.ui.click(field);
        f.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
        f.ui.type(text);
    };
    enter("new");
    CHECK(value == "old");
    f.ui.key(ImGuiKey_Enter);
    CHECK(value == "new");
    enter("newer");
    f.ui.click(elsewhere);
    CHECK(value == "newer");
    enter("not kept");
    f.ui.key(ImGuiKey_Escape);
    CHECK(value == "newer");
    enter("bad");
    f.ui.key(ImGuiKey_Enter);
    CHECK(value == "newer");
    CHECK(changes == 2);
}

TEST_CASE("A live text field changes with every key")
{
    std::string value;
    Fixture f([&] { textField("##name", value, {.live = true}); });
    f.ui.click({50, 12});
    f.ui.type("ab");
    CHECK(value == "ab");
}

TEST_CASE("Number fields")
{
    double value = 5;
    double step = 1;
    Fixture f([&] { numberField("##n", value, {.min = 0, .max = 10, .step = step}); });
    const auto enter = [&](const char* text) {
        f.ui.click({50, 12});
        f.ui.key(ImGuiMod_Ctrl | ImGuiKey_A);
        f.ui.type(text);
        f.ui.key(ImGuiKey_Enter);
    };
    enter("7");
    CHECK(value == 7);
    enter("3.6");
    CHECK(value == 4);
    enter("99");
    CHECK(value == 10);
    enter("x");
    CHECK(value == 10);
    enter("");
    CHECK(value == 10);
    step = 0.5;
    enter("0,5"); // a decimal comma
    CHECK(value == 0.5);
    enter("1e400");
    CHECK(value == 0.5);

    f.ui.click({50, 12});
    f.ui.key(ImGuiKey_UpArrow);
    CHECK(value == 1);
    f.ui.key(ImGuiKey_DownArrow);
    f.ui.key(ImGuiKey_DownArrow);
    f.ui.key(ImGuiKey_DownArrow);
    CHECK(value == 0);
}

TEST_CASE("Select, switch and buttons")
{
    std::string value = "a";
    bool on = false;
    int pressed = 0;
    Fixture f([&] {
        const std::vector<Option> options{{"a", "First"}, {"b", "Second"}};
        selectField("##s", value, options);
        toggle("t", on);
        if (button("Press", {.enabled = on}))
            ++pressed;
    });
    f.ui.click({50, 12});
    f.ui.click({50, 62});
    CHECK(value == "b");
    f.ui.click({20, 70});
    f.ui.click({15, 40});
    CHECK(on);
    f.ui.click({20, 70});
    CHECK(pressed == 1);
}

TEST_CASE("Rows report clicks, menus and actions")
{
    RowEvents last;
    std::string log;
    Fixture f([&] {
        const std::vector<RowAction> actions{{"+", "Add"}, {"-", "Remove"}};
        const RowEvents e =
            listRow("row", "A long name that does not fit at all into this narrow row, really", {.actions = actions});
        if (e.action >= 0)
            log += "action" + std::to_string(e.action) + " ";
        if (e.clicked)
            log += "click ";
        if (e.doubleClicked)
            log += "double ";
        if (e.menu)
            log += "menu ";
    });
    f.ui.click({50, 10});
    CHECK(log == "click ");
    log.clear();
    f.ui.click({50, 10}, ImGuiMouseButton_Right);
    CHECK(log == "menu ");
    log.clear();
    f.ui.click({385, 10});
    CHECK(log == "action1 ");
    log.clear();
    f.ui.doubleClick({50, 10});
    CHECK(log.find("double") != std::string::npos);
}

TEST_CASE("Tree")
{
    TreeView tree;
    bool open = false;
    TreeView::Events seen;
    Fixture f([&] {
        std::vector<TreeView::Row> rows{{.id = "dir", .label = "dir", .folder = true, .open = open}};
        if (open)
            rows.push_back({.id = "dir/a.py", .label = "a.py", .depth = 1});
        rows.push_back({.id = "b.py", .label = "b.py"});
        const TreeView::Events e = tree.draw("test", rows);
        for (auto member : {&TreeView::Events::selected, &TreeView::Events::activated, &TreeView::Events::toggled,
                            &TreeView::Events::menu, &TreeView::Events::renamed, &TreeView::Events::newName,
                            &TreeView::Events::dropped, &TreeView::Events::dropTarget})
        {
            if (!(e.*member).empty())
                seen.*member = e.*member;
        }
        if (e.toggled == "dir")
            open = !open;
    });
    const float row = ImGui::GetTextLineHeight() + px(5);
    const auto at = [&](int index) { return ImVec2(60, row * (static_cast<float>(index) + 0.5f)); };
    f.ui.click(at(0));
    CHECK(open);
    CHECK(tree.selection() == "dir");
    f.ui.doubleClick(at(1));
    CHECK(seen.activated == "dir/a.py");
    f.ui.click(at(2), ImGuiMouseButton_Right);
    CHECK(seen.menu == "b.py");

    f.ui.click(at(2));
    f.ui.key(ImGuiKey_F2);
    f.ui.frames(3);
    f.ui.type("új"); // the extension stays
    f.ui.key(ImGuiKey_Enter);
    CHECK(seen.renamed == "b.py");
    CHECK(seen.newName == "új.py");
    seen = {};
    tree.startRename("b.py", "b.py");
    f.ui.frames(4);
    f.ui.type("x");
    f.ui.key(ImGuiKey_Escape);
    CHECK(seen.renamed.empty());

    f.ui.drag(at(2), at(0));
    CHECK(seen.dropped == "b.py");
    CHECK(seen.dropTarget == "dir");
}

TEST_CASE("Text that is too long is shortened between characters")
{
    Fixture f([] {});
    f.content = [] {
        const std::string text = "űűűűűűűűűűűűűűűűűűűű";
        for (float width = 0; width < 200; width += 7)
        {
            const std::string shown = fitText(text, width);
            CHECK(shown.ends_with(width > 190 ? "ű" : "…") == (shown != text || width > 190));
            const std::string kept = shown.substr(0, shown.find("…"));
            CHECK(kept.size() % 2 == 0);
            CHECK((shown == text || kept.empty() || ImGui::CalcTextSize(shown.c_str()).x <= width));
        }
    };
    f.ui.frames(1);
    f.content = [] {};
}

TEST_CASE("Rich text wraps at the width")
{
    float oneLine = 0;
    float wrapped = 0;
    Fixture f([&] {
        richText("Some <b>bold</b> and <code>code</code> words", {.width = 390});
        oneLine = ImGui::GetItemRectSize().y;
        richText("Some <b>bold</b> and <code>code</code> words", {.width = 90});
        wrapped = ImGui::GetItemRectSize().y;
        CHECK(ImGui::GetItemRectSize().x <= 90);
    });
    CHECK(wrapped > 2 * oneLine);
}

TEST_CASE("Every widget draws in every theme and scale")
{
    for (const float scale : {1.0f, 1.5f, 2.0f})
    {
        test::MainUiHarness h({1280, 800}, scale, true);
        for (const bool dark : {true, false})
        {
            h.settings.settings().set(settings::kDarkMode, dark);
            for (float x = 60; x < 900 * scale && x < 1270; x += 30)
                h.ui.click({x, 60 + 40 * scale});
            CHECK_FALSE(h.ui.picture().pixels.empty());
        }
    }
}

TEST_CASE("A picture let go in the frame that drew it is rendered first, then released")
{
    // As when a document is closed by its tab's button after it was drawn.
    const std::vector<unsigned char> red(4 * 4 * 4, 0xFF);
    std::unique_ptr<ui::Texture> texture;
    ImTextureData* data = nullptr;
    bool drop = false;
    Fixture f([&] {
        ui::collectTextures(); // as MainUi does before drawing
        if (!texture && !data)
        {
            texture = std::make_unique<ui::Texture>(red.data(), 4, 4);
            data = texture->ref()._TexData;
        }
        if (texture)
            ImGui::Image(texture->ref(), {4, 4});
        if (drop)
            texture.reset();
    });
    REQUIRE(data->Status == ImTextureStatus_OK);
    drop = true;
    f.ui.frames(1);
    // Rendered with that frame; the renderer releases it later.
    CHECK(data->Status == ImTextureStatus_OK);
    CHECK(data->TexID != ImTextureID_Invalid);
    drop = false;
    f.ui.frames(3);
    CHECK(std::ranges::none_of(ImGui::GetPlatformIO().Textures, [&](const ImTextureData* t) { return t == data; }));
}
