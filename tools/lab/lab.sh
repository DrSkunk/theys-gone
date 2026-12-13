#!/usr/bin/env bash
# Headless test lab for Days Gone on one Linux/Proton PC.
#
# Each instance is a disposable btrfs/XFS reflink clone of an isolated game copy and its Proton prefix,
# so tests never write to the base copy or to a player's install and saves. Every instance runs in
# its own headless gamescope, which gives it a private X display for input and a gamescope socket
# for screenshots; nothing appears on the desktop. An instance can also run inside a bubblewrap
# sandbox with its own Steam client, so two games can run side by side.
#
# Usage: lab.sh <command> [args]   (run lab.sh help)
set -euo pipefail

LAB="${THEYS_GONE_LAB:-$HOME/TheysGone-lab}"
BASE="${THEYS_GONE_LAB_BASE:-$HOME/TheysGone-coop-test/run1}"
STEAM_ROOT="${THEYS_GONE_STEAM:-$HOME/.local/share/Steam}"
PROTON="${THEYS_GONE_PROTON:-$STEAM_ROOT/steamapps/common/Proton - Experimental/proton}"
RUNTIME="${THEYS_GONE_RUNTIME:-$STEAM_ROOT/steamapps/common/SteamLinuxRuntime_4/_v2-entry-point}"
APP_ID=1259420
WIDTH="${THEYS_GONE_LAB_WIDTH:-1280}"
HEIGHT="${THEYS_GONE_LAB_HEIGHT:-720}"
STEAM_WAIT="${THEYS_GONE_LAB_STEAM_WAIT:-60}"
PASTA="${THEYS_GONE_LAB_PASTA:-$(command -v pasta || echo "$LAB/bin/pasta")}"
here="$(cd "$(dirname "$0")" && pwd)"

die() { echo "lab: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null || die "$1 is required"; }

valid_name() { [[ "$1" =~ ^[a-z][a-z0-9-]{0,31}$ ]] || die "instance names are lowercase letters, digits and dashes"; }
dir_of() { valid_name "$1"; echo "$LAB/$1"; }
win64() { echo "$(dir_of "$1")/game/BendGame/Binaries/Win64"; }
unit_of() { echo "theys-gone-lab-$1"; }
running() { systemctl --user is-active --quiet "$(unit_of "$1")"; }

# game_pids <name>: process IDs of this instance's own DaysGone.exe; never another copy's.
game_pids() {
    local name="$1" status pids pid args expected wine_path
    expected="$(win64 "$name")/DaysGone.exe"
    wine_path="Z:${expected//\//\\}"
    if pids="$(pgrep -x DaysGone.exe)"; then
        [ -n "$pids" ] || die "cannot check whether $name is running (no process IDs)"
        for pid in $pids; do
            [[ "$pid" =~ ^[0-9]+$ ]] || die "cannot check whether $name is running (invalid process ID)"
            args="$(ps -ww -p "$pid" -o args=)" || die "cannot inspect game process $pid"
            [ -n "$args" ] || die "cannot inspect game process $pid"
            if [[ "$args" == "$expected" || "$args" == "$expected "* ||
                  "$args" == "$wine_path" || "$args" == "$wine_path "* ]]; then
                echo "$pid"
            fi
        done
    else
        status=$?
        [ "$status" -eq 1 ] || die "cannot check whether $name is running (pgrep status $status)"
    fi
}

require_game_exited() {
    local name="$1" pids
    pids="$(game_pids "$name")" || exit 1
    [ -z "$pids" ] || die "$name is still running; quit the game through its menu first"
}

service_state() {
    local name="$1" state
    state="$(systemctl --user show "$(unit_of "$name")" --property=ActiveState --value)" ||
        die "cannot check $name's lab service"
    case "$state" in
        active|activating|deactivating|reloading|refreshing|inactive|failed) echo "$state" ;;
        *) die "cannot check $name's lab service (state: $state)" ;;
    esac
}

# The gamescope Wayland socket and X display of a running instance, from its gamescope log.
gamescope_socket() {
    sed -n "s/.*Running compositor on wayland display '\([^']*\)'.*/\1/p" "$(dir_of "$1")/gamescope.log" | tail -1
}
# A sandboxed instance has its own network namespace, which hides Xwayland's abstract socket, so its
# display is reached through the socket file in the sandbox's /tmp.
x_display() {
    local dir number
    dir="$(dir_of "$1")"
    number="$(sed -n 's/.*Starting Xwayland on :\([0-9]*\).*/\1/p' "$dir/gamescope.log" | tail -1)"
    [ -n "$number" ] || return 0
    if [ -S "$dir/tmp/.X11-unix/X$number" ]; then
        echo "unix:$dir/tmp/.X11-unix/X$number"
    else
        echo ":$number"
    fi
}

xauthority() {
    systemctl --user show-environment | sed -n 's/^XAUTHORITY=//p' | tail -1
}

run_x11() {
    local display="${1:?display}" authority
    shift
    authority="$(xauthority)"
    [ -n "$authority" ] && [ -r "$authority" ] || die "Xwayland authorization file is unavailable"
    DISPLAY="$display" XAUTHORITY="$authority" "$@"
}

# SteamID64 of the account a Steam client signs in with next: MostRecent, else AutoLogin, else the newest
# timestamp in loginusers.vdf.
steam_account() {
    python3 - "$1/config/loginusers.vdf" <<'EOF'
import re, sys
try:
    text = open(sys.argv[1], encoding="utf-8").read()
except OSError:
    sys.exit(0)
def flag(body, key):
    return re.search(rf'"{key}"\s*"1"', body) is not None
def stamp(body):
    found = re.search(r'"timestamp"\s*"(\d+)"', body)
    return int(found.group(1)) if found else 0
users = re.findall(r'"(\d{17})"\s*\{([^}]*)\}', text)
for key in ("MostRecent", "AutoLogin"):
    marked = [steam_id for steam_id, body in users if flag(body, key)]
    if marked:
        print(marked[0])
        sys.exit(0)
if users:
    print(max(users, key=lambda user: stamp(user[1]))[0])
EOF
}

# Saves live under Saved/<SteamID64>; they load under any account, so an instance run by another account
# gets a copy of the base copy's saves. Without a signed-in Steam user the game reads Saved/SaveGames
# instead, so that folder gets a copy too.
seed_saves() {
    local dir="$1" account="$2" saved source
    saved="$dir/prefix/pfx/drive_c/users/steamuser/AppData/Local/BendGame/Saved"
    source="$(find "$saved" -mindepth 2 -maxdepth 2 -type d -name SaveGames -printf '%h\n' 2>/dev/null | head -1)"
    [ -n "$source" ] || return 0
    if [ -n "$account" ] && [ ! -d "$saved/$account" ]; then
        cp -a --reflink=auto "$source" "$saved/$account"
        echo "copied saves from $(basename "$source") for account $account"
    fi
    if [ ! -d "$saved/SaveGames" ]; then
        cp -a --reflink=auto "$source/SaveGames" "$saved/SaveGames"
        echo "copied saves from $(basename "$source") for a game without a Steam user"
    fi
}

# SteamStub stops the game with "Application load error 6:0000065432" unless the Steam client that
# launches it lists the game as installed, so a sandboxed client gets its own reflink copy of the base
# game, the desktop's app manifest and a library entry. Nothing is written to the desktop's library.
register_game() {
    local steam="$1/.local/share/Steam" manifest="$STEAM_ROOT/steamapps/appmanifest_$APP_ID.acf" installdir
    [ -f "$steam/steamapps/appmanifest_$APP_ID.acf" ] && return 0
    [ -f "$manifest" ] || die "no Days Gone app manifest at $manifest"
    [ -f "$steam/steamapps/libraryfolders.vdf" ] || die "$1's Steam client has no library yet (run lab.sh steam-login $1)"
    installdir="$(sed -n 's/^[[:space:]]*"installdir"[[:space:]]*"\([^"]*\)".*/\1/p' "$manifest")"
    [ -n "$installdir" ] || die "no installdir in $manifest"
    mkdir -p "$steam/steamapps/common"
    [ -e "$steam/steamapps/common/$installdir" ] || cp -a --reflink=always "$BASE/game" "$steam/steamapps/common/$installdir"
    grep -v '"LastOwner"' "$manifest" > "$steam/steamapps/appmanifest_$APP_ID.acf"
    python3 - "$steam/steamapps/libraryfolders.vdf" "$APP_ID" <<'EOF'
import re, sys
path, app = sys.argv[1], sys.argv[2]
text = open(path, encoding="utf-8").read()
if f'"{app}"' not in text:
    text, count = re.subn(r'("apps"\s*\{)', rf'\1\n\t\t\t"{app}"\t\t"0"', text, count=1)
    if not count:
        sys.exit(f"no apps block in {path}")
    open(path, "w", encoding="utf-8").write(text)
EOF
    echo "registered Days Gone with the Steam client in $1"
}

cmd_create() {
    local name="${1:?instance name}" dir
    dir="$(dir_of "$name")"
    [ -e "$dir" ] && die "$dir already exists (lab.sh destroy $name first)"
    [ -f "$BASE/game/BendGame/Binaries/Win64/DaysGone.exe" ] || die "no isolated game copy at $BASE/game"
    [ -d "$BASE/prefix/pfx" ] || die "no isolated Proton prefix at $BASE/prefix"
    mkdir -p "$dir"
    # A reflink clone shares blocks with the base until either side writes; it fails rather than
    # silently making a 60 GB full copy on filesystems without reflinks.
    cp -a --reflink=always "$BASE/game" "$dir/game"
    cp -a --reflink=always "$BASE/prefix" "$dir/prefix"
    rm -f "$(win64 "$name")"/TheysGone*.txt "$(win64 "$name")/TheysGone.log"
    echo "created $dir from $BASE"
}

cmd_destroy() {
    local name="${1:?instance name}" dir state
    dir="$(dir_of "$name")"
    require_game_exited "$name"
    state="$(service_state "$name")"
    [[ "$state" == inactive || "$state" == failed ]] || die "$name's lab service is still active (lab.sh stop $name first)"
    [ -d "$dir" ] || die "no instance $name"
    [[ "$dir" == "$LAB"/* ]] || die "refusing to remove $dir"
    rm -rf --one-file-system "$dir"
    echo "destroyed $name"
}

# Sets [Coop] (or another section with Section.Key=value) INI keys of an instance.
cmd_config() {
    local name="${1:?instance name}" ini
    shift
    ini="$(win64 "$name")/TheysGone.ini"
    [ -d "$(dirname "$ini")" ] || die "no instance $name"
    [ -f "$ini" ] || printf '[Coop]\n' > "$ini"
    for pair in "$@"; do
        local key="${pair%%=*}" value="${pair#*=}" section=Coop
        [[ "$pair" == *=* ]] || die "expected Key=value, got $pair"
        if [[ "$key" == *.* ]]; then section="${key%%.*}"; key="${key#*.}"; fi
        [[ "$section$key" =~ ^[A-Za-z0-9]+$ ]] || die "invalid key $pair"
        python3 - "$ini" "$section" "$key" "$value" <<'EOF'
import sys
path, section, key, value = sys.argv[1:]
lines = open(path, encoding="utf-8").read().splitlines()
out, current, done = [], None, False
for line in lines:
    stripped = line.strip()
    if stripped.startswith("[") and stripped.endswith("]"):
        if current == section and not done:
            out.append(f"{key}={value}")
            done = True
        current = stripped[1:-1]
    elif current == section and stripped.split("=", 1)[0].strip() == key and not done:
        line, done = f"{key}={value}", True
    out.append(line)
if not done:
    if current != section:
        out.append(f"[{section}]")
    out.append(f"{key}={value}")
open(path, "w", encoding="utf-8").write("\n".join(out) + "\n")
EOF
    done
    local keys=()
    for pair in "$@"; do keys+=("${pair%%=*}"); keys[-1]="${keys[-1]#*.}"; done
    grep -E "^($(IFS='|'; echo "${keys[*]}"))=" "$ini" || true
}

cmd_deploy() {
    local name="${1:?instance name}" asi="${2:?path to TheysGone.asi}"
    [ -f "$asi" ] || die "no file $asi"
    install -m 0644 "$asi" "$(win64 "$name")/TheysGone.asi.new"
    mv -f "$(win64 "$name")/TheysGone.asi.new" "$(win64 "$name")/TheysGone.asi"
    sha256sum "$(win64 "$name")/TheysGone.asi"
}

# start <name> [--steam-home DIR]
cmd_start() {
    local name="${1:?instance name}" dir steam_home="" inner state token
    local supervisor="${THEYS_GONE_LAB_EXIT_SUPERVISOR:-}"
    shift
    while [ $# -gt 0 ]; do
        case "$1" in
            --steam-home) steam_home="${2:?}"; shift 2 ;;
            *) die "unknown option $1" ;;
        esac
    done
    need gamescope
    dir="$(dir_of "$name")"
    [ -d "$dir" ] || die "no instance $name"
    require_game_exited "$name"
    state="$(service_state "$name")"
    [[ "$state" == inactive || "$state" == failed ]] || die "$name's lab service is already running"
    [ -z "$supervisor" ] || [ -f "$supervisor" ] || die "no exit supervisor at $supervisor"
    if [ -n "$steam_home" ]; then
        register_game "$steam_home"
        seed_saves "$dir" "$(steam_account "$steam_home/.local/share/Steam")"
    else
        seed_saves "$dir" "$(steam_account "$STEAM_ROOT")"
    fi
    : > "$dir/gamescope.log"
    local launch=(env STEAM_COMPAT_DATA_PATH="$dir/prefix" STEAM_COMPAT_APP_ID=$APP_ID SteamAppId=$APP_ID
                  SteamGameId=$APP_ID WINEDLLOVERRIDES=version=native,builtin)
    local executable=("$(win64 "$name")/DaysGone.exe")
    rm -f "$dir/exit-token"
    if [ -n "$supervisor" ]; then
        token="$(cat /proc/sys/kernel/random/uuid)"
        [[ "$token" =~ ^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$ ]] ||
            die "cannot generate exit supervision token"
        install -m 0755 "$supervisor" "$dir/exit-supervisor.exe"
        printf '%s\n' "$token" > "$dir/exit-token"
        local child="${executable[0]}" report="$dir/exit-$token.txt"
        executable=("$dir/exit-supervisor.exe" "Z:${child//\//\\}" "Z:${report//\//\\}" "$token")
    fi
    local game=("$RUNTIME" --verb=waitforexitandrun -- "$PROTON" run "${executable[@]}")
    local scope=(gamescope --backend headless -w "$WIDTH" -h "$HEIGHT" -W "$WIDTH" -H "$HEIGHT" --)
    if [ -z "$steam_home" ]; then
        # Uses the desktop's own Steam client and account.
        rm -rf "$dir/tmp"
        inner=("${launch[@]}" STEAM_COMPAT_CLIENT_INSTALL_PATH="$STEAM_ROOT" "${game[@]}")
        systemd-run --user --unit="$(unit_of "$name")" --collect --working-directory="$(win64 "$name")" \
            -p StandardOutput="truncate:$dir/gamescope.log" -p StandardError="append:$dir/gamescope.log" \
            "${scope[@]}" "${inner[@]}" >/dev/null
    else
        need bwrap
        [ -x "$steam_home/.local/share/Steam/steam.sh" ] || die "no Steam client in $steam_home (run lab.sh steam-login $steam_home)"
        [ -x "$PASTA" ] || die "pasta (from passt) is required for --steam-home; install passt or put pasta in $LAB/bin"
        # One sandbox holds this instance's Steam client and game: a private /tmp, /dev/shm and SysV IPC
        # keep Steam's single-instance lock apart from the desktop's. Games reach their Steam client over
        # TCP 127.0.0.1:57343, which only the first client to start can bind, so pasta gives the sandbox
        # its own network namespace with internet access and no port mirroring to the host. pasta runs
        # it as root in a user namespace, which Steam refuses, so bwrap maps the real user back. bwrap's
        # user namespace shows the host's root-owned /tmp/.X11-unix as foreign, which gamescope
        # rejects, so the sandbox gets its own; x_display reaches it through the socket file. Steam
        # resolves names itself from resolv.conf, whose host stub (127.0.0.53) the namespace cannot
        # reach; without DNS the client stays logged off while games still see its cached user.
        rm -rf "$dir/tmp"
        mkdir -p "$dir/tmp/.X11-unix"
        chmod 1777 "$dir/tmp" "$dir/tmp/.X11-unix"
        printf 'nameserver 10.89.0.1\n' >"$dir/resolv.conf"
        # The game's own UDP port is forwarded in from the host's loopback; the sandbox reaches the host's
        # loopback (other lab games and test peers) through the gateway address.
        local udp=none port
        port="$(sed -n 's/^Port=\([0-9]\{1,5\}\)\r\?$/\1/p' "$(win64 "$name")/TheysGone.ini" 2>/dev/null | head -n1)"
        [ -n "$port" ] && udp="127.0.0.1/$port"
        local sandbox=("$PASTA" --foreground --quiet --config-net --address 10.89.0.2 --netmask 24
                       --gateway 10.89.0.1 --dns-forward 10.89.0.1 -t none -u "$udp" -T none -U none --
                       bwrap --unshare-user --uid "$(id -u)" --gid "$(id -g)"
                       --dev-bind / / --ro-bind "$dir/resolv.conf" /etc/resolv.conf
                       --bind "$dir/tmp" /tmp --tmpfs /dev/shm
                       --unshare-ipc --die-with-parent --setenv HOME "$steam_home")
        local script
        script="$(printf '%q ' "$steam_home/.local/share/Steam/steam.sh" -silent -nofriendsui -no-browser) >\"\$LAB_DIR/steam.log\" 2>&1 & sleep $STEAM_WAIT; exec $(printf '%q ' "${launch[@]}" STEAM_COMPAT_CLIENT_INSTALL_PATH="$steam_home/.local/share/Steam" "${game[@]}")"
        systemd-run --user --unit="$(unit_of "$name")" --collect --working-directory="$(win64 "$name")" \
            --setenv=LAB_DIR="$dir" \
            -p StandardOutput="truncate:$dir/gamescope.log" -p StandardError="append:$dir/gamescope.log" \
            "${sandbox[@]}" -- "${scope[@]}" bash -c "$script" >/dev/null
    fi
    for _ in $(seq 1 60); do
        [ -n "$(x_display "$name")" ] && [ -n "$(gamescope_socket "$name")" ] && break
        sleep 1
    done
    echo "started $name: display $(x_display "$name"), gamescope socket $(gamescope_socket "$name")"
}

cmd_stop() {
    local name="${1:?instance name}" state working_directory token dir
    require_game_exited "$name"
    state="$(service_state "$name")"
    if [[ "$state" != inactive && "$state" != failed ]]; then
        working_directory="$(systemctl --user show "$(unit_of "$name")" --property=WorkingDirectory --value)" ||
            die "cannot check $name's lab service working directory"
        [[ "$working_directory" == "$(win64 "$name")" ]] ||
            die "$name's lab service belongs to a different instance; refusing to stop it"
        require_game_exited "$name"
        dir="$(dir_of "$name")"
        if [ -e "$dir/exit-token" ]; then
            token="$(cat "$dir/exit-token")"
            [[ "$token" =~ ^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$ ]] ||
                die "invalid exit supervision token for $name"
            [ -f "$dir/exit-$token.txt" ] || die "waiting for $name's exit supervisor report"
        fi
        systemctl --user stop "$(unit_of "$name")" || die "cannot stop $name's lab service"
        state="$(service_state "$name")"
        [[ "$state" == inactive || "$state" == failed ]] || die "$name's lab service did not exit"
    fi
    require_game_exited "$name"
    echo "$name is not running"
}

# crash <name>: SIGKILL the instance's own game to test an abrupt drop-out; its lab service stays up.
cmd_crash() {
    local name="${1:?instance name}" pids
    pids="$(game_pids "$name")" || exit 1
    [ -n "$pids" ] || die "$name is not running"
    # shellcheck disable=SC2086
    kill -KILL $pids || die "cannot kill $name's game"
    for _ in $(seq 1 30); do
        pids="$(game_pids "$name")" || exit 1
        [ -z "$pids" ] && { echo "killed $name's game"; return; }
        sleep 1
    done
    die "$name's game did not exit after SIGKILL"
}

# key <name> <xdotool key names...>, sent to the instance's own X display only.
cmd_key() {
    local name="${1:?instance name}" display
    shift
    need xdotool
    display="$(x_display "$name")"
    [ -n "$display" ] || die "$name has no display (is it running?)"
    run_x11 "$display" xdotool key "$@"
}

# hold <name> <key> [seconds]: the game polls held keys, so a plain key tap can be missed.
cmd_hold() {
    local name="${1:?instance name}" key="${2:?key}" seconds="${3:-0.4}" display
    need xdotool
    display="$(x_display "$name")"
    [ -n "$display" ] || die "$name has no display (is it running?)"
    run_x11 "$display" xdotool keydown "$key" sleep "$seconds" keyup "$key"
}

cmd_focus() {
    local name="${1:?instance name}" display window
    need xprop
    need xdotool
    display="$(x_display "$name")"
    [ -n "$display" ] || die "$name has no display (is it running?)"
    run_x11 "$display" xprop -root GAMESCOPE_FOCUSED_APP GAMESCOPE_FOCUSED_WINDOW _NET_ACTIVE_WINDOW
    window="$(run_x11 "$display" xdotool getwindowfocus)"
    echo "X_INPUT_FOCUS=$window"
    run_x11 "$display" xprop -id "$window" WM_CLASS WM_NAME _NET_WM_NAME _NET_WM_PID STEAM_GAME
}

cmd_shot() {
    local name="${1:?instance name}" out="${2:?output png}" socket dir shot
    need gamescopectl
    socket="$(gamescope_socket "$name")"
    [ -n "$socket" ] || die "$name has no gamescope socket (is it running?)"
    # gamescopectl talks to GAMESCOPE_WAYLAND_DISPLAY (default gamescope-0), not WAYLAND_DISPLAY, and the
    # compositor writes the file itself, so a sandboxed instance would write into its private /tmp. Use a
    # path both sides see.
    dir="$(dir_of "$name")"
    shot="$dir/screenshot-$$.png"
    rm -f "$shot"
    GAMESCOPE_WAYLAND_DISPLAY="$socket" WAYLAND_DISPLAY="$socket" gamescopectl screenshot "$shot" >/dev/null
    for _ in $(seq 1 50); do
        if [ -s "$shot" ] && tail -c 12 "$shot" | grep -q IEND; then
            mv -f "$shot" "$out"
            echo "$out"
            return 0
        fi
        sleep 0.2
    done
    rm -f "$shot"
    die "no screenshot from $name"
}

cmd_debug() {
    local name="${1:?instance name}"
    shift
    python3 "$here/../debug_control.py" --game-dir "$(win64 "$name")" "$@"
}

cmd_log() {
    local name="${1:?instance name}"
    shift
    if [ $# -eq 0 ]; then set -- -n 40; fi
    tail "$@" "$(win64 "$name")/TheysGone.log"
}

# Passes the title splash and loads the newest save; waits until the player has health.
cmd_enter() {
    local name="${1:?instance name}" log timeout="${2:-600}" start ready="" stall="${THEYS_GONE_LAB_STALL:-120}"
    log="$(win64 "$name")/TheysGone.log"
    start=$SECONDS
    # The world and player controller load behind the title splash.
    until grep -q "local controller:" "$log" 2>/dev/null; do
        [ $((SECONDS - start)) -lt "$timeout" ] || die "$name: the game did not load after ${timeout}s"
        # Known lab hang: the plugin log stops after network startup and the first plugin tick (perf,
        # normally ~5 s later) never comes. The plugin truncates its log at startup, so the timer restarts
        # whenever the network line is absent.
        if grep -qE "network: (Steam ready|UDP port [0-9]+ open)" "$log" 2>/dev/null; then
            ready="${ready:-$SECONDS}"
            if ! grep -q "\] perf: " "$log" && [ $((SECONDS - ready)) -ge "$stall" ]; then
                die "$name: startup stall: network ready but no plugin tick after ${stall}s; game left running"
            fi
        else
            ready=""
        fi
        sleep 3
    done
    until cmd_debug "$name" continue-title 2>/dev/null | grep -q '^ok'; do
        [ $((SECONDS - start)) -lt "$timeout" ] || die "$name: Continue never became available"
        # Down can dismiss the splash without confirming a potentially unsafe title-menu row.
        if grep -q "native ui: Continue refused" "$log"; then
            die "$name: the title menu offers no Continue (no saves for this Steam account?)"
        fi
        cmd_key "$name" Down
        sleep 6
    done
    while :; do
        local offset line health
        offset="$(wc -c < "$log")"
        if cmd_debug "$name" status >/dev/null 2>&1; then
            line="$(tail -c "+$((offset + 1))" "$log" | grep 'debug: status' | tail -1 || true)"
            if [[ "$line" =~ playerHealth=([-+]?[0-9]+([.][0-9]+)?) ]]; then
                health="${BASH_REMATCH[1]}"
                if awk -v health="$health" 'BEGIN { exit !(health > 0) }'; then
                    echo "$name in gameplay: ${line#*debug: }"
                    return 0
                fi
            fi
        fi
        [ $((SECONDS - start)) -lt "$timeout" ] || die "$name: no gameplay after ${timeout}s"
        sleep 5
    done
}

# One-time: runs a sandboxed Steam client with its own data on the desktop so you can sign in to a
# second Steam account. Close it from its tray or the Steam menu when signed in.
cmd_steam_login() {
    local home="${1:?directory for the sandboxed Steam client}"
    need bwrap
    mkdir -p "$home"
    if [ ! -x "$home/.local/share/Steam/steam.sh" ]; then
        mkdir -p "$home/.local/share/Steam"
        tar -xf /usr/lib/steam/bootstraplinux_ubuntu12_32.tar.xz -C "$home/.local/share/Steam" ||
            die "could not unpack the Steam bootstrap"
    fi
    bwrap --dev-bind / / --tmpfs /tmp --bind /tmp/.X11-unix /tmp/.X11-unix --tmpfs /dev/shm --unshare-ipc \
        --die-with-parent --setenv HOME "$home" -- "$home/.local/share/Steam/steam.sh"
}

cmd_list() {
    [ -d "$LAB" ] || { echo "no lab at $LAB"; return 0; }
    for dir in "$LAB"/*/; do
        [ -d "$dir/game" ] || continue
        local name
        name="$(basename "$dir")"
        printf '%-12s %-8s %s\n' "$name" "$(running "$name" && echo running || echo stopped)" \
            "$(running "$name" && echo "display $(x_display "$name") socket $(gamescope_socket "$name")")"
    done
}

cmd_help() {
    cat <<EOF
lab.sh - headless Days Gone instances (lab: $LAB, base: $BASE)

  create <name>                  reflink-clone the base game copy and prefix
  config <name> Key=value...     set TheysGone.ini keys ([Coop] unless Section.Key=value)
  deploy <name> <TheysGone.asi>  install a build
  start <name> [--steam-home D]  run in headless gamescope; with --steam-home, inside a bwrap
                                 sandbox with that directory's Steam client and account
  enter <name> [timeout]         pass the title splash, Continue, wait for gameplay
  key <name> <keys...>           xdotool keys to the instance's own display
  hold <name> <key> [seconds]    hold a key (default 0.4 s); use for game controls
  focus <name>                   read the instance's Xwayland focus properties
  shot <name> <out.png>          screenshot through gamescope
  debug <name> <command> [...]   tools/debug_control.py against the instance
  log <name> [tail args]         show TheysGone.log
  stop <name>                    stop lab helpers only after the game has exited; never kills the game
  crash <name>                   SIGKILL the instance's own game to simulate a crash
  destroy <name> | list
  steam-login <dir>              one-time: sign a sandboxed Steam client in to another account
EOF
}

command="${1:-help}"
shift || true
case "$command" in
    create|destroy|config|deploy|start|stop|crash|key|hold|focus|shot|debug|log|enter|list|help) "cmd_$command" "$@" ;;
    steam-login) cmd_steam_login "$@" ;;
    *) die "unknown command $command (lab.sh help)" ;;
esac
