// sys-settings: a toolkit-independent, menu-driven settings UI.
//
// The UI itself talks to the terminal through ncurses. Hardware and session
// actions are performed by the existing sys CLI where possible, so the TUI and
// the command line never drift apart.
//
// Build: cmake --build build/release --target sys-settings
// Run:   sys settings   (or ./sys-settings)

#include <ncurses.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

std::string trim(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

std::vector<std::string> splitLines(const std::string &text)
{
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::string> split(const std::string &text, char delimiter)
{
    std::vector<std::string> fields;
    std::string field;
    std::istringstream stream(text);
    while (std::getline(stream, field, delimiter)) {
        fields.push_back(field);
    }
    if (!text.empty() && text.back() == delimiter) {
        fields.emplace_back();
    }
    return fields;
}

std::string configHome()
{
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && *xdg != '\0') {
        return xdg;
    }
    const char *home = std::getenv("HOME");
    return std::string(home != nullptr ? home : "") + "/.config";
}

std::string executableDir()
{
    char buffer[PATH_MAX];
    const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length <= 0) {
        return {};
    }
    buffer[length] = '\0';
    std::string path(buffer);
    const auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

std::string sysExecutable()
{
    static const std::string resolved = [] {
        const std::string sibling = executableDir() + "/sys";
        if (access(sibling.c_str(), X_OK) == 0) {
            return sibling;
        }
        return std::string("sys");
    }();
    return resolved;
}

// ---------------------------------------------------------------------------
// Process execution
// ---------------------------------------------------------------------------

struct Result {
    int status = -1;
    std::string output;
    bool ok() const { return status == 0; }
};

Result runCommand(const std::vector<std::string> &arguments)
{
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        return {};
    }

    const pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return {};
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);

        std::vector<char *> argv;
        argv.reserve(arguments.size() + 1);
        for (const std::string &argument : arguments) {
            argv.push_back(const_cast<char *>(argument.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    std::string output;
    char buffer[4096];
    for (;;) {
        const ssize_t count = read(pipefd[0], buffer, sizeof(buffer));
        if (count > 0) {
            output.append(buffer, static_cast<size_t>(count));
        } else if (count == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(pipefd[0]);

    int waitStatus = 0;
    while (waitpid(pid, &waitStatus, 0) < 0 && errno == EINTR) {
    }
    int status = -1;
    if (WIFEXITED(waitStatus)) {
        status = WEXITSTATUS(waitStatus);
    } else if (WIFSIGNALED(waitStatus)) {
        status = 128 + WTERMSIG(waitStatus);
    }
    return {status, output};
}

Result runSys(const std::vector<std::string> &arguments)
{
    std::vector<std::string> command{sysExecutable()};
    command.insert(command.end(), arguments.begin(), arguments.end());
    return runCommand(command);
}

// Run an interactive command with the TUI temporarily removed from the
// terminal. Used for commands that may prompt (nmcli --ask).
int runInteractive(const std::vector<std::string> &arguments)
{
    def_prog_mode();
    endwin();
    std::fflush(stdout);
    std::fflush(stderr);

    const pid_t pid = fork();
    if (pid == 0) {
        std::vector<char *> argv;
        argv.reserve(arguments.size() + 1);
        for (const std::string &argument : arguments) {
            argv.push_back(const_cast<char *>(argument.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }

    int waitStatus = 0;
    while (waitpid(pid, &waitStatus, 0) < 0 && errno == EINTR) {
    }
    reset_prog_mode();
    refresh();

    if (WIFEXITED(waitStatus)) {
        return WEXITSTATUS(waitStatus);
    }
    if (WIFSIGNALED(waitStatus)) {
        return 128 + WTERMSIG(waitStatus);
    }
    return -1;
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct AudioDevice {
    std::string name;
    std::string description;
};

struct AudioState {
    bool available = false;
    int volume = 0;
    bool muted = false;
    int micVolume = 0;
    bool micMuted = false;
    std::string sinkName;
    std::string sinkDescription;
    std::string sourceName;
    std::string sourceDescription;
    std::vector<AudioDevice> sinks;
    std::vector<AudioDevice> sources;
};

struct BrightnessState {
    bool displayAvailable = false;
    int displayPercent = 0;
    std::string displayDevice;
    bool keyboardAvailable = false;
    int keyboardPercent = 0;
    std::string keyboardDevice;
};

struct LockState {
    std::string idleMode;
    bool configFound = false;
    bool lockListener = false;
    int lockTimeoutSeconds = 0;
    bool lockOnSuspend = false;
};

struct NetworkState {
    bool available = false;
    bool wifiEnabled = false;
    bool connected = false;
    std::string device;
    std::string connection;
    std::string ssid;
    std::string address;
};

struct AppState {
    AudioState audio;
    BrightnessState brightness;
    std::string powerProfile;
    bool powerAvailable = false;
    LockState lock;
    NetworkState network;
};

bool parseVolume(const std::string &output, int *percent, bool *muted)
{
    const auto position = output.find("Volume:");
    if (position == std::string::npos) {
        return false;
    }
    const double value = std::strtod(output.c_str() + position + 7, nullptr);
    if (percent != nullptr) {
        *percent = static_cast<int>(std::lround(value * 100.0));
    }
    if (muted != nullptr) {
        *muted = output.find("[MUTED]") != std::string::npos;
    }
    return true;
}

std::string describeDevice(const std::vector<AudioDevice> &devices, const std::string &name)
{
    for (const AudioDevice &device : devices) {
        if (device.name == name) {
            return device.description;
        }
    }
    return name;
}

std::vector<AudioDevice> parseAudioDevices(const std::string &output)
{
    std::vector<AudioDevice> devices;
    for (const std::string &line : splitLines(output)) {
        const std::vector<std::string> fields = split(line, '\t');
        if (fields.size() < 2 || trim(fields[0]) == "ID") {
            continue;
        }
        AudioDevice device{fields[1], fields.size() >= 3 ? fields[2] : fields[1]};
        for (size_t index = 3; index < fields.size(); ++index) {
            device.description += "\t" + fields[index];
        }
        if (!device.name.empty()) {
            devices.push_back(device);
        }
    }
    return devices;
}

std::vector<AudioDevice> parseShortPactl(const std::string &output)
{
    std::vector<AudioDevice> devices;
    for (const std::string &line : splitLines(output)) {
        const std::vector<std::string> fields = split(line, '\t');
        if (fields.size() >= 2 && !fields[1].empty()) {
            devices.push_back({fields[1], fields[1]});
        }
    }
    return devices;
}

void refreshAudio(AppState &state)
{
    state.audio = {};

    const Result sink = runCommand({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"});
    if (sink.ok()) {
        state.audio.available = true;
        parseVolume(sink.output, &state.audio.volume, &state.audio.muted);
    }
    const Result source = runCommand({"wpctl", "get-volume", "@DEFAULT_AUDIO_SOURCE@"});
    if (source.ok()) {
        state.audio.available = true;
        parseVolume(source.output, &state.audio.micVolume, &state.audio.micMuted);
    }

    Result sinks = runSys({"audio", "output", "list"});
    if (sinks.ok()) {
        state.audio.sinks = parseAudioDevices(sinks.output);
    } else {
        const Result fallback = runCommand({"pactl", "list", "short", "sinks"});
        if (fallback.ok()) {
            state.audio.sinks = parseShortPactl(fallback.output);
        }
    }
    Result sources = runSys({"audio", "input", "list"});
    if (sources.ok()) {
        state.audio.sources = parseAudioDevices(sources.output);
    } else {
        const Result fallback = runCommand({"pactl", "list", "short", "sources"});
        if (fallback.ok()) {
            state.audio.sources = parseShortPactl(fallback.output);
        }
    }

    const Result defaultSink = runCommand({"pactl", "get-default-sink"});
    if (defaultSink.ok()) {
        state.audio.sinkName = trim(defaultSink.output);
        state.audio.sinkDescription = describeDevice(state.audio.sinks, state.audio.sinkName);
    }
    const Result defaultSource = runCommand({"pactl", "get-default-source"});
    if (defaultSource.ok()) {
        state.audio.sourceName = trim(defaultSource.output);
        state.audio.sourceDescription = describeDevice(state.audio.sources, state.audio.sourceName);
    }
}

bool parseBrightness(const std::string &output, int *percent, std::string *device)
{
    const std::vector<std::string> lines = splitLines(output);
    if (lines.empty()) {
        return false;
    }
    const std::vector<std::string> fields = split(lines.front(), ',');
    if (fields.size() < 4) {
        return false;
    }
    if (device != nullptr) {
        *device = fields[0];
    }
    std::string value = trim(fields[3]);
    if (!value.empty() && value.back() == '%') {
        value.pop_back();
    }
    if (percent != nullptr) {
        *percent = std::clamp(std::atoi(value.c_str()), 0, 100);
    }
    return true;
}

std::string findKeyboardBacklight()
{
    const Result listing = runCommand({"brightnessctl", "--list"});
    if (!listing.ok()) {
        return {};
    }
    for (const std::string &line : splitLines(listing.output)) {
        const auto marker = line.find("kbd_backlight");
        if (marker == std::string::npos) {
            continue;
        }
        const auto start = line.find("Device '");
        if (start == std::string::npos) {
            continue;
        }
        const auto end = line.find('\'', start + 8);
        if (end == std::string::npos) {
            continue;
        }
        return line.substr(start + 8, end - (start + 8));
    }
    return {};
}

void refreshBrightness(AppState &state)
{
    state.brightness = {};

    const Result display = runCommand({"brightnessctl", "-m", "--class=backlight", "info"});
    if (display.ok()) {
        int percent = 0;
        std::string device;
        if (parseBrightness(display.output, &percent, &device)) {
            state.brightness.displayAvailable = true;
            state.brightness.displayPercent = percent;
            state.brightness.displayDevice = device;
        }
    }

    const std::string keyboardDevice = findKeyboardBacklight();
    if (!keyboardDevice.empty()) {
        const Result keyboard = runCommand(
            {"brightnessctl", "-m", "--device=" + keyboardDevice, "info"});
        int percent = 0;
        std::string device;
        if (keyboard.ok() && parseBrightness(keyboard.output, &percent, &device)) {
            state.brightness.keyboardAvailable = true;
            state.brightness.keyboardPercent = percent;
            state.brightness.keyboardDevice = device;
        }
    }
}

void refreshPower(AppState &state)
{
    const Result result = runSys({"power", "status"});
    state.powerAvailable = result.ok();
    state.powerProfile = result.ok() ? trim(result.output) : std::string();
}

bool findLockTimeoutInLines(const std::vector<std::string> &lines, int *timeoutSeconds,
                            int *timeoutLine)
{
    bool inListener = false;
    int depth = 0;
    int blockStart = -1;
    for (size_t index = 0; index < lines.size(); ++index) {
        const std::string text = trim(lines[index]);
        if (!inListener) {
            if (text.rfind("listener", 0) == 0 && text.find('{') != std::string::npos) {
                inListener = true;
                depth = 0;
                blockStart = static_cast<int>(index);
                for (char character : text) {
                    if (character == '{') {
                        ++depth;
                    } else if (character == '}') {
                        --depth;
                    }
                }
            }
            continue;
        }

        for (char character : text) {
            if (character == '{') {
                ++depth;
            } else if (character == '}') {
                --depth;
            }
        }
        if (depth > 0) {
            continue;
        }

        // The listener just ended at index. Look for the screen-locking one.
        bool locks = false;
        bool displays = false;
        int candidateTimeout = -1;
        int candidateLine = -1;
        for (int lineIndex = blockStart; lineIndex <= static_cast<int>(index); ++lineIndex) {
            const std::string line = trim(lines[static_cast<size_t>(lineIndex)]);
            if (line.find("loginctl lock-session") != std::string::npos) {
                locks = true;
            }
            if (line.find("dpms") != std::string::npos) {
                displays = true;
            }
            if (line.rfind("timeout", 0) == 0) {
                const auto equals = line.find('=');
                if (equals != std::string::npos) {
                    candidateTimeout = std::atoi(trim(line.substr(equals + 1)).c_str());
                    candidateLine = lineIndex;
                }
            }
        }
        if (locks && !displays && candidateTimeout > 0) {
            if (timeoutSeconds != nullptr) {
                *timeoutSeconds = candidateTimeout;
            }
            if (timeoutLine != nullptr) {
                *timeoutLine = candidateLine;
            }
            return true;
        }
        inListener = false;
        blockStart = -1;
    }
    return false;
}

void refreshLock(AppState &state)
{
    state.lock = {};

    const Result idle = runSys({"idle", "status"});
    if (idle.ok()) {
        state.lock.idleMode = trim(idle.output);
    }

    const std::string path = configHome() + "/hypr/hypridle.conf";
    std::ifstream file(path);
    if (!file) {
        return;
    }
    state.lock.configFound = true;
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line)) {
        lines.push_back(line);
        if (line.find("before_sleep_cmd") != std::string::npos &&
            line.find("lock-session") != std::string::npos) {
            state.lock.lockOnSuspend = true;
        }
    }

    int timeout = 0;
    if (findLockTimeoutInLines(lines, &timeout, nullptr)) {
        state.lock.lockListener = true;
        state.lock.lockTimeoutSeconds = timeout;
    }
}

void refreshNetwork(AppState &state)
{
    state.network = {};

    const Result radio = runCommand({"nmcli", "-t", "-f", "WIFI", "general"});
    state.network.available = radio.ok() || radio.status != 127;
    if (radio.ok()) {
        state.network.wifiEnabled = trim(radio.output) == "enabled";
    }

    const Result devices = runCommand(
        {"nmcli", "-t", "-f", "DEVICE,TYPE,STATE", "device", "status"});
    if (!devices.ok()) {
        return;
    }

    std::string deviceState;
    for (const std::string &line : splitLines(devices.output)) {
        const std::vector<std::string> fields = split(line, ':');
        if (fields.size() >= 3 && fields[1] == "wifi") {
            state.network.device = fields[0];
            deviceState = fields[2];
            break;
        }
    }
    if (deviceState != "connected") {
        return;
    }

    state.network.connected = true;
    const Result connection = runCommand(
        {"nmcli", "-g", "GENERAL.CONNECTION", "device", "show", state.network.device});
    if (connection.ok()) {
        state.network.connection = trim(connection.output);
    }

    const Result wifi = runCommand({"nmcli", "-t", "--escape", "no", "-f", "IN-USE,SSID,SIGNAL",
                                    "device", "wifi", "list"});
    if (wifi.ok()) {
        for (const std::string &line : splitLines(wifi.output)) {
            if (line.rfind("*:", 0) != 0) {
                continue;
            }
            const auto lastColon = line.rfind(':');
            if (lastColon != std::string::npos && lastColon > 2) {
                state.network.ssid = line.substr(2, lastColon - 2);
            }
            break;
        }
    }
    if (state.network.ssid.empty()) {
        state.network.ssid = state.network.connection;
    }

    const Result address = runCommand(
        {"nmcli", "-g", "IP4.ADDRESS", "device", "show", state.network.device});
    if (address.ok()) {
        const std::vector<std::string> addresses = splitLines(address.output);
        if (!addresses.empty()) {
            state.network.address = trim(addresses.front());
        }
    }
}

void refreshCategory(AppState &state, int category);

// ---------------------------------------------------------------------------
// Rows and navigation
// ---------------------------------------------------------------------------

enum class Category { Audio = 0, Brightness, Power, Locking, Display, Network, Count };
constexpr int kCategoryCount = static_cast<int>(Category::Count);
const char *const kCategoryNames[kCategoryCount] = {
    "Audio", "Brightness", "Power", "Locking", "Display", "Network",
};

namespace AudioRow {
enum { Volume, OutputMute, MicMute, OutputDevice, InputDevice };
}
namespace BrightnessRow {
enum { Display, Keyboard };
}
namespace PowerRow {
enum { Performance, Balanced, PowerSaver };
}
namespace LockRow {
enum { KeepAwake, LockNow, AutoLock, LockOnSuspend, Suspend, Hibernate, Logout, Reboot, Shutdown };
}
namespace DisplayRow {
enum { Internal, External, Extend, Mirror, Details };
}
namespace NetworkRow {
enum { Radio, Current, Connect, Disconnect, Details };
}

struct Row {
    enum class Type { Action, Toggle, Slider, Choice, Info };
    std::string label;
    std::string value;
    Type type = Type::Action;
    bool enabled = true;
    bool on = false;
    bool marked = false;
    bool destructive = false;
    int percent = 0;
    int step = 5;
};

std::string formatMinutes(int seconds)
{
    const int minutes = seconds / 60;
    if (minutes <= 0) {
        return "off";
    }
    return std::to_string(minutes) + " min";
}

std::vector<Row> audioRows(const AppState &state)
{
    Row volume{"Output volume", {}, Row::Type::Slider};
    volume.percent = state.audio.volume;
    volume.enabled = state.audio.available;

    Row outputMute{"Mute output", {}, Row::Type::Toggle};
    outputMute.on = state.audio.muted;
    outputMute.enabled = state.audio.available;

    Row micMute{"Mute microphone", {}, Row::Type::Toggle};
    micMute.on = state.audio.micMuted;
    micMute.enabled = state.audio.available;

    Row outputDevice{"Output device", {}, Row::Type::Choice};
    outputDevice.value = state.audio.sinkDescription.empty()
                             ? (state.audio.sinks.empty() ? "unavailable" : "automatic")
                             : state.audio.sinkDescription;
    outputDevice.enabled = !state.audio.sinks.empty() || state.audio.available;

    Row inputDevice{"Input device", {}, Row::Type::Choice};
    inputDevice.value = state.audio.sourceDescription.empty()
                            ? (state.audio.sources.empty() ? "unavailable" : "automatic")
                            : state.audio.sourceDescription;
    inputDevice.enabled = !state.audio.sources.empty() || state.audio.available;

    return {volume, outputMute, micMute, outputDevice, inputDevice};
}

std::vector<Row> brightnessRows(const AppState &state)
{
    Row display{"Display brightness", {}, Row::Type::Slider};
    display.percent = state.brightness.displayPercent;
    display.enabled = state.brightness.displayAvailable;

    Row keyboard{"Keyboard brightness", {}, Row::Type::Slider};
    keyboard.percent = state.brightness.keyboardPercent;
    keyboard.enabled = state.brightness.keyboardAvailable;
    keyboard.step = 10;

    return {display, keyboard};
}

std::vector<Row> powerRows(const AppState &state)
{
    Row performance{"Performance", {}, Row::Type::Action};
    performance.marked = state.powerProfile == "performance";
    performance.enabled = state.powerAvailable;

    Row balanced{"Balanced", {}, Row::Type::Action};
    balanced.marked = state.powerProfile == "balanced";
    balanced.enabled = state.powerAvailable;

    Row saver{"Power Saver", {}, Row::Type::Action};
    saver.marked = state.powerProfile == "power-saver";
    saver.enabled = state.powerAvailable;

    return {performance, balanced, saver};
}

std::vector<Row> lockRows(const AppState &state)
{
    Row keepAwake{"Keep awake", {}, Row::Type::Toggle};
    keepAwake.on = state.lock.idleMode == "keepawake";
    keepAwake.enabled = !state.lock.idleMode.empty();

    Row lockNow{"Lock now", "Enter", Row::Type::Action};

    Row autoLock{"Auto-lock after", {}, Row::Type::Choice};
    autoLock.value = state.lock.lockListener ? formatMinutes(state.lock.lockTimeoutSeconds)
                                             : "not configured";
    autoLock.enabled = state.lock.lockListener;

    Row lockOnSuspend{"Lock on suspend", state.lock.lockOnSuspend ? "on" : "off", Row::Type::Info};

    Row suspend{"Suspend", "Enter", Row::Type::Action};
    Row hibernate{"Hibernate", "Enter", Row::Type::Action};
    hibernate.destructive = true;

    Row logout{"Log out", "Enter", Row::Type::Action};
    logout.destructive = true;
    Row reboot{"Reboot", "Enter", Row::Type::Action};
    reboot.destructive = true;
    Row shutdown{"Shut down", "Enter", Row::Type::Action};
    shutdown.destructive = true;

    return {keepAwake, lockNow, autoLock, lockOnSuspend, suspend, hibernate, logout, reboot,
            shutdown};
}

std::vector<Row> displayRows()
{
    return {
        {"Internal only", "Enter", Row::Type::Action},
        {"External only", "Enter", Row::Type::Action},
        {"Extend", "Enter", Row::Type::Action},
        {"Mirror", "Enter", Row::Type::Action},
        {"Monitor details", "Enter", Row::Type::Info},
    };
}

std::vector<Row> networkRows(const AppState &state)
{
    Row radio{"Wi-Fi", {}, Row::Type::Toggle};
    radio.on = state.network.wifiEnabled;
    radio.enabled = state.network.available;

    Row current{"Current network", {}, Row::Type::Info};
    if (!state.network.available) {
        current.value = "unavailable";
    } else if (!state.network.wifiEnabled) {
        current.value = "Wi-Fi off";
    } else if (!state.network.connected) {
        current.value = "disconnected";
    } else {
        current.value = state.network.ssid;
        if (!state.network.address.empty()) {
            current.value += "  " + state.network.address;
        }
    }

    Row connect{"Connect to network...", "Enter", Row::Type::Action};
    connect.enabled = state.network.available && state.network.wifiEnabled;

    Row disconnect{"Disconnect", "Enter", Row::Type::Action};
    disconnect.enabled = state.network.connected;

    Row details{"Network details", "Enter", Row::Type::Info};

    return {radio, current, connect, disconnect, details};
}

std::vector<Row> rowsFor(const AppState &state, Category category)
{
    switch (category) {
    case Category::Audio:
        return audioRows(state);
    case Category::Brightness:
        return brightnessRows(state);
    case Category::Power:
        return powerRows(state);
    case Category::Locking:
        return lockRows(state);
    case Category::Display:
        return displayRows();
    case Category::Network:
        return networkRows(state);
    case Category::Count:
        break;
    }
    return {};
}

void refreshCategory(AppState &state, int category)
{
    switch (static_cast<Category>(category)) {
    case Category::Audio:
        refreshAudio(state);
        break;
    case Category::Brightness:
        refreshBrightness(state);
        break;
    case Category::Power:
        refreshPower(state);
        break;
    case Category::Locking:
        refreshLock(state);
        break;
    case Category::Display:
        break;
    case Category::Network:
        refreshNetwork(state);
        break;
    case Category::Count:
        break;
    }
}

// ---------------------------------------------------------------------------
// Configuration editing (hypridle lock timeout)
// ---------------------------------------------------------------------------

bool writeLockTimeout(int seconds)
{
    const std::string path = configHome() + "/hypr/hypridle.conf";
    std::ifstream input(path);
    if (!input) {
        return false;
    }
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(input, line)) {
        lines.push_back(line);
    }
    input.close();

    int timeoutLine = -1;
    if (!findLockTimeoutInLines(lines, nullptr, &timeoutLine) || timeoutLine < 0) {
        return false;
    }

    const std::string &old = lines[static_cast<size_t>(timeoutLine)];
    const auto first = old.find_first_not_of(" \t");
    const std::string indentation = first == std::string::npos ? std::string() : old.substr(0, first);
    lines[static_cast<size_t>(timeoutLine)] =
        indentation + "timeout = " + std::to_string(seconds);

    std::ofstream output(path, std::ios::trunc);
    if (!output) {
        return false;
    }
    for (const std::string &entry : lines) {
        output << entry << '\n';
    }
    return output.good();
}

void restartHypridle()
{
    const Result unit = runCommand({"systemctl", "--user", "is-active", "hypridle"});
    if (trim(unit.output) == "active") {
        runCommand({"systemctl", "--user", "restart", "hypridle"});
        return;
    }
    const Result running = runCommand({"pgrep", "-x", "hypridle"});
    if (!running.ok()) {
        return;
    }
    runCommand({"pkill", "-x", "hypridle"});
    usleep(250000);
    runCommand({"hyprctl", "dispatch", "exec", "hypridle"});
}

// ---------------------------------------------------------------------------
// Modal dialogs
// ---------------------------------------------------------------------------

int selectList(const std::string &title, const std::vector<std::string> &items, int initial,
               const std::string &emptyMessage = "Nothing to show")
{
    if (items.empty()) {
        return -1;
    }
    const int height = std::min(std::max(LINES - 4, 7), 20);
    const int width = std::min(std::max(COLS - 4, 30), 72);
    const int top = std::max(0, (LINES - height) / 2);
    const int left = std::max(0, (COLS - width) / 2);

    WINDOW *window = newwin(height, width, top, left);
    if (window == nullptr) {
        return -1;
    }
    keypad(window, TRUE);
    int selected = std::clamp(initial, 0, static_cast<int>(items.size()) - 1);
    int scroll = 0;
    const int visible = height - 4;

    for (;;) {
        werase(window);
        box(window, 0, 0);
        mvwaddnstr(window, 0, 2, (" " + title + " ").c_str(), width - 4);
        if (selected < scroll) {
            scroll = selected;
        }
        if (selected >= scroll + visible) {
            scroll = selected - visible + 1;
        }
        for (int index = scroll; index < static_cast<int>(items.size()) && index < scroll + visible;
             ++index) {
            if (index == selected) {
                wattron(window, A_REVERSE);
            }
            mvwaddnstr(window, 2 + (index - scroll), 2, items[static_cast<size_t>(index)].c_str(),
                       width - 4);
            if (index == selected) {
                wattroff(window, A_REVERSE);
            }
        }
        if (items.empty()) {
            mvwaddnstr(window, 2, 2, emptyMessage.c_str(), width - 4);
        }
        mvwaddnstr(window, height - 2, 2, "Enter select   Esc cancel", width - 4);
        wrefresh(window);

        const int key = wgetch(window);
        if (key == 27 || key == 'q' || key == 'Q') {
            delwin(window);
            touchwin(stdscr);
            return -1;
        }
        if (key == KEY_UP || key == 'k') {
            selected = (selected + static_cast<int>(items.size()) - 1) %
                       static_cast<int>(items.size());
        } else if (key == KEY_DOWN || key == 'j') {
            selected = (selected + 1) % static_cast<int>(items.size());
        } else if (key == KEY_PPAGE) {
            selected = std::max(0, selected - visible);
        } else if (key == KEY_NPAGE) {
            selected = std::min(static_cast<int>(items.size()) - 1, selected + visible);
        } else if (key == KEY_HOME) {
            selected = 0;
        } else if (key == KEY_END) {
            selected = static_cast<int>(items.size()) - 1;
        } else if (key == '\n' || key == '\r' || key == KEY_ENTER) {
            delwin(window);
            touchwin(stdscr);
            return selected;
        }
    }
}

void showText(const std::string &title, const std::string &text)
{
    std::vector<std::string> lines = splitLines(text);
    if (lines.empty()) {
        lines.push_back("(no output)");
    }
    const int height = std::min(std::max(LINES - 4, 7), 24);
    const int width = std::min(std::max(COLS - 4, 30), 100);
    const int top = std::max(0, (LINES - height) / 2);
    const int left = std::max(0, (COLS - width) / 2);

    WINDOW *window = newwin(height, width, top, left);
    if (window == nullptr) {
        return;
    }
    keypad(window, TRUE);
    int scroll = 0;
    const int visible = height - 4;

    for (;;) {
        werase(window);
        box(window, 0, 0);
        mvwaddnstr(window, 0, 2, (" " + title + " ").c_str(), width - 4);
        for (int index = scroll;
             index < static_cast<int>(lines.size()) && index < scroll + visible; ++index) {
            mvwaddnstr(window, 2 + (index - scroll), 2,
                       lines[static_cast<size_t>(index)].c_str(), width - 4);
        }
        const std::string footer = "Up/Down scroll   PgUp/PgDn   Esc close";
        mvwaddnstr(window, height - 2, 2, footer.c_str(), width - 4);
        wrefresh(window);

        const int key = wgetch(window);
        if (key == 27 || key == 'q' || key == 'Q' || key == '\n' || key == '\r' ||
            key == KEY_ENTER) {
            delwin(window);
            touchwin(stdscr);
            return;
        }
        if (key == KEY_UP || key == 'k') {
            scroll = std::max(0, scroll - 1);
        } else if (key == KEY_DOWN || key == 'j') {
            scroll = std::min(std::max(0, static_cast<int>(lines.size()) - visible), scroll + 1);
        } else if (key == KEY_PPAGE) {
            scroll = std::max(0, scroll - visible);
        } else if (key == KEY_NPAGE) {
            scroll = std::min(std::max(0, static_cast<int>(lines.size()) - visible),
                              scroll + visible);
        } else if (key == KEY_HOME) {
            scroll = 0;
        } else if (key == KEY_END) {
            scroll = std::max(0, static_cast<int>(lines.size()) - visible);
        }
    }
}

bool confirm(const std::string &title, const std::string &question)
{
    const int height = 7;
    const int width = std::min(std::max(COLS - 4, 40), 70);
    const int top = std::max(0, (LINES - height) / 2);
    const int left = std::max(0, (COLS - width) / 2);

    WINDOW *window = newwin(height, width, top, left);
    if (window == nullptr) {
        return false;
    }
    keypad(window, TRUE);
    for (;;) {
        werase(window);
        box(window, 0, 0);
        mvwaddnstr(window, 0, 2, (" " + title + " ").c_str(), width - 4);
        mvwaddnstr(window, 2, 2, question.c_str(), width - 4);
        mvwaddnstr(window, 4, 2, "y = yes     n / Esc = no", width - 4);
        wrefresh(window);

        const int key = wgetch(window);
        if (key == 'y' || key == 'Y') {
            delwin(window);
            touchwin(stdscr);
            return true;
        }
        if (key == 'n' || key == 'N' || key == 27 || key == '\n' || key == '\r' ||
            key == KEY_ENTER || key == 'q') {
            delwin(window);
            touchwin(stdscr);
            return false;
        }
    }
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

std::string makeBar(int percent, int width)
{
    const int filled = std::clamp(percent, 0, 100) * width / 100;
    std::string bar = "[";
    bar.append(static_cast<size_t>(filled), '#');
    bar.append(static_cast<size_t>(width - filled), '-');
    bar += ']';
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), " %3d%%", std::clamp(percent, 0, 100));
    bar += buffer;
    return bar;
}

std::string rowValue(const Row &row)
{
    switch (row.type) {
    case Row::Type::Slider:
        return makeBar(row.percent, 18);
    case Row::Type::Toggle:
        return row.on ? "on" : "off";
    case Row::Type::Choice:
    case Row::Type::Info:
        return row.value;
    case Row::Type::Action:
        return row.value.empty() ? "->" : row.value;
    }
    return {};
}

struct Palette {
    short accent = 0;
    short error = 0;
    short warning = 0;
};

class SettingsApp {
public:
    SettingsApp()
    {
        std::fill(std::begin(m_selected), std::end(m_selected), 0);
    }

    void run();
    void dump();

private:
    Category m_category = Category::Audio;
    int m_selected[kCategoryCount];
    AppState m_state;
    std::string m_message;
    bool m_messageIsError = false;
    bool m_running = true;
    Palette m_palette;

    std::vector<Row> rows() const { return rowsFor(m_state, m_category); }
    void reload();
    void setMessage(std::string message, bool error = false);
    void draw();
    void drawFrame();
    void handleKey(int key);
    void nextCategory(int direction);
    void activate();
    void adjust(int direction);
    void chooseAudioDevice(bool output);
    void setAudioVolume(int percent);
    void toggleAudioMute(bool microphone);
    void setBrightness(bool keyboard, int percent);
    void setPowerProfile(const std::string &profile);
    void adjustLockTimeout(int direction);
    void connectWifi();
    void disconnectWifi();
    void runDisplayPreset(int index);
    void showDisplayDetails();
    void showNetworkDetails();
    int visibleRows() const;
};

int SettingsApp::visibleRows() const
{
    return std::max(1, LINES - 6);
}

void SettingsApp::reload()
{
    refreshCategory(m_state, static_cast<int>(m_category));
    const int count = static_cast<int>(rows().size());
    m_selected[static_cast<int>(m_category)] =
        std::clamp(m_selected[static_cast<int>(m_category)], 0, std::max(0, count - 1));
}

void SettingsApp::setMessage(std::string message, bool error)
{
    m_message = std::move(message);
    m_messageIsError = error;
}

void SettingsApp::drawFrame()
{
    erase();

    if (COLS < 50 || LINES < 12) {
        mvaddnstr(0, 0, "Terminal too small; need at least 50x12. Press q to quit.", COLS);
        refresh();
        return;
    }

    const int sidebarWidth = 18;
    const int contentLeft = sidebarWidth + 2;
    const int contentWidth = COLS - contentLeft - 1;

    attron(A_BOLD);
    mvaddnstr(0, 1, "sys settings", COLS - 2);
    attroff(A_BOLD);
    mvhline(1, 0, ACS_HLINE, COLS);

    for (int index = 0; index < kCategoryCount; ++index) {
        const bool selected = index == static_cast<int>(m_category);
        if (selected) {
            attron(A_REVERSE);
        }
        mvprintw(3 + index, 1, " %-*s ", sidebarWidth - 3, kCategoryNames[index]);
        if (selected) {
            attroff(A_REVERSE);
        }
    }
    mvvline(2, sidebarWidth, ACS_VLINE, LINES - 4);

    attron(A_BOLD);
    mvaddnstr(2, contentLeft, kCategoryNames[static_cast<int>(m_category)], contentWidth);
    attroff(A_BOLD);

    const std::vector<Row> currentRows = rows();
    const int selectedIndex = m_selected[static_cast<int>(m_category)];
    const int visible = visibleRows();
    int scroll = 0;
    if (selectedIndex >= visible) {
        scroll = selectedIndex - visible + 1;
    }

    for (int index = scroll; index < static_cast<int>(currentRows.size()) && index < scroll + visible;
         ++index) {
        const Row &row = currentRows[static_cast<size_t>(index)];
        const int y = 3 + (index - scroll);
        const bool selected = index == selectedIndex;

        if (selected) {
            mvhline(y, contentLeft, ' ', COLS - contentLeft);
            attron(A_REVERSE);
        }
        if (!row.enabled) {
            attron(A_DIM);
        }

        std::string label;
        if (row.marked) {
            label = "* ";
        } else {
            label = "  ";
        }
        label += row.label;

        const std::string value = rowValue(row);
        const int valueWidth = static_cast<int>(value.size());
        int valueLeft = COLS - 1 - valueWidth;
        const int minimumLeft = contentLeft + std::min(static_cast<int>(label.size()) + 2,
                                                       std::max(8, contentWidth / 2));
        if (valueLeft < minimumLeft) {
            valueLeft = minimumLeft;
        }
        const int labelWidth = std::max(0, valueLeft - contentLeft - 1);

        mvaddnstr(y, contentLeft, label.c_str(), labelWidth);
        if (row.destructive && m_palette.warning != 0 && !selected) {
            attron(COLOR_PAIR(m_palette.warning));
        }
        mvaddnstr(y, valueLeft, value.c_str(),
                  std::max(0, COLS - 1 - valueLeft));
        if (row.destructive && m_palette.warning != 0 && !selected) {
            attroff(COLOR_PAIR(m_palette.warning));
        }

        if (!row.enabled) {
            attroff(A_DIM);
        }
        if (selected) {
            attroff(A_REVERSE);
        }
    }

    mvhline(LINES - 3, 0, ACS_HLINE, COLS);
    attron(A_DIM);
    mvaddnstr(LINES - 2, 1,
              "Up/Down move  Left/Right change  Enter select  Tab section  1-6 jump  r refresh  q quit",
              COLS - 2);
    attroff(A_DIM);

    if (!m_message.empty()) {
        if (m_messageIsError && m_palette.error != 0) {
            attron(COLOR_PAIR(m_palette.error));
        } else if (m_palette.accent != 0) {
            attron(COLOR_PAIR(m_palette.accent));
        }
        mvaddnstr(LINES - 1, 1, m_message.c_str(), COLS - 2);
        if (m_messageIsError && m_palette.error != 0) {
            attroff(COLOR_PAIR(m_palette.error));
        } else if (m_palette.accent != 0) {
            attroff(COLOR_PAIR(m_palette.accent));
        }
    }

    refresh();
}

void SettingsApp::nextCategory(int direction)
{
    int index = static_cast<int>(m_category);
    index = (index + direction + kCategoryCount) % kCategoryCount;
    m_category = static_cast<Category>(index);
    m_message.clear();
    reload();
}

void SettingsApp::setAudioVolume(int percent)
{
    percent = std::clamp(percent, 0, 100);
    const Result result = runSys({"audio", "volume", std::to_string(percent)});
    if (!result.ok()) {
        setMessage("Could not set volume: " + trim(result.output), true);
        return;
    }
    m_state.audio.volume = percent;
}

void SettingsApp::toggleAudioMute(bool microphone)
{
    bool muted = microphone ? m_state.audio.micMuted : m_state.audio.muted;
    const char *action = nullptr;
    if (microphone) {
        action = muted ? "unmute" : "mute";
    } else {
        action = muted ? "undeafen" : "deafen";
    }
    const Result result = runSys({"audio", action});
    if (!result.ok()) {
        setMessage(std::string("Could not change mute state: ") + trim(result.output), true);
        return;
    }
    refreshAudio(m_state);
}

void SettingsApp::setBrightness(bool keyboard, int percent)
{
    percent = std::clamp(percent, 0, 100);
    const Result result = keyboard
                              ? runSys({"brightness", "keyboard", "set",
                                        std::to_string(percent) + "%"})
                              : runSys({"brightness", "set", std::to_string(percent) + "%"});
    if (!result.ok()) {
        setMessage("Could not set brightness: " + trim(result.output), true);
        return;
    }
    refreshBrightness(m_state);
}

void SettingsApp::setPowerProfile(const std::string &profile)
{
    const Result result = runSys({"power", profile});
    if (!result.ok()) {
        setMessage("Could not set power profile: " + trim(result.output), true);
        return;
    }
    refreshPower(m_state);
    setMessage("Power profile: " + profile);
}

void SettingsApp::adjustLockTimeout(int direction)
{
    static const int minutes[] = {1, 2, 3, 5, 10, 15, 20, 30, 45, 60};
    const int count = static_cast<int>(sizeof(minutes) / sizeof(minutes[0]));
    const int current = m_state.lock.lockTimeoutSeconds / 60;
    int position = 0;
    for (int index = 0; index < count; ++index) {
        if (minutes[index] <= current) {
            position = index;
        }
    }
    position = std::clamp(position + direction, 0, count - 1);
    const int seconds = minutes[position] * 60;
    if (!writeLockTimeout(seconds)) {
        setMessage("Could not update the hypridle lock timeout", true);
        return;
    }
    restartHypridle();
    refreshLock(m_state);
    setMessage("Auto-lock set to " + std::to_string(minutes[position]) + " min");
}

void SettingsApp::chooseAudioDevice(bool output)
{
    const std::vector<AudioDevice> &devices = output ? m_state.audio.sinks : m_state.audio.sources;
    std::vector<std::string> labels;
    labels.push_back("Automatic (WirePlumber priorities)");
    for (const AudioDevice &device : devices) {
        labels.push_back(device.description + "  [" + device.name + "]");
    }

    const std::string currentName = output ? m_state.audio.sinkName : m_state.audio.sourceName;
    int initial = 0;
    for (size_t index = 0; index < devices.size(); ++index) {
        if (devices[index].name == currentName) {
            initial = static_cast<int>(index) + 1;
            break;
        }
    }

    const int choice = selectList(output ? "Select output device" : "Select input device", labels,
                                  initial);
    if (choice < 0) {
        return;
    }

    std::vector<std::string> arguments{"audio", output ? "output" : "input"};
    if (choice == 0) {
        arguments.push_back("auto");
    } else {
        arguments.push_back(devices[static_cast<size_t>(choice - 1)].name);
    }
    const Result result = runSys(arguments);
    if (!result.ok()) {
        setMessage("Could not select device: " + trim(result.output), true);
        return;
    }
    refreshAudio(m_state);
    setMessage(choice == 0 ? "Using automatic device selection" : "Audio device selected");
}

void SettingsApp::runDisplayPreset(int index)
{
    static const char *const modes[] = {"internal", "external", "extend", "mirror"};
    const Result result = runSys({"display", modes[index]});
    if (!result.ok()) {
        setMessage("Display change failed: " + trim(result.output), true);
        return;
    }
    setMessage(std::string("Display mode: ") + modes[index]);
}

void SettingsApp::showDisplayDetails()
{
    const Result result = runSys({"display", "status"});
    if (!result.ok() && result.output.empty()) {
        setMessage("Hyprland monitor status is unavailable", true);
        return;
    }
    showText("Monitors", result.output);
}

void SettingsApp::showNetworkDetails()
{
    const Result result = runSys({"net", "status"});
    if (!result.ok() && result.output.empty()) {
        setMessage("NetworkManager status is unavailable", true);
        return;
    }
    showText("Network details", result.output);
}

void SettingsApp::connectWifi()
{
    setMessage("Scanning for Wi-Fi networks...");
    drawFrame();

    const Result result = runCommand({"nmcli", "-t", "--escape", "no", "-f",
                                      "IN-USE,SSID,SIGNAL,SECURITY", "device", "wifi", "list",
                                      "--rescan", "yes"});
    if (!result.ok()) {
        setMessage("Wi-Fi scan failed: " + trim(result.output), true);
        return;
    }

    struct Network {
        std::string ssid;
        int signal = 0;
        std::string security;
        bool active = false;
    };
    std::vector<Network> networks;
    for (const std::string &line : splitLines(result.output)) {
        if (line.size() < 4 || line[0] == ':') {
            continue;
        }
        const bool active = line[0] == '*';
        const std::string rest = line.substr(2);
        const auto securityColon = rest.rfind(':');
        if (securityColon == std::string::npos) {
            continue;
        }
        const auto signalColon = rest.rfind(':', securityColon - 1);
        if (signalColon == std::string::npos) {
            continue;
        }
        const std::string ssid = rest.substr(0, signalColon);
        if (ssid.empty()) {
            continue;
        }
        const int signal = std::atoi(rest.substr(signalColon + 1,
                                                 securityColon - signalColon - 1).c_str());
        const std::string security = rest.substr(securityColon + 1);

        auto existing = std::find_if(networks.begin(), networks.end(),
                                     [&](const Network &network) { return network.ssid == ssid; });
        if (existing == networks.end()) {
            networks.push_back({ssid, signal, security, active});
        } else if (signal > existing->signal) {
            existing->signal = signal;
            existing->security = security;
            existing->active = existing->active || active;
        }
    }

    if (networks.empty()) {
        setMessage("No Wi-Fi networks found", true);
        return;
    }

    std::sort(networks.begin(), networks.end(), [](const Network &left, const Network &right) {
        return left.signal > right.signal;
    });

    std::vector<std::string> labels;
    int initial = 0;
    for (size_t index = 0; index < networks.size(); ++index) {
        const Network &network = networks[index];
        std::string label = network.ssid;
        label += "  (" + std::to_string(network.signal) + "%)";
        if (!network.security.empty() && network.security != "--") {
            label += "  " + network.security;
        }
        if (network.active) {
            label += "  [connected]";
            initial = static_cast<int>(index);
        }
        labels.push_back(label);
    }

    const int choice = selectList("Wi-Fi networks", labels, initial);
    if (choice < 0) {
        return;
    }
    const std::string &ssid = networks[static_cast<size_t>(choice)].ssid;
    setMessage("Connecting to " + ssid + "...");
    drawFrame();

    const int status = runInteractive({sysExecutable(), "net", "connect", ssid});
    if (status != 0) {
        setMessage("Could not connect to " + ssid, true);
        return;
    }
    refreshNetwork(m_state);
    setMessage("Connected to " + ssid);
}

void SettingsApp::disconnectWifi()
{
    if (!m_state.network.connected) {
        return;
    }
    const std::string target =
        m_state.network.ssid.empty() ? m_state.network.connection : m_state.network.ssid;
    if (!confirm("Disconnect", "Disconnect from " + target + "?")) {
        return;
    }
    const Result result = runSys({"net", "disconnect", target});
    if (!result.ok()) {
        setMessage("Disconnect failed: " + trim(result.output), true);
        return;
    }
    refreshNetwork(m_state);
    setMessage("Disconnected from " + target);
}

void SettingsApp::activate()
{
    const std::vector<Row> currentRows = rows();
    const int index = m_selected[static_cast<int>(m_category)];
    if (index < 0 || index >= static_cast<int>(currentRows.size())) {
        return;
    }
    const Row &row = currentRows[static_cast<size_t>(index)];
    if (!row.enabled) {
        setMessage("This setting is unavailable on this system", true);
        return;
    }

    switch (m_category) {
    case Category::Audio:
        switch (index) {
        case AudioRow::Volume:
            setAudioVolume(m_state.audio.volume + row.step);
            setMessage("Output volume: " + std::to_string(m_state.audio.volume) + "%");
            break;
        case AudioRow::OutputMute:
            toggleAudioMute(false);
            setMessage(m_state.audio.muted ? "Output muted" : "Output unmuted");
            break;
        case AudioRow::MicMute:
            toggleAudioMute(true);
            setMessage(m_state.audio.micMuted ? "Microphone muted" : "Microphone unmuted");
            break;
        case AudioRow::OutputDevice:
            chooseAudioDevice(true);
            break;
        case AudioRow::InputDevice:
            chooseAudioDevice(false);
            break;
        default:
            break;
        }
        break;

    case Category::Brightness:
        if (index == BrightnessRow::Display) {
            setBrightness(false, m_state.brightness.displayPercent + row.step);
            setMessage("Display brightness: " + std::to_string(m_state.brightness.displayPercent) +
                       "%");
        } else if (index == BrightnessRow::Keyboard) {
            setBrightness(true, m_state.brightness.keyboardPercent + row.step);
            setMessage("Keyboard brightness: " +
                       std::to_string(m_state.brightness.keyboardPercent) + "%");
        }
        break;

    case Category::Power:
        if (index == PowerRow::Performance) {
            setPowerProfile("performance");
        } else if (index == PowerRow::Balanced) {
            setPowerProfile("balanced");
        } else if (index == PowerRow::PowerSaver) {
            setPowerProfile("power-saver");
        }
        break;

    case Category::Locking:
        switch (index) {
        case LockRow::KeepAwake: {
            const bool keepAwake = m_state.lock.idleMode == "keepawake";
            const Result result = runSys({"idle", keepAwake ? "allowidle" : "keepawake"});
            if (!result.ok()) {
                setMessage("Could not change idle inhibition", true);
            } else {
                refreshLock(m_state);
                setMessage(keepAwake ? "Idle inhibition off" : "Keeping the session awake");
            }
            break;
        }
        case LockRow::LockNow:
            if (!runSys({"lock"}).ok()) {
                setMessage("Could not start the lock screen", true);
            } else {
                refreshLock(m_state);
                setMessage("Session unlocked");
            }
            break;
        case LockRow::AutoLock:
            adjustLockTimeout(1);
            break;
        case LockRow::Suspend:
            runSys({"suspend"});
            refreshLock(m_state);
            break;
        case LockRow::Hibernate:
            if (confirm("Hibernate", "Hibernate the computer now?")) {
                runSys({"hibernate"});
                refreshLock(m_state);
            }
            break;
        case LockRow::Logout:
            if (confirm("Log out", "Log out of the current session?")) {
                runSys({"logout"});
            }
            break;
        case LockRow::Reboot:
            if (confirm("Reboot", "Reboot the computer now?")) {
                runSys({"reboot"});
            }
            break;
        case LockRow::Shutdown:
            if (confirm("Shut down", "Shut down the computer now?")) {
                runSys({"shutdown"});
            }
            break;
        default:
            break;
        }
        break;

    case Category::Display:
        if (index >= DisplayRow::Internal && index <= DisplayRow::Mirror) {
            runDisplayPreset(index);
        } else if (index == DisplayRow::Details) {
            showDisplayDetails();
        }
        break;

    case Category::Network:
        switch (index) {
        case NetworkRow::Radio: {
            const bool enable = !m_state.network.wifiEnabled;
            const Result result = runSys({"net", "wifi", enable ? "on" : "off"});
            if (!result.ok()) {
                setMessage("Could not change Wi-Fi radio", true);
            } else {
                refreshNetwork(m_state);
                setMessage(enable ? "Wi-Fi enabled" : "Wi-Fi disabled");
            }
            break;
        }
        case NetworkRow::Current:
            showNetworkDetails();
            break;
        case NetworkRow::Connect:
            connectWifi();
            break;
        case NetworkRow::Disconnect:
            disconnectWifi();
            break;
        case NetworkRow::Details:
            showNetworkDetails();
            break;
        default:
            break;
        }
        break;

    case Category::Count:
        break;
    }
}

void SettingsApp::adjust(int direction)
{
    const std::vector<Row> currentRows = rows();
    const int index = m_selected[static_cast<int>(m_category)];
    if (index < 0 || index >= static_cast<int>(currentRows.size())) {
        return;
    }
    const Row &row = currentRows[static_cast<size_t>(index)];
    if (!row.enabled) {
        return;
    }

    switch (m_category) {
    case Category::Audio:
        if (index == AudioRow::Volume) {
            setAudioVolume(m_state.audio.volume + direction * row.step);
            setMessage("Output volume: " + std::to_string(m_state.audio.volume) + "%");
        } else if (index == AudioRow::OutputMute) {
            toggleAudioMute(false);
        } else if (index == AudioRow::MicMute) {
            toggleAudioMute(true);
        }
        break;

    case Category::Brightness:
        if (index == BrightnessRow::Display) {
            setBrightness(false, m_state.brightness.displayPercent + direction * row.step);
        } else if (index == BrightnessRow::Keyboard) {
            setBrightness(true, m_state.brightness.keyboardPercent + direction * row.step);
        }
        break;

    case Category::Power: {
        int next = index + direction;
        if (next < 0 || next >= 3) {
            return;
        }
        static const char *const profiles[] = {"performance", "balanced", "power-saver"};
        setPowerProfile(profiles[next]);
        break;
    }

    case Category::Locking:
        if (index == LockRow::KeepAwake) {
            const bool keepAwake = m_state.lock.idleMode == "keepawake";
            const Result result = runSys({"idle", keepAwake ? "allowidle" : "keepawake"});
            if (result.ok()) {
                refreshLock(m_state);
                setMessage(keepAwake ? "Idle inhibition off" : "Keeping the session awake");
            }
        } else if (index == LockRow::AutoLock) {
            adjustLockTimeout(direction);
        }
        break;

    case Category::Network:
        if (index == NetworkRow::Radio) {
            const bool enable = !m_state.network.wifiEnabled;
            const Result result = runSys({"net", "wifi", enable ? "on" : "off"});
            if (result.ok()) {
                refreshNetwork(m_state);
            }
        }
        break;

    case Category::Display:
    case Category::Count:
        break;
    }
}

void SettingsApp::handleKey(int key)
{
    const std::vector<Row> currentRows = rows();
    int &selected = m_selected[static_cast<int>(m_category)];
    const int count = static_cast<int>(currentRows.size());

    switch (key) {
    case 'q':
    case 'Q':
        m_running = false;
        break;
    case KEY_UP:
    case 'k':
        if (selected > 0) {
            --selected;
        }
        break;
    case KEY_DOWN:
    case 'j':
        if (selected + 1 < count) {
            ++selected;
        }
        break;
    case KEY_LEFT:
    case 'h':
        adjust(-1);
        break;
    case KEY_RIGHT:
    case 'l':
        adjust(1);
        break;
    case '\t':
        nextCategory(1);
        break;
    case KEY_BTAB:
        nextCategory(-1);
        break;
    case '\n':
    case '\r':
    case KEY_ENTER:
    case ' ':
        activate();
        break;
    case 'r':
    case 'R':
        reload();
        m_message = "Refreshed";
        m_messageIsError = false;
        break;
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6': {
        const int index = key - '1';
        if (index >= 0 && index < kCategoryCount) {
            m_category = static_cast<Category>(index);
            m_message.clear();
            reload();
        }
        break;
    }
    case KEY_RESIZE:
        break;
    default:
        break;
    }
}

void SettingsApp::run()
{
    setlocale(LC_ALL, "");
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);

    if (has_colors()) {
        start_color();
        use_default_colors();
        if (init_pair(1, COLOR_CYAN, -1) == OK) {
            m_palette.accent = 1;
        }
        if (init_pair(2, COLOR_RED, -1) == OK) {
            m_palette.error = 2;
        }
        if (init_pair(3, COLOR_YELLOW, -1) == OK) {
            m_palette.warning = 3;
        }
    }

    reload();
    while (m_running) {
        drawFrame();
        handleKey(getch());
    }
    endwin();
}

void SettingsApp::dump()
{
    for (int category = 0; category < kCategoryCount; ++category) {
        refreshCategory(m_state, category);
        std::printf("[%s]\n", kCategoryNames[category]);
        for (const Row &row : rowsFor(m_state, static_cast<Category>(category))) {
            std::printf("%s%s = %s%s\n", row.marked ? "* " : "", row.label.c_str(),
                        rowValue(row).c_str(), row.enabled ? "" : " (unavailable)");
        }
        std::printf("\n");
    }
}

void printUsage()
{
    std::printf(
        "Usage: sys-settings [OPTION]\n"
        "\n"
        "Terminal settings UI for audio, brightness, power, locking, display and\n"
        "network. It only needs ncurses and the sys CLI; no GUI toolkit is used.\n"
        "\n"
        "Options:\n"
        "  --dump     print current values without starting the UI\n"
        "  --help     show this help\n");
}

} // namespace

int main(int argc, char **argv)
{
    if (argc > 1) {
        const std::string option = argv[1];
        if (option == "--help" || option == "-h") {
            printUsage();
            return 0;
        }
        if (option == "--dump") {
            SettingsApp app;
            app.dump();
            return 0;
        }
        std::fprintf(stderr, "sys-settings: unknown option: %s\n", argv[1]);
        printUsage();
        return 2;
    }

    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        std::fputs("sys-settings: this program needs an interactive terminal\n", stderr);
        return 1;
    }

    SettingsApp app;
    app.run();
    return 0;
}
