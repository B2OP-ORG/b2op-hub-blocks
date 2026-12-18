#include "ui/CanvasView.h"

#include "UiHarness.h"

#include <doctest/doctest.h>

using namespace b2op;
using ui::CanvasTransform;
using ui::CanvasView;

TEST_CASE("Zoom keeps the point under the mouse and its limits")
{
    CanvasTransform t;
    t.scroll = {300, 200};
    const ImVec2 mouse(120, 80);
    const ImVec2 before = t.toContent(mouse);
    t.zoomAt(1.7f, mouse);
    CHECK(t.toContent(mouse).x == doctest::Approx(before.x));
    CHECK(t.toContent(mouse).y == doctest::Approx(before.y));
    CHECK(t.toView(before).x == doctest::Approx(mouse.x));
    t.zoomAt(99, mouse);
    CHECK(t.zoom == 3);
    t.zoomAt(0, mouse);
    CHECK(t.zoom == 0.25f);
    CHECK(CanvasTransform::clampZoom(1.23456f) == doctest::Approx(1.235f));
}

TEST_CASE("Fit shows the whole area, and scrolling ends at the content")
{
    CanvasTransform t;
    t.fit({100, 50}, {300, 100}, {900, 600});
    CHECK(t.zoom == 3);
    t.fit({100, 50}, {1000, 900}, {700, 600});
    CHECK(t.zoom == doctest::Approx(0.666f));
    CHECK(t.toView({100, 50}).x == doctest::Approx(0));
    CHECK(t.toView({1100, 950}).x <= 700);
    CHECK(t.toView({1100, 950}).y <= 600);

    t.zoom = 1;
    t.scroll = {-5, 900};
    t.limit({1000, 1000}, {700, 600});
    CHECK(t.scroll.x == 0);
    CHECK(t.scroll.y == 400);
    t.limit({100, 100}, {700, 600});
    CHECK(t.scroll.y == 0);
}

TEST_CASE("Display scale")
{
    CanvasTransform t;
    t.base = 2;
    CHECK(t.toView({10, 10}).x == 20);
    t.fit({0, 0}, {400, 400}, {800, 800});
    CHECK(t.zoom == 1);
}

TEST_CASE("Mouse and keys")
{
    test::UiHarness ui({800, 600});
    CanvasView view;
    ui.content = [&] {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({800, 600});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::Begin("w", nullptr, ImGuiWindowFlags_NoDecoration);
        ImGui::PopStyleVar();
        view.begin("canvas", {2000, 2000});
        view.drawGrid(20, IM_COL32_WHITE);
        view.end();
        ImGui::End();
    };
    ui.frames(3);
    ui.moveMouse({400, 300});
    CHECK(view.isHovered());

    SUBCASE("Ctrl and wheel zoom around the mouse")
    {
        const ImVec2 point = view.toContent({400, 300});
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        ui.wheel(1);
        ui.wheel(1);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ui.frames(3);
        CHECK(view.zoom() == doctest::Approx(1.492f).epsilon(0.01));
        CHECK(view.toContent({400, 300}).x == doctest::Approx(point.x).epsilon(0.01));
    }
    SUBCASE("The plain wheel of a mouse does nothing, a touchpad scrolls")
    {
        ui.wheel(-1);
        CHECK(view.toContent({0, 0}).y == doctest::Approx(0));
        ui.frames(30);
        ui.wheel(-0.25f);
        ui.wheel(-0.5f); // faster now, but still the same gesture
        ui.frames(3);
        CHECK(view.toContent({0, 0}).y == doctest::Approx(45));
    }
    SUBCASE("The plain wheel scrolls or zooms when asked to")
    {
        view.setWheel(CanvasView::Wheel::Scrolls);
        ui.wheel(-1);
        ui.frames(2);
        CHECK(view.toContent({0, 0}).y == doctest::Approx(60));
        CHECK(view.zoom() == doctest::Approx(1));
        view.setWheel(CanvasView::Wheel::Zooms);
        const ImVec2 point = view.toContent({400, 300});
        ui.frames(30);
        ui.wheel(1);
        ui.frames(2);
        CHECK(view.zoom() == doctest::Approx(1.221f).epsilon(0.01));
        CHECK(view.toContent({400, 300}).x == doctest::Approx(point.x).epsilon(0.01));
        CHECK(view.toContent({400, 300}).y == doctest::Approx(point.y).epsilon(0.01));
    }
    SUBCASE("The middle button and Space move the canvas")
    {
        ui.press(ImGuiMouseButton_Middle);
        ui.moveMouse({300, 250});
        CHECK(view.isPanning());
        CHECK_FALSE(view.isHovered());
        ui.release(ImGuiMouseButton_Middle);
        ui.frames(3);
        CHECK(view.toContent({0, 0}).x == doctest::Approx(100));
        CHECK(view.toContent({0, 0}).y == doctest::Approx(50));
        CHECK_FALSE(view.isPanning());

        ImGui::GetIO().AddKeyEvent(ImGuiKey_Space, true);
        ui.frames(2);
        ui.press();
        ui.moveMouse({400, 300});
        ui.release();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Space, false);
        ui.frames(3);
        CHECK(view.toContent({0, 0}).x == doctest::Approx(0));
    }
    SUBCASE("Keys, when the canvas has the focus")
    {
        ui.click({400, 300});
        ui.key(ImGuiMod_Ctrl | ImGuiKey_Equal);
        CHECK(view.zoom() == doctest::Approx(1.2f));
        ui.key(ImGuiMod_Ctrl | ImGuiKey_Minus);
        ui.key(ImGuiMod_Ctrl | ImGuiKey_Minus);
        CHECK(view.zoom() == doctest::Approx(0.833f));
        ui.key(ImGuiMod_Ctrl | ImGuiKey_0);
        CHECK(view.zoom() == 1);
    }
    SUBCASE("Fit")
    {
        view.fit({500, 500}, {400, 300});
        ui.frames(3);
        CHECK(view.zoom() == doctest::Approx(1.96f).epsilon(0.03)); // scrollbars take some space
        CHECK(view.toScreen({500, 500}).x == doctest::Approx(0).epsilon(0.5));
    }
}
