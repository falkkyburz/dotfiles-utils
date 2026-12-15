#include "imgui_app.h"

#include <SDL.h>

#include <cstdio>
#include <string>

int main()
{
    // SDL otherwise acquires a ScreenSaver inhibitor while the menu window is
    // open, making the minibar's idle symbol come and go with the menu instead
    // of reflecting the selected mode.
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");

    const std::string state = ui::readCommandOutput("systemctl --user is-active keep-awake.service");
    if (state != "active" && state != "inactive") {
        std::fputs("idle-menu: failed to read idle status\n", stderr);
    }
    return ui::runButtonMenu(
        "idle-menu", 240, 160,
        {
            {"Keep Awake", [] {
                ui::commandSucceeded("systemd-run --user --unit=keep-awake --collect systemd-inhibit --what=idle sleep infinity");
            }, state == "active"},
            {"Allow Idle", [] { ui::commandSucceeded("systemctl --user stop keep-awake.service"); }, state == "inactive"},
        },
        state == "active" ? 0 : 1);
}
