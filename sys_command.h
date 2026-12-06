#pragma once

#include "imgui_app.h"
#include <unistd.h>

namespace ui {

// Use the sys installed beside the GUI, including when its bin directory is
// absent from PATH. Build directories receive a copy from CMake as well.
inline std::string sysCommand(std::string_view arguments)
{
    const std::string sibling = executableDir() + "/sys";
    const std::string executable = access(sibling.c_str(), X_OK) == 0 ? sibling : "sys";
    return shellQuote(executable) + " " + std::string(arguments);
}

} // namespace ui
