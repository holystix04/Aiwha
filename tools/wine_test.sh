#!/bin/bash
# Runs the Windows build of the port under Wine with no window on the desktop and no sound, for docs/windows-testing.md.
#
#     tools/wine_test.sh prefix            make the Wine prefix: its own, with no links into the home folder
#     tools/wine_test.sh display           start a display nobody sees that draws on the graphics card (needs sway)
#     tools/wine_test.sh run <command>     run a Windows program, such as: run "$AIWHA_EXE" -windowed
#     tools/wine_test.sh shot <file.png>   what that display shows (needs grim)
#     tools/wine_test.sh stop              stop the prefix's programs and the display
#     tools/wine_test.sh BASEDIR=...       run $AIWHA_EXE with a Linux program's arguments, as smoke_maps.py --exe asks
#
# AIWHA_WINE names the folder everything is in, ~/.cache/aiwha/wine-test by default: prefix/ and the display's
# runtime folder. Keep it short: a Wayland socket's path has room for 107 characters. AIWHA_EXE is the aiwha.exe to
# run. Without the display, programs run in Xvfb, which draws in software, at a few frames a second.
set -eu

ROOT=${AIWHA_WINE:-$HOME/.cache/aiwha/wine-test}
export WINEPREFIX=$ROOT/prefix
export WINEDEBUG=${WINEDEBUG:--all}
# no menu entries or file types on the machine's desktop, and no offers to download mono or gecko
export WINEDLLOVERRIDES=${WINEDLLOVERRIDES:-mscoree,mshtml=;winemenubuilder.exe=d}
export ALSOFT_DRIVERS=${ALSOFT_DRIVERS:-null}
# nothing of the desktop session's: not its display, its sound or its bus
unset DISPLAY WAYLAND_DISPLAY SWAYSOCK HYPRLAND_INSTANCE_SIGNATURE DBUS_SESSION_BUS_ADDRESS PULSE_SERVER

windows_path() {
    case $1 in
        /*) printf 'Z:%s' "$(printf '%s' "$1" | tr / '\\')" ;;
        *) printf '%s' "$1" ;;
    esac
}

display_up() { [ -s "$ROOT/rt/display" ] && [ -s "$ROOT/rt/pid" ] && kill -0 "$(cat "$ROOT/rt/pid")" 2>/dev/null; }

on_display() {
    if display_up; then
        export XDG_RUNTIME_DIR=$ROOT/rt
        DISPLAY=$(cat "$ROOT/rt/display")
        export DISPLAY
        exec "$@"
    fi
    exec xvfb-run -a -s "-screen 0 1920x1080x24" "$@"
}

need_prefix() {
    if [ ! -d "$WINEPREFIX/drive_c" ]; then
        echo "$0: no prefix in $WINEPREFIX. Make it with: $0 prefix" >&2
        exit 2
    fi
}

case ${1:-} in
prefix)
    mkdir -p "$ROOT"
    # nothing is started on the desktop: the prefix is made in xvfb
    xvfb-run -a wineboot -i
    wineserver -w
    # wine links Documents, Desktop and the rest to the home folder's own. empty folders take their place, so nothing
    # a run writes reaches the user's files.
    find "$WINEPREFIX/drive_c/users" -type l | while read -r link; do
        unlink "$link"
        mkdir "$link"
    done
    # a web address the game or a program hands to windows goes to /bin/true, not to the desktop's browser
    xvfb-run -a wine reg add 'HKCU\Software\Wine\WineBrowser' /v Browsers /d true /f > /dev/null
    wineserver -w
    echo "$WINEPREFIX"
    ;;
display)
    if display_up; then
        echo "already up: $(cat "$ROOT/rt/display")"
        exit 0
    fi
    mkdir -p "$ROOT/rt"
    chmod 700 "$ROOT/rt"
    rm -f "$ROOT/rt/display"
    cat > "$ROOT/rt/sway.conf" <<'CONF'
output HEADLESS-1 mode 1920x1080
xwayland force
default_border none
for_window [class=".*"] floating enable
exec sh -c 'echo $DISPLAY > $XDG_RUNTIME_DIR/display'
CONF
    # AIWHA_WINE_GPU=/dev/dri/renderD129 draws on another card
    XDG_RUNTIME_DIR=$ROOT/rt WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 \
        ${AIWHA_WINE_GPU:+env WLR_RENDER_DRM_DEVICE=$AIWHA_WINE_GPU} \
        setsid sway -c "$ROOT/rt/sway.conf" > "$ROOT/rt/sway.log" 2>&1 &
    for _ in $(seq 50); do
        [ -s "$ROOT/rt/display" ] && break
        sleep 0.2
    done
    if ! [ -s "$ROOT/rt/display" ]; then
        echo "$0: sway did not start; see $ROOT/rt/sway.log" >&2
        exit 1
    fi
    # sway is its session's leader, so its pid is the one of the process with this configuration
    pgrep -o -f "^sway -c $ROOT/rt/sway.conf" > "$ROOT/rt/pid"
    echo "up: $(cat "$ROOT/rt/display")"
    ;;
run)
    shift
    need_prefix
    on_display wine "$@"
    ;;
shot)
    XDG_RUNTIME_DIR=$ROOT/rt WAYLAND_DISPLAY=$(basename "$(ls "$ROOT"/rt/wayland-*[0-9] | head -n 1)") exec grim "$2"
    ;;
stop)
    [ -d "$WINEPREFIX/drive_c" ] && wineserver -k || true
    if display_up; then kill "$(cat "$ROOT/rt/pid")"; fi
    rm -f "$ROOT/rt/display" "$ROOT/rt/pid"
    ;;
BASEDIR=* | USERDIR=*)
    # a linux program's command line and environment, with its paths as windows names them
    need_prefix
    unset SDL_VIDEO_DRIVER
    if [ -n "${AIWHA_DUMP_DIR:-}" ]; then
        AIWHA_DUMP_DIR=$(windows_path "$AIWHA_DUMP_DIR")
        export AIWHA_DUMP_DIR
    fi
    arguments=()
    for argument in "$@"; do
        case $argument in
            BASEDIR=* | USERDIR=*) argument=${argument%%=*}=$(windows_path "${argument#*=}") ;;
        esac
        arguments+=("$argument")
    done
    on_display wine "${AIWHA_EXE:?name the aiwha.exe to run}" "${arguments[@]}"
    ;;
*)
    sed -n '2,/^set -eu/{/^#/s/^# \{0,1\}//p}' "$0"
    exit 2
    ;;
esac
