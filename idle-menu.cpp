#include "sys_command.h"

#include <cstdio>
#include <string>

int main()
{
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
