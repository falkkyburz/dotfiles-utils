#include "sys_command.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

std::string regionCommand(bool menuDelay, bool includeCursor)
{
    return std::string(menuDelay ? "sleep 0.18; " : "") +
           ui::sysCommand(std::string("screenshot region") + (includeCursor ? " --cursor" : ""));
}

std::string readFocusedWindow()
{
    return ui::readCommandOutput("hyprctl activewindow -j | jq -r '.address // empty'");
}

void runScreenshotCommand(const std::string &command)
{
    if (!ui::runDetachedShell(command)) {
        std::fputs("screenshot-menu: failed to start screenshot command\n", stderr);
    }
}

void printUsage()
{
    std::fputs("Usage: screenshot-menu [--region]\n\n"
               "Options:\n"
               "  -r, --region  Capture a region without opening the GUI.\n"
               "  -c, --cursor  Include the cursor when used with --region.\n"
               "  -h, --help    Show this help text.\n",
               stdout);
}

} // namespace

int main(int argc, char *argv[])
{
    bool region = false;
    bool includeCursor = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        }
        if (arg == "-r" || arg == "--region") {
            region = true;
            continue;
        }
        if (arg == "-c" || arg == "--cursor") {
            includeCursor = true;
            continue;
        }

        std::fprintf(stderr, "screenshot-menu: unknown option: %s\n", argv[i]);
        return 2;
    }

    if (includeCursor && !region) {
        std::fputs("screenshot-menu: --cursor requires --region\n", stderr);
        return 2;
    }

    if (region) {
        return ui::runDetachedShell(regionCommand(false, includeCursor)) ? 0 : 1;
    }

    const std::string focusedWindow = readFocusedWindow();

    return ui::runButtonMenu(
        "screenshot-menu", 240, 220,
        {
            {"Region", [] { runScreenshotCommand(regionCommand(true, false)); }},
            {"Focused Window",
             [focusedWindow] {
                 if (focusedWindow.empty() || focusedWindow == "null") {
                     std::fputs("screenshot-menu: no focused window address available\n", stderr);
                     return;
                 }
                 runScreenshotCommand("sleep 0.18; " + ui::sysCommand("screenshot window " + ui::shellQuote(focusedWindow)));
             }},
            {"Full Screen",
             [] {
                 runScreenshotCommand("sleep 0.18; " + ui::sysCommand("screenshot full"));
             }},
        });
}
