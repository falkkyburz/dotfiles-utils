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
        selected = 3;
    } else if (currentLayout == "scrolling") {
        selected = 2;
    } else if (currentLayout == "monocle") {
        selected = 1;
    }

    return ui::runButtonMenu(
        "layout-menu", 240, 280,
        {
            {"Dwindle", [] { setLayout("dwindle"); }, currentLayout == "dwindle"},
            {"Monocle", [] { setLayout("monocle"); }, currentLayout == "monocle"},
            {"Scrolling", [] { setLayout("scrolling"); }, currentLayout == "scrolling"},
            {"Master", [] { setLayout("master"); }, currentLayout == "master"},
        },
        selected);
}
