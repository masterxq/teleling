#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# A push while Teleling does not run: D-Bus starts it without a window, and the very call that started it is answered and
# taken as a push. The core never starts, as the directory for its key cannot be created; nothing leaves the machine.
#
# Usage: push_activation.sh <teleling executable> <work directory>
set -u

if [ "${1:-}" = "--inner" ]; then
    WORK=$2
    LOG=$WORK/app.log
    reply=$(timeout 30 gdbus call --session --timeout 25 --dest org.teleling.Teleling \
        --object-path /org/unifiedpush/Connector --method org.unifiedpush.Connector2.Message \
        "{'token': <'test-token'>, 'message': <b'x'>, 'id': <'7'>}" 2>&1)
    sleep 0.5
    [ -f "$WORK/activated.pid" ] && kill "$(cat "$WORK/activated.pid")" 2>/dev/null
    fail() {
        echo "FAIL: $*"
        cat "$LOG" 2>/dev/null
        exit 1
    }
    case $reply in
        *"'id': <'7'>"*) ;;
        *) fail "the push was not taken: $reply" ;;
    esac
    [ "$(grep -c "push received" "$LOG")" = 1 ] || fail "not taken as a push"
    grep -q "creating QML engine" "$LOG" && fail "a push opened the window"
    grep -q "test-token\|push.example.org" "$LOG" && fail "the registration is in the log"
    echo "PASS"
    exit 0
fi

TELELING=$1
WORK=$2
rm -rf "$WORK"
mkdir -p "$WORK/config" "$WORK/data" "$WORK/services" "$WORK/cache" "$WORK/state" "$WORK/runtime"
chmod 700 "$WORK/runtime"
: > "$WORK/file"
# Only Teleling's service can be started on this bus.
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
cat > "$WORK/services/org.teleling.Teleling.service" <<EOF
[D-BUS Service]
Name=org.teleling.Teleling
Exec=/bin/sh -c 'echo \$\$ > "$WORK/activated.pid"; exec "$TELELING" --background --no-wallet --data-dir "$WORK/file/data" >> "$WORK/app.log" 2>&1'
EOF
# Registered in an earlier run.
printf '[Sync]\nPush=push\n' > "$WORK/config/telelingrc"
printf '[Client]\nToken=test-token\nEndpoint=https://push.example.org/1\n' > "$WORK/config/kunifiedpush-org.teleling.Teleling"
export XDG_CONFIG_HOME="$WORK/config" XDG_DATA_HOME="$WORK/data" XDG_CACHE_HOME="$WORK/cache" XDG_STATE_HOME="$WORK/state"
export XDG_RUNTIME_DIR="$WORK/runtime" QT_QPA_PLATFORM=offscreen
export QT_LOGGING_RULES="*.debug=true"
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent PIPEWIRE_REMOTE=nonexistent PULSE_SERVER=unix:/nonexistent
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
exec dbus-run-session --config-file="$WORK/bus.conf" -- /bin/sh "$0" --inner "$WORK"
