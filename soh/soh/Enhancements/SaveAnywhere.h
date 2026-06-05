#ifndef SAVE_ANYWHERE_H
#define SAVE_ANYWHERE_H

// SOH [SaveAnywhere]
// A persistable, save-file-safe "save anywhere" system, separate from the in-memory frame-perfect
// save states (F5/F7). It stores the savegame (gSaveContext) plus a Farore's-Wind-style respawn point
// (scene/room/position/yaw) to a file on disk, and on load does a real scene reload that drops the
// player at the stored spot. Because it's plain data (no host pointers) it persists across sessions.
//
// Loading a stored state enters "practice mode": while active, the real save file is never written
// (guarded in SaveManager::SaveSection), so using this never touches the player's actual save.

#ifdef __cplusplus

#include <string>
#include <vector>
#include <cstdint>

namespace SohSaveAnywhere {

struct SlotInfo {
    std::string fileName; // file name on disk (relative to the save_anywhere folder)
    std::string name;     // user-facing label
    int32_t sceneNum;
    uint64_t timestamp; // unix seconds
};

// Capture the live game + player position into a new file. Must be called during gameplay.
// Does NOT mutate live game state. Returns true on success.
bool Save(const std::string& name);

// Restore a stored state: load its gSaveContext, warp to the stored spot, and enter practice mode
// (real-file saving suppressed). Must be called during gameplay. Returns true on success.
bool Load(const std::string& fileName);

std::vector<SlotInfo> List();
bool Delete(const std::string& fileName);

// True while a loaded practice state is active. SaveManager checks this to suppress real-file writes.
bool IsPracticeMode();
// Re-enable real saving (called automatically when a real save file is loaded from the file menu).
void ClearPracticeMode();

} // namespace SohSaveAnywhere

#endif // __cplusplus

#endif // SAVE_ANYWHERE_H
