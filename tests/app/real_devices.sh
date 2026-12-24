#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# The program allows itself the real camera, microphone and position; with --demo or --mock it does not. None of them is
# used here: the window stays closed and the core never starts, as the directory for its key cannot be created.
#
# Usage (on the test bus): real_devices.sh <teleling executable> <a test program> <work directory>
set -u
TELELING=$1
TEST_PROGRAM=$2
WORK=$3
pid=
fail() {
    [ -n "$pid" ] && kill "$pid" 2>/dev/null
    echo "FAIL: $*"
    cat "$WORK"/*.log 2>/dev/null
    exit 1
}
[ -n "${TELELING_TEST_BUS:-}" ] && [ "$TELELING_TEST_BUS" = "${DBUS_SESSION_BUS_ADDRESS:-}" ] || fail "not on the test bus"

# The part that cuts tests off from the session is in the test programs only: in teleling it would cut off the user.
grep -q TELELING_TEST_BUS "$TEST_PROGRAM" || fail "isolate.cpp is missing in the tests"
grep -q TELELING_TEST_BUS "$TELELING" && fail "isolate.cpp is in teleling"

rm -rf "$WORK"
mkdir -p "$WORK/config" "$WORK/data" "$WORK/cache" "$WORK/state" "$WORK/runtime"
chmod 700 "$WORK/runtime"
: > "$WORK/file"
export XDG_CONFIG_HOME="$WORK/config" XDG_DATA_HOME="$WORK/data" XDG_CACHE_HOME="$WORK/cache" XDG_STATE_HOME="$WORK/state"
export XDG_RUNTIME_DIR="$WORK/runtime" QT_QPA_PLATFORM=offscreen
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent PIPEWIRE_REMOTE=nonexistent PULSE_SERVER=unix:/nonexistent
unset WAYLAND_DISPLAY DISPLAY TELELING_CAMERA_SOURCE TELELING_VOICE_SOURCE TELELING_LOCATION_SOURCE QT_LOGGING_RULES

# run <log> <line to wait for> <arguments>
run() {
    log=$WORK/$1.log
    line=$2
    shift 2
    "$TELELING" --background "$@" > "$log" 2>&1 &
    pid=$!
    i=0
    while ! grep -q "$line" "$log" && [ $i -lt 150 ]; do sleep 0.1; i=$((i + 1)); done
    grep -q "$line" "$log" || fail "$*: no \"$line\""
    kill "$pid"
    wait "$pid" 2>/dev/null
    pid=
}
real="camera, microphone and position: real"
run real "$real" --no-wallet --data-dir "$WORK/file/data"
for option in --demo --mock; do
    run "sample$option" "Teleling.*starting" "$option"
    grep -q "camera, microphone and position" "$WORK/sample$option.log" && fail "$option uses real devices"
done
echo "PASS"
