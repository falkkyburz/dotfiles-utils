#include "sys_command.h"

#include <vector>

int main()
{
    return ui::runButtonMenu(
        "lock-menu", 240, 280,
        {
            {"Lock", [] { ui::runDetachedShell(ui::sysCommand("lock lock")); }},
            {"Suspend", [] { ui::runDetachedShell(ui::sysCommand("lock suspend")); }},
            {"Reboot", [] { ui::runDetachedShell(ui::sysCommand("lock reboot")); }},
            {"Shutdown", [] { ui::runDetachedShell(ui::sysCommand("lock shutdown")); }},
        });
}
