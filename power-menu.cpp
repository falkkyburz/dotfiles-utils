#include "sys_command.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

std::string readCurrentProfile()
{
    const std::string output = ui::readCommandOutput(ui::sysCommand("power status"));
    if (output == "performance" || output == "balanced" || output == "power-saver") {
        return output;
    }
    std::fputs("power-menu: failed to read current power profile\n", stderr);
    return {};
}

void setProfile(const char *profile)
{
    const std::string command = ui::sysCommand("power " + ui::shellQuote(profile));
    if (!ui::commandSucceeded(command)) {
        std::fprintf(stderr, "power-menu: failed to set power profile %s\n", profile);
    }
}

} // namespace

int main()
{
    const std::string currentProfile = readCurrentProfile();
    int selected = 1;
    if (currentProfile == "performance") {
        selected = 0;
    } else if (currentProfile == "power-saver") {
        selected = 2;
    }

    return ui::runButtonMenu(
        "power-menu", 240, 220,
        {
            {"Performance", [] { setProfile("performance"); }, currentProfile == "performance"},
            {"Balanced", [] { setProfile("balanced"); }, currentProfile == "balanced"},
            {"Power Saver", [] { setProfile("power-saver"); }, currentProfile == "power-saver"},
        },
        selected);
}
