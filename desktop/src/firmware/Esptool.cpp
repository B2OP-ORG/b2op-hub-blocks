#include "firmware/Esptool.h"

#include "base/ErrorKeys.h"
#include "base/Process.h"
#include "base/Strings.h"
#include "firmware/ErrorKeys.h"

#include <algorithm>
#include <cctype>
#include <regex>

namespace b2op::firmware
{

namespace
{

std::string hex(std::uint32_t v)
{
    char text[16];
    std::snprintf(text, sizeof text, "0x%x", v);
    return text;
}

std::string squashChip(std::string_view chip)
{
    std::string out;
    for (const char c : chip)
        if (std::isalnum(static_cast<unsigned char>(c)))
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

/// The common start: chip (when known), port, speed and what to do before and after.
std::vector<std::string> start(const Esptool& tool, const std::string& chip, const std::string& port, int baud, const char* after)
{
    std::vector<std::string> args = tool.prefix;
    const bool five = tool.major() >= 5;
    if (!chip.empty())
        args.insert(args.end(), {"--chip", chip});
    args.insert(args.end(), {"--port", port, "--baud", std::to_string(baud), "--before", five ? "default-reset" : "default_reset", "--after"});
    std::string a = after;
    if (!five)
        std::ranges::replace(a, '-', '_');
    args.push_back(a);
    return args;
}

} // namespace

std::optional<base::Version> esptoolVersionIn(std::string_view output)
{
    static const std::regex pattern(R"(esptool(?:\.py)?\s+v?(\d+)\.(\d+)(?:\.(\d+))?)");
    std::match_results<std::string_view::const_iterator> m;
    if (!std::regex_search(output.begin(), output.end(), m, pattern))
        return std::nullopt;
    base::Version v{};
    v.major = std::atoi(m[1].str().c_str());
    v.minor = std::atoi(m[2].str().c_str());
    v.patch = m[3].matched ? std::atoi(m[3].str().c_str()) : 0;
    return v;
}

base::Result<Esptool> probeEsptool(std::filesystem::path program, std::vector<std::string> prefix, std::stop_token stop)
{
    base::ProcessOptions options;
    options.program = program;
    options.arguments = prefix;
    options.arguments.push_back("version");
    base::Result<base::ProcessOutput> out = base::runProcess(std::move(options), std::chrono::seconds(60), {}, std::move(stop));
    if (!out)
        return base::fail(std::move(out.error()));
    const std::optional<base::Version> version = esptoolVersionIn(out->output + "\n" + out->error);
    if (!version || out->exitCode != 0)
        return base::fail(base::errors::kToolBroken, out->output + out->error, {{"tool", "esptool"}});
    if (version->major < 4 || version->major > 5)
        return base::fail(errors::kEsptoolVersion, version->toString(), {{"version", version->toString()}});
    return Esptool{std::move(program), std::move(prefix), *version};
}

std::vector<std::string> chipIdArguments(const Esptool& tool, const std::string& port, int baud)
{
    std::vector<std::string> args = start(tool, {}, port, baud, "no-reset");
    args.push_back(tool.major() >= 5 ? "chip-id" : "chip_id");
    return args;
}

std::vector<std::string> writeArguments(const Esptool& tool, const FlashOptions& options)
{
    std::vector<std::string> args = start(tool, options.chip, options.port, options.baud, "hard-reset");
    args.push_back(tool.major() >= 5 ? "write-flash" : "write_flash");
    if (options.eraseAll)
        args.push_back("--erase-all");
    for (const auto& [offset, file] : options.parts)
    {
        args.push_back(hex(offset));
        args.push_back(base::pathToUtf8(file));
    }
    return args;
}

std::optional<std::string> chipIn(std::string_view output)
{
    // v4: "Chip is ESP32-S3 (QFN56) (revision v0.2)"; v5: "Chip type:          ESP32-S3 (QFN56)";
    // also "Connected to ESP32-S3 on /dev/ttyACM0:".
    static const std::regex pattern(R"((?:Chip is|Chip type:|Connected to)\s+(ESP32[-A-Za-z0-9]*))");
    std::match_results<std::string_view::const_iterator> m;
    if (!std::regex_search(output.begin(), output.end(), m, pattern))
        return std::nullopt;
    return m[1].str();
}

bool sameChip(std::string_view a, std::string_view b)
{
    return squashChip(a) == squashChip(b);
}

// ── Progress ─────────────────────────────────────────────────────────────────────────────────

void FlashProgress::feed(std::string_view text)
{
    m_pending += text;
    std::size_t start = 0;
    for (std::size_t i = 0; i < m_pending.size(); ++i)
        if (m_pending[i] == '\n' || m_pending[i] == '\r')
        {
            if (i > start)
                line(std::string_view(m_pending).substr(start, i - start));
            start = i + 1;
        }
    m_pending.erase(0, start);
}

std::vector<std::string> FlashProgress::takeLines()
{
    return std::exchange(m_lines, {});
}

double FlashProgress::fraction() const
{
    if (m_parts.empty())
        return 0;
    double total = 0;
    double done = 0;
    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        const double size = static_cast<double>(std::max<std::uint64_t>(m_parts[i].second, 1));
        total += size;
        if (i < m_done)
            done += size;
        else if (i == m_part)
            done += size * m_partFraction;
    }
    return std::clamp(done / total, 0.0, 1.0);
}

void FlashProgress::line(std::string_view text)
{
    const std::string trimmed(base::trim(text));
    if (trimmed.empty())
        return;
    // Progress lines repeat a lot: only the last of a run goes to the details.
    static const std::regex writing(R"(Writing at 0x([0-9a-fA-F]+))");
    static const std::regex percent(R"((\d+(?:\.\d+)?)\s*%)");
    static const std::regex wrote(R"(Wrote .* at 0x([0-9a-fA-F]+))");
    std::smatch m;
    const auto partAt = [&](std::uint32_t address) {
        std::size_t best = 0;
        for (std::size_t i = 0; i < m_parts.size(); ++i)
            if (m_parts[i].first <= address)
                best = i;
        return best;
    };
    if (std::regex_search(trimmed, m, writing))
    {
        m_stage = Stage::Writing;
        const std::size_t part = partAt(static_cast<std::uint32_t>(std::stoul(m[1].str(), nullptr, 16)));
        if (part != m_part)
        {
            m_part = part;
            m_partFraction = 0;
            m_done = std::max(m_done, part);
        }
        std::smatch p;
        if (std::regex_search(trimmed, p, percent))
            m_partFraction = std::clamp(std::stod(p[1].str()) / 100.0, 0.0, 1.0);
        if (!m_lines.empty() && m_lines.back().starts_with("Writing at"))
            m_lines.back() = trimmed;
        else
            m_lines.push_back(trimmed);
        return;
    }
    m_lines.push_back(trimmed);
    if (std::regex_search(trimmed, m, wrote))
    {
        const std::size_t part = partAt(static_cast<std::uint32_t>(std::stoul(m[1].str(), nullptr, 16)));
        m_done = std::max(m_done, part + 1);
        m_part = part + 1;
        m_partFraction = 0;
    }
    else if (trimmed.find("Erasing flash") != std::string::npos || trimmed.find("Chip erase") != std::string::npos)
        m_stage = Stage::Erasing;
    else if (trimmed.find("Hash of data verified") != std::string::npos)
        m_stage = Stage::Verifying;
    else if (trimmed.find("resetting") != std::string::npos || trimmed.find("Resetting") != std::string::npos)
        m_stage = Stage::Restarting;
    else if (trimmed.find("fatal error") != std::string::npos || trimmed.starts_with("Failed") || trimmed.find("Error") == 0)
        m_error = trimmed;
}

// ── Where it comes from ──────────────────────────────────────────────────────────────────────

base::Result<Esptool> findEsptool(const EsptoolSources& sources, std::stop_token stop)
{
    if (sources.configured)
        return probeEsptool(*sources.configured, {}, stop);
    std::optional<base::Error> bundledProblem;
    std::error_code ec;
    if (sources.wheels && std::filesystem::exists(*sources.wheels / "index.json", ec) && sources.python)
    {
        base::Result<std::filesystem::path> python = sources.python(stop);
        if (python)
        {
            base::ProcessOptions unpack;
            unpack.program = *python;
            unpack.arguments = {"-I", base::pathToUtf8(*sources.wheels / "unpack.py"), base::pathToUtf8(*sources.wheels), base::pathToUtf8(sources.unpackTarget)};
            base::Result<base::ProcessOutput> done = base::runProcess(std::move(unpack), std::chrono::minutes(3), {}, stop);
            if (done && done->exitCode == 0)
            {
                std::string folder(base::trim(done->output));
                if (const std::size_t line = folder.rfind('\n'); line != std::string::npos)
                    folder = folder.substr(line + 1);
                base::Result<Esptool> bundled = probeEsptool(*python, {"-I", base::pathToUtf8(base::pathFromUtf8(folder) / "run_esptool.py")}, stop);
                if (bundled)
                    return bundled;
                bundledProblem = bundled.error();
            }
            else if (done)
                bundledProblem = base::Error{done->exitCode == 3 ? errors::kNoWheels : base::errors::kToolBroken, std::string(base::trim(done->error)),
                                             {{"tool", "esptool"}, {"python", base::pathToUtf8(*python)}}};
            else
                bundledProblem = done.error();
        }
        else
            bundledProblem = python.error();
    }
    // An esptool of the system.
    const base::ToolLookup found = base::ToolLocator(sources.locator).locate(base::Tool::Esptool, stop);
    if (found.tool)
        return probeEsptool(found.tool->program, {}, stop);
    if (bundledProblem)
        return base::fail(std::move(*bundledProblem));
    return base::fail(found.tool.error());
}

} // namespace b2op::firmware
