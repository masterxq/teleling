// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

// Whether this process may use the camera, the microphone and the position of the device. Not unless main() of the
// program allows it: tests, the preview and the demo mode get generated ones instead, whatever page they open.
namespace RealDevices
{
bool allowed();
// By main() of the program, for real use only. Without effect after forbid().
void allow();
// For good (demo mode).
void forbid();
}
