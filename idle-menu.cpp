#include "sys_command.h"

#include <SDL.h>

#include <cstdio>
#include <string>

int main()
{
    // SDL otherwise acquires a ScreenSaver inhibitor while the menu window is
    // open, making the minibar's idle symbol come and go with the menu instead
    // of reflecting the selected mode.
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");

    const std::string state = ui::readCommandOutput(ui::sysCommand("idle status"));
    if (state != "keepawake" && state != "allowidle") {
        std::fputs("idle-menu: failed to read idle status\n", stderr);
    }
    return ui::runButtonMenu(
        "idle-menu", 240, 160,
        {
            {"Keep Awake", [] { ui::commandSucceeded(ui::sysCommand("idle keepawake")); }, state == "keepawake"},
            {"Allow Idle", [] { ui::commandSucceeded(ui::sysCommand("idle allowidle")); }, state == "allowidle"},
        },
        state == "keepawake" ? 0 : 1);
}
