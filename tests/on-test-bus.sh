#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Runs a test program on a session bus of its own, without service activation (testbus.conf), and without a system bus.
# 77 (skipped, for ctest) when there can be no such bus; never the bus of the session instead.
#
# Usage: on-test-bus.sh <program> [arguments]
conf=$(dirname "$0")/testbus.conf
unset DBUS_SESSION_BUS_ADDRESS TELELING_TEST_BUS
if ! dbus-run-session --config-file="$conf" -- true; then
    echo "SKIP: no test bus (dbus-run-session)"
    exit 77
fi
# isolate.cpp in each test program takes only the bus named here.
exec dbus-run-session --config-file="$conf" -- \
    sh -c 'TELELING_TEST_BUS=$DBUS_SESSION_BUS_ADDRESS exec "$@"' sh "$@"
