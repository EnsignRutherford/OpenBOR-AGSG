#!/bin/sh

set -u

APP_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd) || {
    printf '%s\n' "OpenBOR launcher: cannot determine the bundle directory." >&2
    exit 1
}
LOG_DIR="$APP_DIR/Logs"
LOG_FILE="$LOG_DIR/OpenBOR-launch.log"

mkdir -p "$LOG_DIR" || {
    printf '%s\n' "OpenBOR launcher: cannot create $LOG_DIR." >&2
    exit 1
}
cd "$APP_DIR" || {
    printf '%s\n' "OpenBOR launcher: cannot enter $APP_DIR." >&2
    exit 1
}

{
    found_pak=0
    printf '\n=== OpenBOR launcher %s ===\n' "$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null || true)"
    printf 'Working directory: %s\n' "$PWD"
    printf 'PAK directory: %s\n' "$APP_DIR/Paks"
    for pak in "$APP_DIR"/Paks/*.[Pp][Aa][Kk]; do
        [ -f "$pak" ] || continue
        found_pak=1
        printf 'PAK: %s (%s bytes)\n' "${pak##*/}" "$(wc -c < "$pak")"
    done
    [ "$found_pak" -eq 1 ] || printf '%s\n' 'PAK: none found.'
} >>"$LOG_FILE"

if [ ! -x "$APP_DIR/OpenBOR" ]; then
    printf '%s\n' "OpenBOR launcher: executable missing or not executable: $APP_DIR/OpenBOR" | tee -a "$LOG_FILE" >&2
    exit 1
fi

./OpenBOR "$@" >>"$LOG_FILE" 2>&1
status=$?
if [ "$status" -ne 0 ]; then
    printf 'OpenBOR exited with status %s. See %s\n' "$status" "$LOG_FILE" | tee -a "$LOG_FILE" >&2
fi
exit "$status"
