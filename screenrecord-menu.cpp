#include "sys_command.h"

int main()
{
    const std::string state = ui::readCommandOutput(ui::sysCommand("record status"));
    if (state == "recording") {
        return ui::runButtonMenu("screenrecord-menu", 240, 96, {
            {"Stop Recording", [] { ui::commandSucceeded(ui::sysCommand("record stop")); }},
        });
    }
    return ui::runButtonMenu("screenrecord-menu", 240, 220, {
        {"GIF", [] { ui::runDetachedShell("sleep 0.18; " + ui::sysCommand("record start gif")); }},
        {"MP4", [] { ui::runDetachedShell("sleep 0.18; " + ui::sysCommand("record start mp4")); }},
        {"MP4+Audio", [] { ui::runDetachedShell("sleep 0.18; " + ui::sysCommand("record start audio")); }},
    });
}
