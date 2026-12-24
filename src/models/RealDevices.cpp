// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RealDevices.h"

#include "log/LogCategories.h"

#include <atomic>

namespace
{
std::atomic<bool> s_allowed{false};
std::atomic<bool> s_forbidden{false};
}

bool RealDevices::allowed()
{
    return s_allowed && !s_forbidden;
}

void RealDevices::allow()
{
    s_allowed = true;
    // tests/app/real_devices.sh reads this.
    qCInfo(lcUi) << "camera, microphone and position:" << (allowed() ? "real" : "generated");
}

void RealDevices::forbid()
{
    s_forbidden = true;
}
