#include "CommandLine.h"

namespace b2op::base
{

namespace
{

void appendQuoted(std::string& line, std::string_view argument)
{
    if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string_view::npos)
    {
        line += argument;
        return;
    }
    // Backslashes are ordinary characters except before a quotation mark, where each needs
    // doubling. The closing mark counts too.
    line += '"';
    std::size_t backslashes = 0;
    for (const char c : argument)
    {
        if (c == '\\')
        {
            ++backslashes;
            continue;
        }
        line.append(c == '"' ? backslashes * 2 + 1 : backslashes, '\\');
        backslashes = 0;
        line += c;
    }
    line.append(backslashes * 2, '\\');
    line += '"';
}

} // namespace

std::string windowsCommandLine(std::string_view program, const std::vector<std::string>& arguments)
{
    // The program name follows simpler rules: quotation marks only, no escapes. A path
    // cannot contain one.
    std::string line = "\"";
    line += program;
    line += '"';
    for (const std::string& argument : arguments)
    {
        line += ' ';
        appendQuoted(line, argument);
    }
    return line;
}

} // namespace b2op::base
