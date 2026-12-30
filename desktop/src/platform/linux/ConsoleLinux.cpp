#include "app/Console.h"

#include <SDL3/SDL_messagebox.h>

#include <cstdio>

namespace b2op::app
{

std::vector<std::string> programArguments(int argc, char** argv)
{
    return argc > 1 ? std::vector<std::string>(argv + 1, argv + argc) : std::vector<std::string>();
}

void attachConsole() {}

void printOut(std::string_view text)
{
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

void printError(std::string_view text)
{
    std::fwrite(text.data(), 1, text.size(), stderr);
}

void showFatalError(const std::string& title, const std::string& text)
{
    // Without a display this only fails; the terminal and the log have the text too.
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), nullptr);
}

} // namespace b2op::app
