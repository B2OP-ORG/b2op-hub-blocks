// The examples that come with the editor: list, texts and what they need on the board.

#include "TestSupport.h"
#include "base/Files.h"
#include "base/Paths.h"
#include "docs/Examples.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <map>

using namespace b2op;
using namespace b2op::docs;
using Needs = std::vector<std::string>;

TEST_CASE("titles and descriptions are those of the web app")
{
    CHECK(exampleTitle("grove_i2c_mpu6050.py") == "Grove i2c mpu6050");
    CHECK(exampleTitle("dumbCar.py") == "Dumb car");
    CHECK(exampleTitle("project_demo") == "Project demo");
    CHECK(exampleTitle("portA_sensor_lcd.py") == "Port a sensor lcd");
    CHECK(exampleDescription("\"\"\"Remote hub scanner: mirror status.\"\"\"\nimport x") == "Remote hub scanner: mirror status.");
    CHECK(exampleDescription("\"\"\"Project demo — a folder.\n\nMore.\"\"\"") == "Project demo — a folder.");
    CHECK(exampleDescription("# Blink the LED\nimport hub") == "Blink the LED");
    CHECK(exampleDescription("#!/usr/bin/env python\n\n'''Text'''") == "Text");
    CHECK(exampleDescription("import hub").empty());
    CHECK(exampleDescription("").empty());
}

TEST_CASE("needed features come from code only")
{
    CHECK(neededFeatures("import hub\nhub.led.setColor(1, 2, 3)\n") == Needs{"rgb_led"});
    CHECK(neededFeatures("# hub.lcd.on()\n\"\"\"hub.imu\n/sd/x\n\"\"\"\nx = 'hub.audio'\n").empty());
    CHECK(neededFeatures("f = open('/sd/a.txt')\ng = b\"/sd\"\nh = '/sdx'") == Needs{"sd"});
    CHECK(neededFeatures("h = '/sdx'\nmyhub.lcd.on()\nx.hub.lcd\nhub.lcdx").empty());
    CHECK(neededFeatures("from machine import Pin\nimport hub").empty());
    CHECK(neededFeatures("@hub.buttons.on(\"center\")\ndef f(): ...") == Needs{"buttons"});
    CHECK(neededFeatures("import lvgl as lv\nhub.ports.A.setPower(1)\nhub.powerOff()") == Needs{"lpf2", "lcd", "power"});
}

TEST_CASE("every example that is shipped")
{
    const std::vector<Example> examples = loadExamples(base::locatePaths().value().resources.value() / "examples").value();
    // A new example needs a line here. Look into its code: the scan is what this checks.
    const std::map<std::string, Needs> expected{
        {"audio_midi.py", {"lcd", "buttons", "sd", "audio"}},
        {"audio_song.py", {"buttons", "audio"}},
        {"audio_video.py", {"lcd", "buttons", "sd"}}, // without audio it plays silently
        {"battery_status.py", {"lcd", "buttons", "battery"}},
        {"button_threads.py", {"buttons"}},
        {"distanceSensor.py", {"lpf2", "buttons"}},
        {"dumbCar.py", {"lpf2", "buttons"}},
        {"expander.py", {"lpf2"}},
        {"expander_replug.py", {"lpf2", "buttons"}},
        {"gesture_gr10_30.py", {"lcd", "buttons"}},
        {"grove_i2c_mpu6050.py", {"buttons"}},
        {"hub_emu.py", {"lpf2", "buttons"}},
        {"hub_messages.py", {"net"}},
        {"hub_port_expander.py", {"lpf2", "buttons"}},
        {"imu.py", {"lcd", "buttons", "imu"}},
        {"lcd.py", {"lcd", "buttons"}},
        {"lcd_buttons.py", {"lcd"}}, // the buttons work through LVGL: the code does not name them
        {"log_level.py", {"lcd", "buttons"}},
        {"motor_replug.py", {"lpf2", "buttons"}},
        {"neopixel.py", {"lpf2", "buttons"}}, // the strip is on pins of port D,
        {"portA_sensor_lcd.py", {"lpf2", "lcd", "buttons"}},
        {"port_active_modes.py", {"lpf2", "buttons"}},
        {"power_functions.py", {"lpf2", "buttons"}},
        {"project_demo", {}},
        {"remote.py", {"lpf2", "lcd", "buttons"}},
        {"remote_control.py", {"lpf2", "buttons", "rgb_led"}},
        {"simple_button_motor.py", {"lpf2", "buttons"}},
        {"simple_local_motor.py", {"lpf2"}},
        {"simple_sensors.py", {"lpf2"}},
        {"simple_train_remote.py", {"lpf2"}},
        {"typed_device_handle.py", {"lpf2", "buttons"}},
    };
    std::map<std::string, Needs> found;
    for (const Example& e : examples)
    {
        CAPTURE(e.id);
        CHECK_FALSE(e.title.empty());
        CHECK_FALSE(e.files.empty());
        CHECK(e.folder == (e.files.size() > 1));
        if (e.folder)
            CHECK(e.files.front().path == "main.py");
        found[e.id] = e.needs;
    }
    CHECK(std::ranges::is_sorted(examples, {}, [](const Example& e) { return e.title; }));
    CHECK(found == expected);
}

TEST_CASE("a folder that is not there")
{
    CHECK_FALSE(loadExamples(base::locatePaths().value().resources.value() / "no such folder"));
}
