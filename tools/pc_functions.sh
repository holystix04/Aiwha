#!/bin/sh
# lists every function of the PC release's binaries with Ghidra, for tools/pc_ledger.py:
#   tools/pc_functions.sh [binary ...]      default: every binary the ledger covers
# writes ~/.cache/aiwha/pc/functions/<binary>.csv. takes about 20 minutes, most of it engine.dll.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
cache="${AIWHA_CACHE:-$HOME/.cache/aiwha}"
system="$cache/steam/GameData/System"
ghidra="${GHIDRA_INSTALL_DIR:-}"
for d in "$ghidra" /opt/ghidra "$HOME/.local/opt/ghidra"; do
    [ -n "$d" ] && [ -x "$d/support/analyzeHeadless" ] && ghidra="$d" && break
done
[ -x "$ghidra/support/analyzeHeadless" ] || { echo "Ghidra was not found (set GHIDRA_INSTALL_DIR)" >&2; exit 1; }
[ -z "$JAVA_HOME" ] && [ -x "$HOME/.local/opt/java/bin/java" ] && export JAVA_HOME="$HOME/.local/opt/java"
[ $# -gt 0 ] || set -- engine.dll core.dll ctgame.dll windrv.dll d3ddrv.dll ipdrv.dll xinterface.dll ctmarkers.dll \
    xgame.dll gameplay.dll alaudio.dll gamespymgr.dll
out="$cache/pc/functions"
logs="$cache/pc/logs"
mkdir -p "$out" "$logs"
# ghidra won't keep a project under a directory whose name starts with a dot, like ~/.cache
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
# one project per binary, so they are analysed in parallel
printf '%s\n' "$@" | xargs -P "${JOBS:-4}" -I{} sh -c '
    m="${1%.*}"
    "$2/support/analyzeHeadless" "$3" "$m" -import "$4/$1" -overwrite -scriptPath "$5/ghidra" \
        -postScript PcFunctions.java "$6/$m.csv" > "$7/$m.log" 2>&1 && echo "$1: $(($(wc -l < "$6/$m.csv") - 1)) functions" \
        || { echo "$1: failed, see $7/$m.log" >&2; exit 1; }
' sh {} "$ghidra" "$work" "$system" "$here" "$out" "$logs"
