#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# D-Bus activation of the teleling executable on a private session bus (sample data, offscreen, own XDG directories):
#   1. the launcher path: Activate on org.teleling.Teleling starts "teleling --background" through the service file, then shows
#      the window;
#   2. Open (links from the browser) and ActivateAction reach the running instance;
#   3. the autostart path: "teleling --background" started directly owns the name, a second start forwards to it;
#   4. links are not written to the log.
#
# Usage: dbus_activation.sh <teleling executable> <work directory>
set -u

if [ "${1:-}" = "--inner" ]; then
    TELELING=$2
    WORK=$3
    LOG=$WORK/app.log
    first=
    cleanup() {
        [ -f "$WORK/activated.pid" ] && kill "$(cat "$WORK/activated.pid")" 2>/dev/null
        [ -n "$first" ] && kill "$first" 2>/dev/null
    }
    fail() {
        cleanup
        echo "FAIL: $*"
        echo "---- app log"
        cat "$LOG" 2>/dev/null
        exit 1
    }
    call() {
        timeout 15 gdbus call --session --timeout 10 --dest org.teleling.Teleling --object-path /org/teleling/Teleling "$@"
    }
    wait_log() {
        i=0
        while [ $i -lt 100 ]; do
            grep -q "$1" "$LOG" 2>/dev/null && return 0
            sleep 0.1
            i=$((i + 1))
        done
        return 1
    }
    has_name() {
        gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
            --method org.freedesktop.DBus.ListNames | grep -q "'org.teleling.Teleling'"
    }

    # 1. Launcher: not running yet, D-Bus starts it.
    has_name && fail "name owned before the start"
    call --method org.freedesktop.Application.Activate '@a{sv} {}' || fail "Activate via D-Bus activation"
    has_name || fail "org.teleling.Teleling not owned after activation"
    wait_log "creating QML engine" || fail "Activate did not create the window"

    # 2. Links and actions.
    call --method org.freedesktop.Application.Open '["tg://login?token=test-token"]' '@a{sv} {}' || fail "Open"
    wait_log "open requested with 1 link" || fail "Open did not arrive"
    call --method org.freedesktop.Application.ActivateAction 'unknown' '@av []' '@a{sv} {}' || fail "ActivateAction"
    wait_log "action requested" || fail "ActivateAction did not arrive"

    pid=$(cat "$WORK/activated.pid")
    [ -n "$pid" ] || fail "no pid for org.teleling.Teleling"
    kill "$pid"
    i=0
    while has_name && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    has_name && fail "name still owned after the first instance ended"

    # 3. Autostart: started directly in the background, then activated; a second start only forwards.
    : > "$LOG"
    "$TELELING" --mock --background >> "$LOG" 2>&1 &
    first=$!
    i=0
    while ! has_name && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    has_name || fail "autostart instance did not take org.teleling.Teleling"
    grep -q "creating QML engine" "$LOG" && fail "background start created a window"
    call --method org.freedesktop.Application.Activate '@a{sv} {}' || fail "Activate on the autostart instance"
    wait_log "creating QML engine" || fail "Activate did not show the window of the autostart instance"
    timeout 15 "$TELELING" --mock https://t.me/+490000000000 > "$WORK/second.log" 2>&1 \
        || fail "second start did not end cleanly"
    kill -0 "$first" 2>/dev/null || fail "first instance is gone"
    wait_log "link received" || fail "the forwarded link did not arrive"
    # Links carry phone numbers, invitations and log-in tokens: never in the log.
    grep -q "490000000000" "$LOG" && fail "phone number from a link in the log"
    grep -q "test-token" "$WORK"/*.log && fail "log-in token in the log"
    kill "$first"
    wait "$first" 2>/dev/null
    echo "PASS"
    exit 0
fi

TELELING=$1
WORK=$2
rm -rf "$WORK"
mkdir -p "$WORK/config" "$WORK/data" "$WORK/services" "$WORK/cache" "$WORK/runtime"
chmod 700 "$WORK/runtime"
# Only Teleling's service is activatable on this bus, so nothing of the system (portals, wallet) starts in the test.
cat > "$WORK/bus.conf" <<EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=/tmp</listen>
  <auth>EXTERNAL</auth>
  <servicedir>$WORK/services</servicedir>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
EOF
# The bus starts the service with the environment of dbus-run-session.
cat > "$WORK/services/org.teleling.Teleling.service" <<EOF
[D-BUS Service]
Name=org.teleling.Teleling
Exec=/bin/sh -c 'echo \$\$ > "$WORK/activated.pid"; exec "$TELELING" --mock --background >> "$WORK/app.log" 2>&1'
EOF
export XDG_CONFIG_HOME="$WORK/config" XDG_DATA_HOME="$WORK/data" XDG_CACHE_HOME="$WORK/cache"
export XDG_RUNTIME_DIR="$WORK/runtime"
export QT_QPA_PLATFORM=offscreen
export QT_LOGGING_RULES="teleling.*.debug=true"
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent PIPEWIRE_REMOTE=nonexistent PULSE_SERVER=unix:/nonexistent
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
exec dbus-run-session --config-file="$WORK/bus.conf" -- /bin/sh "$0" --inner "$TELELING" "$WORK"
