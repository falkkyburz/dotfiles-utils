# shellcheck shell=bash
# Bash implementations shared by sys and its GUI callers.

fail() { printf 'sys: %s\n' "$*" >&2; return 1; }

bluetooth_list() (
    local directory="${XDG_CACHE_HOME:-$HOME/.cache}/sys" temporary devices line number=0
    local mac name
    mkdir -p -- "$directory" || exit
    temporary=$(mktemp "$directory/bluetooth.XXXXXX") || exit
    trap 'rm -f -- "$temporary"' EXIT
    # Invalidate old numbers before refreshing, including if the scan fails.
    mv -- "$temporary" "$directory/bluetooth-devices.tsv" || exit
    temporary=$(mktemp "$directory/bluetooth.XXXXXX") || exit
    if [[ "${1:-}" == scan ]]; then
        bluetoothctl --timeout 10 scan on >&2 || exit
    fi
    devices=$(bluetoothctl devices) || exit
    while IFS= read -r line; do
        if [[ "$line" =~ ^Device[[:space:]]+(([[:xdigit:]]{2}:){5}[[:xdigit:]]{2})[[:space:]]+(.*)$ ]]; then
            mac=${BASH_REMATCH[1]}
            name=${BASH_REMATCH[3]//$'\t'/ }
            number=$((number + 1))
            printf '%s\t%s\t%s\n' "$number" "$mac" "$name" >> "$temporary"
        fi
    done <<< "$devices"
    mv -- "$temporary" "$directory/bluetooth-devices.tsv" || exit
    printf 'NUMBER\tADDRESS\tNAME\n'
    cat -- "$directory/bluetooth-devices.tsv"
    if (( number == 0 )); then printf 'No known Bluetooth devices found.\n' >&2; fi
)

bluetooth_address() {
    local requested=$1 number mac name
    local cache="${XDG_CACHE_HOME:-$HOME/.cache}/sys/bluetooth-devices.tsv"
    if [[ "$requested" =~ ^([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}$ ]]; then
        printf '%s\n' "$requested"
        return
    fi
    [[ "$requested" =~ ^[1-9][0-9]*$ ]] || { fail 'expected a device number or Bluetooth address'; return 1; }
    if [[ -f "$cache" ]]; then
        while IFS=$'\t' read -r number mac name; do
            if [[ "$number" == "$requested" && "$mac" =~ ^([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}$ ]]; then
                printf '%s\n' "$mac"
                return
            fi
        done < "$cache"
    fi
    fail "unknown Bluetooth device number $requested; run sys bt scan or sys bt list"
}

bluetooth_profile() {
    local address card_name cards card profile requested=${2:-}
    address=$(bluetooth_address "$1") || return
    card_name="bluez_card.${address//:/_}"
    cards=$(pactl --format=json list cards) || return
    card=$(jq -cer --arg name "${card_name,,}"         '.[] | select((.name | ascii_downcase) == $name)' <<< "$cards") || {
        fail "no audio device for $address; connect it first"
        return 1
    }
    card_name=$(jq -r '.name' <<< "$card") || return
    if [[ -z "$requested" ]]; then
        jq -r '
            .active_profile as $active |
            (["PROFILE", "ACTIVE", "AVAILABLE", "DESCRIPTION"],
             (.profiles | to_entries[] |
              [.key, (if .key == $active then "yes" else "no" end),
               (if .value.available == true or .value.available == "yes" then "yes" else "no" end),
               .value.description])) | @tsv' <<< "$card" | column -t -s $'\t'
        return
    fi
    profile=$(jq -er --arg requested "$requested" '
        [.profiles | to_entries[] |
         select(.value.available == true or .value.available == "yes") |
         select(if $requested == "listening" then (.key | startswith("a2dp-sink"))
                elif $requested == "handsfree" then (.key | startswith("headset-head-unit"))
                else .key == $requested end)] |
        sort_by([(.value.priority // 0), .key]) | last | .key // empty' <<< "$card") || {
        fail "profile '$requested' is unavailable; run sys bt profiles $1"
        return 1
    }
    pactl set-card-profile "$card_name" "$profile"
}

net_status() {
    local data
    data=$(nmcli -t --escape no -f GENERAL.DEVICE,GENERAL.TYPE,GENERAL.STATE,GENERAL.CONNECTION,IP4.ADDRESS,IP6.ADDRESS device show) || return
    # Split only at the first colon so IPv6 and connection names stay intact.
    awk '
        BEGIN { OFS = "\t"; print "DEVICE", "TYPE", "STATE", "CONNECTION", "IPv4", "IPv6" }
        function value(s) { return s == "" ? "-" : s }
        function row() {
            if (device != "") print device, value(type), value(state), value(connection), value(ip4), value(ip6)
        }
        {
            separator = index($0, ":")
            if (!separator) next
            key = substr($0, 1, separator - 1)
            text = substr($0, separator + 1)
            gsub(/\t/, " ", text)
            if (key == "GENERAL.DEVICE") {
                row()
                device = text; type = state = connection = ip4 = ip6 = ""
            } else if (key == "GENERAL.TYPE") type = text
            else if (key == "GENERAL.STATE") {
                sub(/^[0-9]+ \(/, "", text); sub(/\)$/, "", text)
                state = text
            } else if (key == "GENERAL.CONNECTION") connection = text
            else if (key ~ /^IP4.ADDRESS\[/) ip4 = ip4 (ip4 == "" ? "" : ", ") text
            else if (key ~ /^IP6.ADDRESS\[/) ip6 = ip6 (ip6 == "" ? "" : ", ") text
        }
        END { row() }
    ' <<< "$data" | column -t -s $'\t'
}

net_disconnect() {
    local uuids uuid type ssid matched=0
    uuids=$(nmcli -g UUID connection show --active) || return
    while IFS= read -r uuid; do
        [[ -n "$uuid" ]] || continue
        type=$(nmcli -g connection.type connection show uuid "$uuid") || return
        [[ "$type" == 802-11-wireless ]] || continue
        ssid=$(nmcli --escape no -g 802-11-wireless.ssid connection show uuid "$uuid") || return
        if [[ "$ssid" == "$1" ]]; then
            nmcli connection down uuid "$uuid" || return
            matched=1
        fi
    done <<< "$uuids"
    (( matched )) || fail "no active Wi-Fi connection for SSID: $1"
}

audio_device() {
    local kind=$1 device=${2:-} data choice
    local -a names=(auto) labels=("Automatic (WirePlumber device priorities)")
    if [[ "$device" == list ]]; then
        data=$(pactl --format=json list "${kind}s") || return
        jq -r '(["ID", "NAME", "DESCRIPTION"], (.[] | [.index, .name, .description])) | @tsv' <<< "$data"
        return
    fi
    if [[ -z "$device" ]]; then
        data=$(pactl --format=json list "${kind}s") || return
        mapfile -O 1 -t names < <(jq -r '.[].name' <<< "$data")
        mapfile -O 1 -t labels < <(jq -r '.[] | "\(.description) [\(.name)]"' <<< "$data")
        if [[ ! -t 0 ]]; then
            printf '%s\n' "${labels[@]}"
            fail "choose a device with sys audio $([[ "$kind" == sink ]] && echo output || echo input) NAME"
            return 1
        fi
        PS3='Select device (Ctrl-D cancels): '
        select choice in "${labels[@]}"; do
            [[ -n "$choice" ]] || continue
            device=${names[REPLY-1]}
            break
        done
        [[ -n "$device" ]] || return 1
    fi
    if [[ "$device" == auto ]]; then
        # clear-default takes a settings kind, not a PipeWire node ID.
        # Clear only this direction; preserve the microphone/camera preference.
        if [[ "$kind" == sink ]]; then wpctl clear-default 0; else wpctl clear-default 1; fi
    else
        pactl "set-default-$kind" "$device"
    fi
}

layout_action() {
    local workspace name
    workspace=$(hyprctl activeworkspace -j) || return
    if [[ "$1" == status ]]; then
        jq -er '.tiledLayout | select(type == "string" and length > 0)' <<< "$workspace"
        return
    fi
    name=$(jq -er '.name | select(type == "string" and length > 0) | select(test("[[:cntrl:]]") | not) | @json' <<< "$workspace") || return
    hyprctl eval "hl.workspace_rule({ workspace = $name, layout = \"$1\" })"
}

display_action() {
    local mode=$1 data name primary='' code=''
    local -a outputs=() internal=() external=() targets=() disabled=()
    data=$(hyprctl monitors all -j) || return
    # Validate the response before producing any monitor-changing command.
    jq -e 'type == "array" and all(.[]; .name | type == "string")' <<< "$data" >/dev/null || return
    mapfile -t outputs < <(jq -r '.[].name' <<< "$data")
    for name in "${outputs[@]}"; do
        [[ "$name" =~ ^[a-zA-Z0-9_.:-]+$ ]] || { fail 'unsupported monitor name'; return 1; }
        case "$name" in eDP-*|LVDS-*|DSI-*) internal+=("$name");; *) external+=("$name");; esac
    done
    case "$mode" in
        internal) targets=("${internal[@]}"); disabled=("${external[@]}") ;;
        external) targets=("${external[@]}"); disabled=("${internal[@]}") ;;
        extend) targets=("${outputs[@]}") ;;
        mirror)
            (( ${#outputs[@]} >= 2 )) || { fail 'mirror requires two connected displays'; return 1; }
            primary=${internal[0]:-${outputs[0]}}
            targets=("$primary")
            for name in "${outputs[@]}"; do [[ "$name" == "$primary" ]] || targets+=("$name"); done
            ;;
    esac
    (( ${#targets[@]} )) || { fail "no displays available for $mode"; return 1; }
    for name in "${targets[@]}"; do
        local mirror=''
        [[ "$mode" != mirror || "$name" == "$primary" ]] || mirror=$primary
        code+="hl.monitor({ output = '$name', mode = 'preferred', position = 'auto', scale = 'auto', disabled = false, mirror = '$mirror' }); "
    done
    # Enable targets first so switching modes cannot intentionally disable every output.
    for name in "${disabled[@]}"; do
        code+="hl.monitor({ output = '$name', disabled = true }); "
    done
    hyprctl eval "$code"
}

screenshot_action() (
    local kind=$1 address=${2:-} geometry monitor tmp='' freeze_pid=''
    # shellcheck disable=SC2329
    cleanup() {
        if [[ -n "$freeze_pid" ]]; then kill "$freeze_pid" 2>/dev/null || :; wait "$freeze_pid" 2>/dev/null || :; fi
        [[ -z "$tmp" ]] || rm -- "$tmp"
    }
    trap cleanup EXIT
    case "$kind" in
        region)
            local -a freeze_options=() grim_options=()
            if [[ "$address" == --cursor ]]; then freeze_options=(--cursor); grim_options=(-c); fi
            screenfreeze "${freeze_options[@]}" & freeze_pid=$!
            sleep 0.15
            geometry=$(slurp) || exit
            [[ -n "$geometry" ]] || exit 1
            tmp=$(mktemp --suffix=.png)
            grim "${grim_options[@]}" -g "$geometry" "$tmp"
            kill "$freeze_pid" 2>/dev/null || :
            wait "$freeze_pid" 2>/dev/null || :
            freeze_pid=''
            satty --filename "$tmp"
            ;;
        window)
            if [[ -z "$address" ]]; then
                address=$(hyprctl activewindow -j | jq -er '.address') || exit
            fi
            [[ "$address" =~ ^0x[0-9a-fA-F]+$ ]] || { fail 'no focused window'; exit 1; }
            geometry=$(hyprctl clients -j | jq -er --arg addr "$address" '.[] | select(.address == $addr) | "\(.at[0]),\(.at[1]) \(.size[0])x\(.size[1])"') || exit
            [[ -n "$geometry" ]] || { fail 'window no longer exists'; exit 1; }
            grim -g "$geometry" - | satty --filename -
            ;;
        full)
            monitor=$(hyprctl monitors -j | jq -er '[.[] | select(.focused)][0].name | select(type == "string")') || exit
            grim -o "$monitor" - | satty --filename -
            ;;
    esac
)

record_status() {
    local state
    state=$(systemctl --user show sys-record.service --property=ActiveState --value) || return
    case "$state" in
        active|activating) printf 'recording\n' ;;
        inactive|failed) printf 'stopped\n' ;;
        *) fail "unexpected recording state: $state" ;;
    esac
}

record_start() {
    local format=${1:-mp4} geometry directory file variable
    local -a options=() environment=()
    [[ "$(record_status)" == stopped ]] || { fail 'recording is already active or its state is unavailable'; return 1; }
    geometry=$(slurp) || return
    [[ -n "$geometry" ]] || { fail 'no recording region selected'; return 1; }
    directory=${XDG_VIDEOS_DIR:-$HOME/Videos}
    mkdir -p -- "$directory"
    case "$format" in gif) options=(-c gif);; audio) options=(-a);; esac
    file=$(mktemp "$directory/screenrecord-$(date +%Y-%m-%dT%H-%M-%S)-XXXXXX.$([[ "$format" == gif ]] && echo gif || echo mp4)")
    for variable in WAYLAND_DISPLAY XDG_RUNTIME_DIR PIPEWIRE_REMOTE PULSE_SERVER; do
        [[ ! -v "$variable" ]] || environment+=("--setenv=$variable=${!variable}")
    done
    if ! systemd-run --user --unit=sys-record --collect --service-type=exec "${environment[@]}" \
        --property=KillSignal=SIGINT -- wf-recorder -g "$geometry" "${options[@]}" -f "$file"; then
        rm -- "$file"
        return 1
    fi
    printf '%s\n' "$file"
}

battery_field() {
    awk -v key="$1" '
        {
            separator = index($0, ":")
            label = substr($0, 1, separator - 1)
            gsub(/^[[:space:]]+|[[:space:]]+$/, "", label)
            if (separator && label == key) {
                value = substr($0, separator + 1)
                gsub(/^[[:space:]]+|[[:space:]]+$/, "", value)
                print value
                exit
            }
        }'
}

battery_readout() {
    local devices device info percentage full design capacity health found=0
    if [[ "${1:-}" != info ]]; then
        # UPower combines multiple system batteries into its display device.
        info=$(LC_ALL=C upower -i /org/freedesktop/UPower/devices/DisplayDevice) || return
        [[ "$(battery_field present <<< "$info")" == yes ]] || { fail 'no system battery detected'; return 1; }
        percentage=$(battery_field percentage <<< "$info")
        [[ "$percentage" =~ ^[0-9]+([.][0-9]+)?%$ ]] || { fail 'battery percentage unavailable'; return 1; }
        printf '%s\n' "$percentage"
        return
    fi
    devices=$(LC_ALL=C upower -e) || return
    while IFS= read -r device; do
        [[ "$device" == /org/freedesktop/UPower/devices/battery_* ]] || continue
        info=$(LC_ALL=C upower -i "$device") || return
        [[ "$(battery_field 'power supply' <<< "$info")" == yes &&
           "$(battery_field present <<< "$info")" == yes ]] || continue
        full=$(battery_field energy-full <<< "$info")
        design=$(battery_field energy-full-design <<< "$info")
        capacity=$(battery_field capacity <<< "$info")
        health=$(awk -v full="$full" -v design="$design" -v capacity="$capacity" 'BEGIN {
            if (design + 0 > 0 && full + 0 > 0) printf "%.1f%%", (full + 0) / (design + 0) * 100
            else if (capacity ~ /^[0-9]+([.][0-9]+)?%$/) printf "%.1f%%", capacity + 0
            else printf "unknown"
        }')
        (( ! found )) || printf '\n'
        printf 'Device: %s\nHealth: %s of design capacity\n\n%s\n' "$device" "$health" "$info"
        found=1
    done <<< "$devices"
    (( found )) || fail 'no system battery detected'
}

timezone_action() {
    local zone zones
    case "${1:-}" in
        ''|status)
            (( $# <= 1 )) || invalid
            exec timedatectl show --property=Timezone --value ;;
        list)
            (( $# == 1 )) || invalid
            exec timedatectl --no-pager list-timezones ;;
        set)
            (( $# == 2 )) || invalid
            zone=$2 ;;
        *)
            (( $# == 1 )) || invalid
            zone=$1 ;;
    esac
    [[ -n "$zone" && "$zone" != *$'\n'* ]] || invalid
    zones=$(timedatectl --no-pager list-timezones) || return
    if [[ $'\n'"$zones"$'\n' != *$'\n'"$zone"$'\n'* ]]; then
        fail "unknown time zone '$zone'; use sys tz list"
        return 1
    fi
    exec sudo timedatectl set-timezone "$zone"
}

system_update() {
    command -v yay >/dev/null 2>&1 || { fail 'required command not found: yay'; return 127; }
    # Authenticate in the foreground; yay keeps this credential alive while it runs.
    sudo -v || return
    if (( $# == 1 )); then
        exec yay -S "$1" --rebuildtree --answerclean All --sudoloop \
            --noconfirm --sudo sudo --answerdiff None --answeredit None \
            --answerupgrade None --noremovemake
    fi
    exec yay -Syu --devel --noconfirm --sudo sudo --sudoloop \
        --answerclean None --answerdiff None --answeredit None \
        --answerupgrade None --noremovemake --norebuild
}

system_status() {
    local failed=0
    report() {
        local label=$1 output
        shift
        printf '%s: ' "$label"
        if output=$("$@" 2>&1); then
            [[ "$output" != *$'\n'* ]] || printf '\n'
            printf '%s\n' "$output"
        else
            printf 'unavailable\n'
            printf 'sys: %s: %s\n' "$label" "$output" >&2
            failed=1
        fi
    }
    report Power power_status
    report Idle idle_status
    report Speakers wpctl get-volume @DEFAULT_AUDIO_SINK@
    report Microphone wpctl get-volume @DEFAULT_AUDIO_SOURCE@
    report Network net_status
    report VPN nordvpn status
    return "$failed"
}

# Called only for these groups; unsupported argument counts never reach a backend.
extra_action() {
    local group=$1 action=${2:-}
    case "$group" in
        audio)
            case "$action" in
                volume)
                    (( $# == 3 )) && [[ "$3" =~ ^(100|[0-9]{1,2})%?$ ]] || invalid
                    exec wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ "${3%%%}%"
                    ;;
                output|input)
                    (( $# == 2 || $# == 3 )) || invalid
                    if [[ "$action" == output ]]; then
                        audio_device sink "${3:-}"
                    else
                        audio_device source "${3:-}"
                    fi
                    return ;;
            esac
            (( $# == 2 )) || invalid
            case "$action" in
                mute) exec wpctl set-mute @DEFAULT_AUDIO_SOURCE@ 1 ;;
                unmute) exec wpctl set-mute @DEFAULT_AUDIO_SOURCE@ 0 ;;
                deafen) exec wpctl set-mute @DEFAULT_AUDIO_SINK@ 1 ;;
                undeafen) exec wpctl set-mute @DEFAULT_AUDIO_SINK@ 0 ;;
                status) exec wpctl status | less ;;
                *) invalid ;;
            esac ;;
        net)
            case "$action" in
                connect|disconnect)
                    (( $# == 3 )) && [[ -n "$3" ]] || invalid
                    if [[ "$action" == connect ]]; then exec nmcli --ask device wifi connect "$3"; fi
                    net_disconnect "$3" ;;
                wifi)
                    (( $# == 3 )) && [[ "$3" == on || "$3" == off ]] || invalid
                    exec nmcli radio wifi "$3" ;;
                status|scan)
                    (( $# == 2 )) || invalid
                    if [[ "$action" == status ]]; then net_status; return; fi
                    exec nmcli device wifi list --rescan yes ;;
                *) invalid ;;
            esac ;;
        bluetooth)
            case "$action" in
                profiles|profile)
                    if [[ "$action" == profiles ]]; then
                        (( $# == 3 )) || invalid
                    else
                        (( $# == 4 )) && [[ -n "$4" ]] || invalid
                    fi
                    bluetooth_profile "$3" "${4:-}"
                    ;;
                connect|disconnect)
                    (( $# == 3 )) || invalid
                    [[ "$3" =~ ^[1-9][0-9]*$ || "$3" =~ ^([[:xdigit:]]{2}:){5}[[:xdigit:]]{2}$ ]] || invalid
                    local address
                    address=$(bluetooth_address "$3") || return
                    # BlueZ --timeout keeps the event loop alive even after success.
                    # Use an external deadline so normal completion exits immediately.
                    exec timeout --kill-after=5s 30s bluetoothctl "$action" "$address" ;;
                on|off|scan|list|status)
                    (( $# == 2 )) || invalid
                    case "$action" in
                        on|off) exec bluetoothctl power "$action" ;;
                        scan|list) bluetooth_list "$action" ;;
                        status) exec bluetoothctl show ;;
                    esac ;;
                *) invalid ;;
            esac ;;
        brightness)
            case "$action" in
                set)
                    (( $# == 3 )) && [[ "$3" =~ ^(100|[0-9]{1,2})%?$ ]] || invalid
                    exec brightnessctl --class=backlight set "${3%%%}%" ;;
                up|down|status)
                    (( $# == 2 )) || invalid
                    case "$action" in
                        up) exec brightnessctl --class=backlight set +5% ;;
                        down) exec brightnessctl --class=backlight set 5%- ;;
                        status) exec brightnessctl --class=backlight info ;;
                    esac ;;
                keyboard)
                    # "*::kbd_backlight" lets brightnessctl pick the keyboard
                    # backlight on machines whose LED name is vendor-specific.
                    (( $# == 3 || $# == 4 )) || invalid
                    case "${3:-}" in
                        set)
                            (( $# == 4 )) && [[ "$4" =~ ^(100|[0-9]{1,2})%?$ ]] || invalid
                            exec brightnessctl --device='*::kbd_backlight' set "${4%%%}%" ;;
                        up|down|status)
                            (( $# == 3 )) || invalid
                            case "$3" in
                                up) exec brightnessctl --device='*::kbd_backlight' set +10% ;;
                                down) exec brightnessctl --device='*::kbd_backlight' set 10%- ;;
                                status) exec brightnessctl -m --device='*::kbd_backlight' info ;;
                            esac ;;
                        *) invalid ;;
                    esac ;;
                *) invalid ;;
            esac ;;
        display)
            (( $# == 2 )) || invalid
            case "$action" in
                internal|external|extend|mirror) display_action "$action" ;;
                status) exec hyprctl monitors all ;;
                *) invalid ;;
            esac ;;
        layout)
            (( $# <= 2 )) || invalid
            case "$action" in
                ''|menu) companion layout-menu ;;
                dwindle|master|scrolling|monocle|status) layout_action "$action" ;;
                *) invalid ;;
            esac ;;
        nightlight)
            (( $# == 2 )) || invalid
            case "$action" in
                on) exec hyprctl hyprsunset temperature 4000 ;;
                off) exec hyprctl hyprsunset identity ;;
                *) invalid ;;
            esac ;;
        screenshot)
            case "$action" in
                ''|menu) (( $# <= 2 )) || invalid; companion screenshot-menu ;;
                region)
                    (( $# == 2 )) || { (( $# == 3 )) && [[ "$3" == --cursor ]]; } || invalid
                    screenshot_action region "${3:-}" ;;
                full) (( $# == 2 )) || invalid; screenshot_action full ;;
                window) (( $# == 2 || $# == 3 )) || invalid; screenshot_action window "${3:-}" ;;
                *) invalid ;;
            esac ;;
        record)
            case "$action" in
                ''|menu) (( $# <= 2 )) || invalid; companion screenrecord-menu ;;
                start)
                    (( $# == 2 || $# == 3 )) || invalid
                    case "${3:-mp4}" in mp4|gif|audio) record_start "${3:-mp4}";; *) invalid;; esac ;;
                stop) (( $# == 2 )) || invalid; exec systemctl --user stop sys-record.service ;;
                status) (( $# == 2 )) || invalid; record_status ;;
                *) invalid ;;
            esac ;;
        status) (( $# == 1 )) || invalid; system_status ;;
        battery)
            (( $# == 1 )) || { (( $# == 2 )) && [[ "$2" == info ]]; } || invalid
            battery_readout "${2:-}"
            ;;
        timezone) timezone_action "${@:2}" ;;
        update)
            (( $# == 1 || $# == 2 )) || invalid
            if (( $# == 2 )); then
                [[ "$2" =~ ^[[:alnum:]@_+][[:alnum:]@._+-]*$ ]] || invalid
            fi
            system_update "${@:2}"
            ;;
    esac
}
