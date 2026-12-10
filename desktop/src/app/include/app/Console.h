#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace b2op::app
{

/// The arguments after the program name, in UTF-8. On Windows main() gets them in the
/// system's old code page, so they are fetched again.
std::vector<std::string> programArguments(int argc, char** argv);

/// Connects a Windows GUI program to the console it was started from, unless its output is
/// already redirected. Does nothing on Linux.
void attachConsole();

void printOut(std::string_view text);
void printError(std::string_view text);

/// Tells the user why the program cannot start, where a console may not be seen.
void showFatalError(const std::string& title, const std::string& text);

} // namespace b2op::app
