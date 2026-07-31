#pragma once

// SOH [ControllerMemory] Remembers which physical gamepads were actually used (by name) and, on
// the next session, automatically unchecks ("ignores" for port 1) every connected pad that saw no
// use last time. Fixes the perpetual wheel/second-pad-drifts-Link problem without manual
// unchecking in the input editor each boot. See ControllerMemory.cpp.

#ifdef __cplusplus
#include <string>

void RegisterControllerMemory();

namespace ControllerMemory {
// Display helpers for the menu widget.
std::string GetLastUsed();
std::string GetLastSessionList();
std::string GetThisSessionList();
// Clears the stored memory (does not change current checkbox states).
void Forget();
} // namespace ControllerMemory
#endif
