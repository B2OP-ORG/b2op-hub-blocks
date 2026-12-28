#pragma once

#include "base/Result.h"
#include "base/Version.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

// esptool as an external program (GPL, never linked). Versions 4 and 5 name their commands and
// options differently (write_flash / write-flash, default_reset / default-reset): one function
// per major version builds them. Its output is read for progress only, tolerantly; the exit
// code alone says whether it worked.
namespace b2op::firmware
{

struct Esptool
{
    /// The program, and arguments before esptool's own (`-I start.py` for the bundled one run
    /// by an external Python).
    std::filesystem::path program;
    std::vector<std::string> prefix;
    base::Version version;
    int major() const { return version.major; }
};

/// Runs `<program> version` and keeps a supported one (4 or 5).
base::Result<Esptool> probeEsptool(std::filesystem::path program, std::vector<std::string> prefix = {}, std::stop_token stop = {});
/// "esptool v5.7.0", "esptool.py v4.7.0" → the version.
std::optional<base::Version> esptoolVersionIn(std::string_view output);

struct FlashOptions
{
    /// esptool's chip name ("esp32s3").
    std::string chip;
    std::string port;
    int baud = 460800;
    /// Erases all of the flash first: also the files in the internal memory and settings.
    bool eraseAll = false;
    std::vector<std::pair<std::uint32_t, std::filesystem::path>> parts;
};
/// Asks the chip what it is, leaving it in its bootloader.
std::vector<std::string> chipIdArguments(const Esptool& tool, const std::string& port, int baud);
std::vector<std::string> writeArguments(const Esptool& tool, const FlashOptions& options);
/// "ESP32-S3" from esptool's report of the chip, if it has one.
std::optional<std::string> chipIn(std::string_view output);
/// The same chip family ("ESP32-S3" and "esp32s3").
bool sameChip(std::string_view a, std::string_view b);
/// A low speed for a second try.
inline constexpr int kSafeBaud = 115200;

/// Reads esptool's output as it comes: progress over all parts, and the lines.
class FlashProgress
{
  public:
    /// The parts' offsets and sizes, for the progress over all of them.
    explicit FlashProgress(std::vector<std::pair<std::uint32_t, std::uint64_t>> parts) : m_parts(std::move(parts)) {}

    enum class Stage
    {
        Connecting,
        Erasing,
        Writing,
        Verifying,
        Restarting,
    };
    /// Adds output (pieces of lines too, with \r or \n).
    void feed(std::string_view text);
    /// Whole lines since the last call, for the details.
    std::vector<std::string> takeLines();
    /// 0 to 1 over all parts.
    double fraction() const;
    Stage stage() const { return m_stage; }
    /// The last line that says what went wrong ("A fatal error occurred: …"), if any.
    const std::string& error() const { return m_error; }

  private:
    void line(std::string_view text);

    std::vector<std::pair<std::uint32_t, std::uint64_t>> m_parts;
    std::string m_pending;
    std::vector<std::string> m_lines;
    Stage m_stage = Stage::Connecting;
    std::size_t m_part = 0;
    double m_partFraction = 0;
    std::size_t m_done = 0;
    std::string m_error;
};

} // namespace b2op::firmware

#include "base/ToolLocator.h"

#include <functional>

namespace b2op::firmware
{

/// Where esptool may come from, best first.
struct EsptoolSources
{
    /// Set by the user in the settings: final.
    std::optional<std::filesystem::path> configured;
    /// The wheels shipped with the app (index.json and unpack.py in it), run by the external
    /// Python; they are unpacked once into `unpackTarget`.
    std::optional<std::filesystem::path> wheels;
    std::filesystem::path unpackTarget;
    /// Finds Python 3.10+.
    std::function<base::Result<std::filesystem::path>(std::stop_token)> python;
    /// For esptool in the PATH or a usual place.
    base::ToolLocator::Options locator;
};

/// Blocks (it runs the candidates): on a thread of its own.
base::Result<Esptool> findEsptool(const EsptoolSources& sources, std::stop_token stop = {});

} // namespace b2op::firmware
