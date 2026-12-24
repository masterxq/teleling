// SPDX-License-Identifier: AGPL-3.0-or-later
// Part of every test and preview program (tests/CMakeLists.txt), never of teleling: before main() it cuts the program
// off from the user's session, however it was started. Only the bus of on-test-bus.sh is left to it; portals,
// notifications, the wallet and the audio and camera servers of the session are out of reach.
#include <cstdlib>
#include <cstring>

namespace
{
[[gnu::constructor]] void isolate()
{
    const char *testBus = std::getenv("TELELING_TEST_BUS");
    const char *bus = std::getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!testBus || !*testBus || !bus || std::strcmp(testBus, bus) != 0) {
        // Not unset: libraries would look for the bus in XDG_RUNTIME_DIR.
        setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent", 1);
    }
    setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/nonexistent", 1);
    setenv("PIPEWIRE_REMOTE", "nonexistent", 1);
    setenv("PULSE_SERVER", "unix:/nonexistent", 1);
}
}
