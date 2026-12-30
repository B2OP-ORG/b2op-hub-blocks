#pragma once

#include "base/Result.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// The example programs that come with the editor (public/examples). Titles and descriptions as
// in the web app's src/examples/model.ts.
namespace b2op::docs
{

struct Example
{
    struct File
    {
        /// Path in the example: "main.py".
        std::string path;
        std::string content;
    };
    /// Name of the file or folder: "lcd.py", "project_demo".
    std::string id;
    std::string title;
    /// First line of its docstring or comment.
    std::string description;
    /// A folder has a main.py, which comes first.
    std::vector<File> files;
    bool folder = false;
    /// Board features its code uses ("lpf2", "lcd", …), see neededFeatures().
    std::vector<std::string> needs;
};

/// Reads the folder with the examples. Blocking.
base::Result<std::vector<Example>> loadExamples(const std::filesystem::path& folder);

/// "grove_i2c_mpu6050.py" → "Grove i2c mpu6050", "dumbCar.py" → "Dumb car".
std::string exampleTitle(std::string_view name);
std::string exampleDescription(std::string_view source);
/// Board features (as a hub tells them) that Python code uses, by the modules it names. Comments
/// and docstrings do not count. Free pins ("pins") are not found: machine.Pin also takes those of
/// a hub's ports.
std::vector<std::string> neededFeatures(std::string_view source);

} // namespace b2op::docs
