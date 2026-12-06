#include "sys_command.h"

#include <cstdio>
#include <string>

namespace {

void setLayout(const char *layout)
{
    if (!ui::commandSucceeded(ui::sysCommand("layout " + ui::shellQuote(layout)))) {
        std::fprintf(stderr, "layout-menu: failed to set layout %s\n", layout);
    }
}

} // namespace

int main()
{
    const std::string currentLayout = ui::readCommandOutput(ui::sysCommand("layout status"));
    int selected = 0;
    if (currentLayout == "master") {
        selected = 1;
    } else if (currentLayout == "scrolling") {
        selected = 2;
    } else if (currentLayout == "monocle") {
        selected = 3;
    }

    return ui::runButtonMenu(
        "layout-menu", 240, 280,
        {
            {"Dwindle", [] { setLayout("dwindle"); }, currentLayout == "dwindle"},
            {"Master", [] { setLayout("master"); }, currentLayout == "master"},
            {"Scrolling", [] { setLayout("scrolling"); }, currentLayout == "scrolling"},
            {"Monocle", [] { setLayout("monocle"); }, currentLayout == "monocle"},
        },
        selected);
}
