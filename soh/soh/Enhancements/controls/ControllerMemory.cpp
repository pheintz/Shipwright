#include "ControllerMemory.h"
#include <libultraship/libultraship.h>
#include <SDL2/SDL.h>
#include "soh/cvar_prefixes.h"
#include "soh/Enhancements/game-interactor/GameInteractor.h"

#include <string>
#include <unordered_set>
#include <unordered_map>
#include <sstream>

// SOH [ControllerMemory]
//
// The input editor's per-pad checkboxes are ConnectedPhysicalDeviceManager port-ignore entries
// keyed by SDL instance id -- in-memory only, and instance ids change every session, so unchecked
// pads come back enabled on every boot. This tracks which pads (by NAME, which is stable across
// sessions) actually produced input, persists that set in CVars, and on the next session ignores
// every port-1 pad whose name saw no use last time. Usage is only sampled from pads that are
// currently enabled for port 1, so a deliberately unchecked pad can't re-earn its checkbox by
// having buttons pressed (cats, wheels, desk clutter).
//
// Limitations: two identical pads share a name and are treated as one. The rule is applied once
// per SDL instance id, so manually re-checking a pad mid-session sticks (until it reconnects).

namespace {

constexpr const char* kCvarEnabled = CVAR_SETTING("ControllerMemory.Enabled");
constexpr const char* kCvarSession = CVAR_SETTING("ControllerMemory.SessionDevices");
constexpr const char* kCvarLastUsed = CVAR_SETTING("ControllerMemory.LastUsed");
constexpr int16_t kAxisActivityThreshold = 8000; // of 32767; triggers/sticks rest near 0

std::unordered_set<std::string> sLastSession; // names used during the PREVIOUS session
std::unordered_set<std::string> sThisSession; // names used so far THIS session
std::unordered_set<int32_t> sProcessedIds;    // instance ids the startup rule already ran for
std::string sLastUsedName;
bool sLoaded = false;

std::unordered_set<std::string> SplitNames(const std::string& joined) {
    std::unordered_set<std::string> out;
    std::stringstream ss(joined);
    std::string item;
    while (std::getline(ss, item, '\n')) {
        if (!item.empty()) {
            out.insert(item);
        }
    }
    return out;
}

std::string JoinNames(const std::unordered_set<std::string>& names) {
    std::string out;
    for (const std::string& n : names) {
        if (!out.empty()) {
            out += '\n';
        }
        out += n;
    }
    return out;
}

void PersistThisSession() {
    CVarSetString(kCvarSession, JoinNames(sThisSession).c_str());
    CVarSetString(kCvarLastUsed, sLastUsedName.c_str());
    CVarSave();
}

void OnFrame() {
    if (!CVarGetInteger(kCvarEnabled, 1)) {
        return;
    }
    auto controlDeck = Ship::Context::GetInstance()->GetControlDeck();
    if (controlDeck == nullptr) {
        return;
    }
    auto deviceManager = controlDeck->GetConnectedPhysicalDeviceManager();
    if (deviceManager == nullptr) {
        return;
    }

    if (!sLoaded) {
        sLastSession = SplitNames(CVarGetString(kCvarSession, ""));
        sLastUsedName = CVarGetString(kCvarLastUsed, "");
        sLoaded = true;
    }

    auto names = deviceManager->GetConnectedSDLGamepadNames();

    // Startup / hotplug rule, applied once per instance id: a pad whose name earned no use last
    // session (and none this session) starts unchecked for port 1. Never applied when it would
    // leave port 1 with no enabled pad at all (fresh memory, all-new hardware).
    for (const auto& [instanceId, name] : names) {
        if (sProcessedIds.count(instanceId)) {
            continue;
        }
        sProcessedIds.insert(instanceId);
        if (sLastSession.empty()) {
            continue; // first run / forgotten memory: leave everything as-is
        }
        bool wasUsed = sLastSession.count(name) || sThisSession.count(name);
        if (wasUsed) {
            continue;
        }
        bool anyKnownPadConnected = false;
        for (const auto& [otherId, otherName] : names) {
            if (sLastSession.count(otherName) || sThisSession.count(otherName)) {
                anyKnownPadConnected = true;
                break;
            }
        }
        if (anyKnownPadConnected) {
            deviceManager->IgnoreInstanceIdForPort(0, instanceId);
        }
    }

    // Usage tracking: only pads currently ENABLED for port 1 can register activity.
    for (const auto& [instanceId, gamepad] : deviceManager->GetConnectedSDLGamepadsForPort(0)) {
        if (gamepad == nullptr) {
            continue;
        }
        bool active = false;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && !active; b++) {
            active = SDL_GameControllerGetButton(gamepad, (SDL_GameControllerButton)b) != 0;
        }
        for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX && !active; a++) {
            active = abs(SDL_GameControllerGetAxis(gamepad, (SDL_GameControllerAxis)a)) > kAxisActivityThreshold;
        }
        if (!active) {
            continue;
        }
        auto nameIt = names.find(instanceId);
        if (nameIt == names.end()) {
            continue;
        }
        bool changed = sThisSession.insert(nameIt->second).second;
        if (sLastUsedName != nameIt->second) {
            sLastUsedName = nameIt->second;
            changed = true;
        }
        if (changed) {
            PersistThisSession();
        }
    }
}

} // namespace

void RegisterControllerMemory() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnGameFrameUpdate>(OnFrame);
}

namespace ControllerMemory {

std::string GetLastUsed() {
    return CVarGetString(kCvarLastUsed, "");
}

std::string GetLastSessionList() {
    std::string joined = sLoaded ? JoinNames(sLastSession) : CVarGetString(kCvarSession, "");
    for (char& c : joined) {
        if (c == '\n') {
            c = ',';
        }
    }
    return joined;
}

std::string GetThisSessionList() {
    std::string joined = JoinNames(sThisSession);
    for (char& c : joined) {
        if (c == '\n') {
            c = ',';
        }
    }
    return joined;
}

void Forget() {
    sLastSession.clear();
    sThisSession.clear();
    sLastUsedName.clear();
    CVarSetString(kCvarSession, "");
    CVarSetString(kCvarLastUsed, "");
    CVarSave();
}

} // namespace ControllerMemory
