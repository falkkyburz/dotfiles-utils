# dotfiles-utils

Native helper utilities for my Hyprland dotfiles.

## Build And Install

Release install to `~/.local`:

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build build/release --parallel
cmake --install build/release
systemctl --user daemon-reload
```

Debug build:

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --parallel
```

The CMake project also defaults the install prefix to `$HOME/.local`. If no build type is provided, a build directory named `release` defaults to `Release`; other build directory names default to `Debug`.

## Installed Tools

- `sys` (Bash command dispatcher with zsh completion)
- `sys-settings` (ncurses terminal settings UI)
- `lock-menu`
- `power-menu`
- `layout-menu`
- `screenshot-menu`
- `screenrecord-menu`
- `idle-menu`
- `clocks`
- `minibar`
- `screenfreeze`
- `battery-daemon`

## System CLI

`sys` offers shortcuts and grouped commands for the existing menus:

| Shortcut | Full command |
| --- | --- |
| `sys lock` | `sys lock lock` |
| `sys suspend` | `sys lock suspend` |
| `sys reboot` | `sys lock reboot` |
| `sys shutdown` | `sys lock shutdown` |
| `sys performance` | `sys power performance` |
| `sys balanced` | `sys power balanced` |
| `sys powersaver` | `sys power powersaver` |
| `sys keepawake` | `sys idle keepawake` |
| `sys allowidle` | `sys idle allowidle` |

`power-saver` also works in place of `powersaver`. Open the graphical menus
with `sys lock menu`, `sys power [menu]`, or `sys idle [menu]`.
Run `sys --help` (or just `sys`) for usage. Actions execute immediately.
`sys` owns the actions; the lock, power, idle, layout, screenshot, and recording GUIs call it for actions and
state. The CLI works without launching a GUI, using
`~/.local/bin/lock-session.sh`, `systemctl`, `hyprshutdown`, and `busctl`.

`sys power status` prints `performance`, `balanced`, or `power-saver`.
`sys idle status` prints `keepawake` or `allowidle`. Successful status queries
exit 0; failures exit nonzero with diagnostics on stderr and no state on stdout.
Menus leave state unmarked if a status query fails.

Keep-awake uses the installed `sys-idle-inhibit.service` user unit. Starting it
is idempotent and waits until the inhibitor has been acquired; stopping it
releases the inhibitor and its child process. It is not enabled at login.
Keep-awake inhibits automatic idle, not explicit suspend. Existing inhibitors
from the old idle menu are recognized and released when changing idle mode;
unrelated processes referenced by stale PID files are left alone.

The normal CMake install includes `sys` and its zsh completion. For the default
`~/.local` prefix, put this in `~/.zshrc` **before your existing `compinit` call**
(or before a framework that calls `compinit`):

```zsh
export PATH="$HOME/.local/bin:$PATH"
fpath=("$HOME/.local/share/zsh/site-functions" $fpath)
autoload -Uz compinit
compinit
```

Use your chosen install prefix instead of `$HOME/.local` for a custom install.
For a prefix outside systemd's user unit search path, register the unit with
`systemctl --user link /absolute/prefix/share/systemd/user/sys-idle-inhibit.service`.
Run `systemctl --user daemon-reload` after installing or updating the unit.
Restart zsh after installation. Completion includes both shortcuts and grouped
actions. Add new actions to the Bash `case` statements in `sys`, or `lib/sys-actions.sh`, then update
`completions/_sys` with their names and descriptions.

VPN commands reuse the dotfiles' `vpn` and `vpnwatch` helpers:

```sh
sys vpn on
sys vpn off
sys vpn watch on
sys vpn watch off
```

Run diagnostics with `sys doctor wifi`, `sys doctor audio`, or
`sys doctor bluetooth`. Existing `network`, `dns`, `can`, `clangd`, `keyring`,
and `xdg` doctors are also supported. Arguments are forwarded unchanged, e.g.
`sys doctor wifi "My SSID"` or `sys doctor network example.com`.
Any additional `TOPIC-doctor` executable on PATH becomes available as
`sys doctor TOPIC`, including completion. The existing network helper is
named `network-doctor.sh` and has an explicit mapping.

The Bluetooth doctor is included here and performs read-only service, rfkill,
and adapter checks. Other doctors and VPN helpers come from the dotfiles;
their existing prompts and behavior are preserved. Missing helpers produce
an error naming the required command.

## Terminal Settings UI

`sys settings` (or `sys-settings`) opens a full-screen, menu-driven settings UI.
It is built only against ncurses; it does not link SDL, GTK, Qt, or any other GUI
toolkit. Hardware and session actions still go through `sys`, so the TUI and the
CLI share the same behavior.

```sh
sys settings          # open the UI
sys-settings --dump   # print current values without starting the UI
sys-settings --help
```

The TUI is a single source file with no project-specific link dependencies, so
it can also be built standalone:

```sh
c++ -std=c++20 -O2 sys-settings.cpp -lncursesw -o sys-settings
```

Use Up/Down to move, Left/Right to change a slider or toggle, Enter to activate,
Tab/Shift-Tab to change section, number keys `1`–`6` to jump, `r` to refresh, and
`q` to quit. Destructive session actions ask for confirmation.

| Section | Settings |
| --- | --- |
| Audio | Output volume, output mute, microphone mute, default output/input device |
| Brightness | Display backlight and keyboard backlight (`brightnessctl`) |
| Power | Performance, balanced, and power-saver profiles |
| Locking | Keep awake, lock now, auto-lock timeout, and suspend/hibernate/logout/reboot/shutdown |
| Display | Hyprland internal/external/extend/mirror presets and monitor details |
| Network | Wi-Fi radio, current connection, scan/connect, disconnect, and details |

Audio device selection marks the current default and offers Automatic
(WirePlumber priorities). Wi-Fi connection may prompt for a password; the TUI
temporarily leaves the alternate screen so `nmcli --ask` can run normally.

The auto-lock timeout (1–60 minutes) is stored in the `loginctl lock-session`
listener in `~/.config/hypr/hypridle.conf`. Changing it updates that file and
restarts hypridle (through its systemd user unit when present, otherwise through
Hyprland). "Lock on suspend" is shown read-only because it is part of the same
hypridle configuration.

`sys brightness keyboard up|down|set PERCENT|status` controls the keyboard
backlight from the command line using the same wildcard device that the TUI
uses.

## Hyprland Lua Example

```lua
hl.bind(
    mainMod .. ' + SHIFT + L',
    hl.dsp.exec_cmd('~/.local/bin/lock-menu', {
        float = true,
        center = true,
        stay_focused = true,
    }),
    { description = 'Open lock menu' }
)
```

## Minibar GPU Load

`minibar-gpu-load.c` builds the `minibar-gpu-load` target. It streams the i915
render-engine busy percentage once per second and exits when its stdin pipe closes.
It uses one perf counter, without per-process scanning or video/copy-engine metrics.

This target is deliberately excluded from the normal user-prefix install. The
chezmoi dotfiles' `install-minibar-gpu` script builds it incrementally, installs it
as root-owned `/usr/local/bin/minibar-gpu-load`, and ensures `CAP_PERFMON` is set.
The chezmoi after hook runs that idempotent installer on every apply, repairing
missing binaries or permissions without replacing unchanged installations.

To build just the helper:

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --target minibar-gpu-load
```

## Additional System Controls

Both `sys audio mute` and `sys audio:mute` work. The colon form is accepted
for every group/action pair. Zsh completes actions, cached Wi-Fi SSIDs, cached
Bluetooth device numbers/addresses, and audio device names.

| Commands | Behavior |
| --- | --- |
| `sys audio mute`, `unmute` | Mute/unmute the default microphone |
| `sys audio deafen`, `undeafen` | Mute/unmute default speakers, independently of the microphone |
| `sys volume 80`, `sys audio volume 80` | Set default output volume to 80%; accepts integers 0–100, optionally followed by `%` |
| `sys audio status` | WirePlumber audio status |
| `sys audio output [DEVICE]`, `input [DEVICE]` | Select the default output/input by device name or index; omit DEVICE for a numbered terminal selector |
| `sys net connect "SSID"` | Connect with NetworkManager; `nmcli --ask` prompts locally for missing credentials |
| `sys net disconnect "SSID"` | Disconnect active Wi-Fi profiles matching that exact SSID; retains saved profiles |
| `sys net status`, `scan` | Show a table of devices, connection state and assigned IPv4/IPv6 addresses, or scan for Wi-Fi networks |
| `sys net wifi on`, `off` | Enable/disable Wi-Fi radio |
| `sys bluetooth on`, `off`, `status`, `scan`, `list` | Control the default adapter; scan runs for 10 seconds, then prints numbered devices; list skips scanning |
| `sys bluetooth connect DEVICE`, `disconnect DEVICE` | Accept a number from the latest scan/list or a MAC address; 30-second deadline; exits immediately on success/failure; pairing is separate |
| `sys brightness up`, `down`, `set 50`, `status` | Backlight controls in 5% steps; set accepts 0–100, optionally with `%` |
| `sys brightness keyboard up`, `down`, `set 50`, `status` | Keyboard backlight controls in 10% steps |
| `sys settings` | Open the ncurses settings UI |
| `sys display internal`, `external`, `extend`, `mirror`, `status` | Runtime Hyprland monitor presets or monitor status |
| `sys layout`, `sys layout menu` | Open the existing `layout-menu` |
| `sys layout dwindle`, `master`, `scrolling`, `monocle`, `status` | Set/query the active workspace layout |
| `sys logout`, `sys hibernate` | Exit through hyprshutdown, or ask systemd to hibernate; also available under `sys lock` |
| `sys nightlight on`, `off` | Set hyprsunset to 4000 K, or disable its temperature filter |
| `sys screenshot` | Open the screenshot menu |
| `sys screenshot region [--cursor]`, `window`, `full` | Capture a region, focused window, or focused monitor and open Satty |
| `sys record`, `sys record menu` | Open the recording menu |
| `sys record start [mp4\|gif\|audio]`, `stop`, `status` | Record a selected region, stop, or print `recording`/`stopped` |
| `sys status` | Show power profile, idle inhibition, speaker/microphone volume, network and VPN status |

Display presets detect laptop panels by `eDP-`, `LVDS-`, or `DSI-` connector
names. External mode enables all other connected outputs; extend enables all
outputs. Mirror uses the internal panel (or first connected output) as its
source. Presets use preferred modes, automatic positioning and scaling, and
clear old mirroring. They enable target outputs before disabling others,
refuse configurations without a target, and do not edit the Hyprland config.

Audio selection changes the default device; it does not override applications
that explicitly selected another device. With noninteractive stdin, omitting
DEVICE lists available devices and exits nonzero instead of prompting.

Recordings go to `$XDG_VIDEOS_DIR` when set, otherwise `~/Videos`, with unique
filenames. A transient `sys-record.service` owns recordings started by the CLI
or updated menu. Stop sends SIGINT so the recording can finalize, and does not
stop unrelated `wf-recorder` processes. The current Wayland/audio connection
environment is passed to the service. No recording starts if region selection
is cancelled. `audio` records MP4 with audio; the default is MP4 without audio.

The screenshot region action retains the existing internal `screenfreeze`
helper: it overlays a still capture while selecting a region. There is no
`sys screenfreeze` command. Existing `screenshot-menu --region [--cursor]`
invocations continue to work through `sys`.

`sys-settings` links only ncursesw and calls `sys` for actions. Its sections use
the same command-line backends described below. Without a backend, the affected
row is shown as unavailable instead of failing the whole UI.

Dependencies are used only by their respective commands: WirePlumber (`wpctl`),
PulseAudio compatibility (`pactl`), NetworkManager (`nmcli`), BlueZ
(`bluetoothctl`), `brightnessctl`, Hyprland with Lua support, `jq`, `column` (util-linux), a running
`hyprsunset`, and the existing screenshot/recording tools (`screenfreeze`,
`grim`, `slurp`, `satty`, `wf-recorder`). Nightlight uses the hyprsunset instance
already started by the dotfiles. Hibernate requires a working system hibernate
configuration. `sys status` continues past unavailable backends, labels them
unavailable, and exits nonzero if any query failed.

Validation without changing the running desktop:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests
shellcheck sys lib/sys-actions.sh bluetooth-doctor
zsh -n completions/_sys
```

## Automatic Audio Selection

```sh
sys audio output auto       # Clear saved speaker/headphone choices
sys audio input auto        # Clear saved microphone choices
sys audio output list       # List output IDs, names, and descriptions
sys audio input list        # List input IDs, names, and descriptions
sys audio output            # Select Automatic or a specific output interactively
sys audio status            # Inspect current/default devices
```

Outputs are speakers/headphones; inputs are microphones. Choosing a named
output saves a preference that can outrank automatic device priorities.
`output auto` clears current and previous saved output preferences without
changing microphone or camera preferences. `input auto` clears input
preferences. `output list` and `input list` print a tab-separated table of
available device IDs, names, and descriptions without selecting a device or
prompting. Pass a listed name or ID to select it.

WirePlumber then selects among available devices using its normal priority and
route policy. Bluetooth, HDMI and virtual Sunshine outputs can participate, but
this is not a rule to always choose the most recently connected device. If
several outputs are available, their priorities determine which wins. An app
that explicitly chooses a device or changes the default (including a streaming
session) can override that behavior; run `output auto` again to clear a new
manual default. Existing streams follow the default when WirePlumber's
`linking.follow-default-target` policy permits it; per-app pinned routes remain
separate. These commands do not change device priorities or restart audio.

## Short Aliases

Full commands and these explicit aliases are equivalent:

| Shortcut | Full command |
| --- | --- |
| `sys vol 80` | `sys volume 80` |
| `sys bt scan` | `sys bluetooth scan` |
| `sys aud status` | `sys audio status` |
| `sys bright 50` | `sys brightness set 50` |
| `sys bright down` | `sys brightness down` |
| `sys rec stop` | `sys record stop` |
| `sys shot` | `sys screenshot` |
| `sys audio out auto` | `sys audio output auto` |
| `sys audio in list` | `sys audio input list` |
| `sys audio vol 80` | `sys audio volume 80` |

Aliases compose: `sys aud out auto`, `sys aud in list`, and `sys aud vol 80`.
Colon forms also work, e.g. `sys bt:scan` and `sys aud:out auto`. Zsh completion
supports both full commands and aliases. Only the listed abbreviations are
accepted; arbitrary prefixes are not expanded. Device names and other command
arguments are passed through unchanged.

## Bluetooth Device Numbers

```sh
sys bt scan         # Scan for 10 seconds and show numbered known devices
sys bt connect 2    # Connect device 2 from that list
sys bt disconnect 2
sys bt list         # Refresh the numbered list without scanning
```

Each row shows a number, address, and device name. Numbers refer to the most
recent successful scan/list, cached under `$XDG_CACHE_HOME/sys` (default
`~/.cache/sys`); refreshing the list can change them. Connect/disconnect use
that saved mapping without silently rescanning. Failed refreshes invalidate
old numbers. Zsh completion offers numbers with device descriptions and
addresses from the same list. MAC addresses remain supported for scripts.
The list includes known devices, which may currently be offline. New devices
may still need pairing before connecting.

Bluetooth connect/disconnect use an external `timeout` deadline: successful
operations return immediately, while a stuck operation is terminated after
30 seconds (forcibly killed 5 seconds later if necessary). BlueZ's own
`--timeout` is reserved for scanning because it intentionally keeps the event
loop running until the duration expires. Normal backend exit codes are
preserved; an exceeded external deadline normally returns 124.

## Bluetooth Audio Profiles

```sh
sys bt profiles 1                  # List profiles, availability and current profile
sys bt profile 1 listening         # Highest-priority available A2DP profile
sys bt profile 1 handsfree         # Highest-priority available headset profile
sys bt profile 1 a2dp-sink-sbc     # Explicit profile identifier from the list
```

Use a device number from `sys bt scan`/`list`, or a MAC address. The device
must be connected and exposed as an audio card. Listening provides playback
without the headphone microphone; hands-free enables the headphone microphone
and playback. Mode shortcuts use the device's advertised profile priorities,
not a hard-coded codec order. Switching is live and may briefly interrupt audio.
Unavailable profiles fail without changing the current profile. Zsh completes
device numbers and profile names. These commands do not change WirePlumber's
automatic headset-switching setting; a microphone-using application can still
trigger automatic switching when that policy is enabled.

## System Updates

Run `sys update` as your normal user. It authenticates with `sudo -v`, then runs:

```sh
yay -Syu --devel --noconfirm --sudo sudo --sudoloop \
    --answerclean None --answerdiff None --answeredit None \
    --answerupgrade None --noremovemake --norebuild
```

This updates repository and AUR packages, checks upstream Git commits for
development packages, excludes no packages at the upgrade
selection menu, skips clean builds/diff viewing/PKGBUILD editing, keeps build
dependencies, and reuses up-to-date cached builds. Other confirmations use
Yay/Pacman defaults via `--noconfirm`; it is not a blanket “yes” to every
question. Package failures or conflicts that require manual intervention can
still stop an update. Custom package build scripts can have their own prompts.

Yay's built-in `--sudoloop` refreshes sudo credentials while it runs. You may
need your password initially; the global sudo timeout and sudoers are unchanged.
The update runs as your user, with only the necessary operations elevated.
The command preserves Yay's exit status and does not save these choices into
your Yay configuration.

Routine full rebuilds are generally unnecessary: changed AUR packages are built
as part of the normal update. Rebuilding unchanged packages can be useful after
library/toolchain changes or to diagnose broken binaries. Clean builds address
stale build artifacts; they are distinct from rebuilding every package. For clean
rebuilds of the AUR packages selected by an upgrade, use
`yay -Syu --rebuildall --answerclean All`.

To clean-rebuild a specific package and its AUR dependencies:

```sh
sys update example-git
```

This authenticates once and runs:

```sh
yay -S example-git --rebuildtree --answerclean All --sudoloop \
    --noconfirm --sudo sudo --answerdiff None --answeredit None \
    --answerupgrade None --noremovemake
```

The exact package name is used (`-git` is not appended). This form rebuilds the
selected package and recursively rebuilds/reinstalls its AUR dependencies; it
does not run a full system upgrade. Zsh completes installed package names.

## Time Zone

```sh
sys tz                       # Show the current system time zone
sys tz list                  # List available zones
sys tz Europe/Zurich         # Set the system time zone
sys timezone set America/New_York  # Explicit full form
```

`tz` aliases `timezone`. Both accept a zone directly or `set ZONE`, plus
`status` and `list`. Zsh completes installed time-zone names. Setting validates
the zone before invoking `sudo timedatectl set-timezone`; existing sudo
fingerprint/password authentication applies. This changes the system time zone,
not the clock's actual time or NTP configuration.

## Battery

```sh
sys bat           # Charge percentage only, e.g. 73%
sys battery       # Same command
sys bat info      # Full battery information, including health
```

Uses UPower (`upower`). The short readout uses its combined display-device
percentage for systems with multiple batteries. `info` prints each present
system battery's complete UPower report, plus health as full-charge capacity
relative to design capacity. This includes charging state, energy, power draw,
estimated time remaining, voltage, cycle count and charge thresholds where
reported by the hardware. Health is distinct from the current charge level;
unavailable health data is shown as unknown. Peripheral batteries are excluded
from the detailed system-battery report. Both names have zsh completion.
