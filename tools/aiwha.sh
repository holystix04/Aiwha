#!/bin/sh
# Starts Aiwha from Steam. In the original game's properties, set the launch options to
#
#     "<this file>" -- %command%
#
# Steam puts the original game's own command where %command% is; aiwha ignores what follows the two dashes.
#
# Steam starts its games with its runtime's libraries on the library path. The port is built for the system's own,
# which Steam keeps in SYSTEM_LD_LIBRARY_PATH.
if [ -n "${SYSTEM_LD_LIBRARY_PATH+set}" ]; then
    if [ -n "$SYSTEM_LD_LIBRARY_PATH" ]; then
        export LD_LIBRARY_PATH="$SYSTEM_LD_LIBRARY_PATH"
    else
        unset LD_LIBRARY_PATH
    fi
fi
exec "$(dirname "$(readlink -f "$0")")/aiwha" "$@"
