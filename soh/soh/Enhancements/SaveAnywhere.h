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

#include <libultraship/libultraship.h>
#include "soh/cvar_prefixes.h"

namespace SohSaveAnywhere {

// Longest note storable on a spot. Generous enough for a few lines of setup instructions.
constexpr size_t kMaxNoteLength = 1000;

struct SlotInfo {
    std::string fileName; // path on disk relative to save_anywhere ("spot.bin", or "Dungeons/spot.bin" in a folder)
    std::string folder;   // containing folder relative to save_anywhere; "" = root
    std::string name;     // user-facing label
    std::string note;     // free-form instructions, shown on screen when the spot is loaded ("" = none)
    int32_t sceneNum;
    uint64_t timestamp; // unix seconds
};

// Capture the live game + player position into a new file. Must be called during gameplay.
// `folder` ("" = root) is a relative folder under save_anywhere; it is created if missing.
// Does NOT mutate live game state. Returns true on success.
bool Save(const std::string& name, const std::string& folder = "", const std::string& note = "");

// Re-capture the live game into an existing spot, keeping its name, folder and note. For tweak-and-resave
// loops where delete-then-save would cost you the label and the note. Must be called during gameplay.
// Note that any macro attached to the spot keeps playing from the NEW capture, so a re-save moves its start
// state -- callers should say so when one is attached.
bool Overwrite(const std::string& fileName);

// Restore a stored state: load its gSaveContext, warp to the stored spot, and enter practice mode
// (real-file saving suppressed). Must be called during gameplay. Returns true on success.
bool Load(const std::string& fileName);

// Every slot under save_anywhere, including those inside folders (the reserved macro library is skipped).
std::vector<SlotInfo> List();
bool Delete(const std::string& fileName);

// --- Organization -------------------------------------------------------------------------------
// Folders are plain directories under save_anywhere/, so they nest and survive outside the game.
// "macros" at the root is reserved for the standalone macro library and can never be used as a folder.

// All folders (recursive), relative to save_anywhere, '/'-separated and sorted.
std::vector<std::string> ListFolders();
bool CreateFolder(const std::string& folder);
// Removes `folder`. With withContents=false it only succeeds when the folder is already empty.
bool DeleteFolder(const std::string& folder, bool withContents);
// Move a slot (carrying its attached .macro) into `folder` ("" = root). The slot's new relative
// file name is written to outNewFileName when non-null, since moving changes it.
bool MoveToFolder(const std::string& fileName, const std::string& folder, std::string* outNewFileName = nullptr);
// Change a slot's display name; also renames its file (and any attached .macro) to match.
bool Rename(const std::string& fileName, const std::string& newName, std::string* outNewFileName = nullptr);

// --- Notes ---------------------------------------------------------------------------------------
// Each spot can carry a free-form note ("hover here, then backflip"). It is stored after the save
// payload, so files written before notes existed still load and simply report an empty note.

// Replace a spot's note; "" clears it. Truncated to kMaxNoteLength. Returns true on success.
bool SetNote(const std::string& fileName, const std::string& note);
// Note of the most recently loaded spot ("" when it had none, or once dismissed), and the spot's name.
const std::string& GetLoadedNote();
const std::string& GetLoadedNoteTitle();
void ClearLoadedNote();
// Put a note on screen without loading anything, so the panel can be styled against real text.
void PreviewNote(const std::string& title, const std::string& note);

// True while a loaded practice state is active. SaveManager checks this to suppress real-file writes.
bool IsPracticeMode();
// Re-enable real saving (called automatically when a real save file is loaded from the file menu).
void ClearPracticeMode();

} // namespace SohSaveAnywhere

// Cutscene pointer planted when a loaded spot carries none of its own. csCtx.segment is recycled garbage
// while idle -- which is precisely what a wrong warp consumes -- so a spot saved with no cutscene armed would
// otherwise resume against whatever the previous scene happened to leave at that address, and can behave
// differently from one run to the next. Planting a known cutscene makes that starting condition reproducible.
//
// 1 = plant the default (on), 0 = leave csCtx.segment exactly as the scene reload left it, which is the
// vanilla-faithful behaviour and what you want if you are studying what real garbage does.
#define CVAR_SA_DEFAULT_CUTSCENE CVAR_DEVELOPER_TOOLS("SaveAnywhereDefaultCutscene")

namespace SohSaveAnywhere {
// Must be one of valueViewer's injectable paths -- it is planted through CutsceneInjector_PlantPath, which
// resolves it to that table's own literal so the pointer stays recognisable to the injector afterwards.
inline constexpr const char* kDefaultCutscenePath = "__OTR__scenes/shared/spot02_scene/gGraveyardIntroCs";
inline constexpr const char* kDefaultCutsceneName = "Graveyard Intro";
} // namespace SohSaveAnywhere

// CVars for the on-screen note panel's appearance (tuned from Dev Tools -> Save Anywhere).
#define CVAR_NOTE_PANEL(var) CVAR_DEVELOPER_TOOLS("SaveAnywhereNote." var)

enum NotePanelAnchor {
    NOTE_ANCHOR_FREE = 0, // draggable / dockable wherever you put it
    NOTE_ANCHOR_LEFT = 1, // pinned to the left edge at a fixed width
    NOTE_ANCHOR_RIGHT = 2,
};

// On-screen panel showing the loaded spot's note. Shown automatically by Load() when the spot has one;
// non-modal on purpose, so it never blocks input or perturbs a macro running from that spot.
// Draw() is overridden to skip Ship::GuiWindow's default framing -- the panel does its own Begin/End so it can
// control padding, rounding, opacity, font scale and edge anchoring, which is what makes it legible on video.
class SaveAnywhereNoteWindow final : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void Draw() override;
    void InitElement() override {
    }
    void DrawElement() override;
    void UpdateElement() override {
    }
};

#endif // __cplusplus

#endif // SAVE_ANYWHERE_H
