#ifndef SAVE_ANYWHERE_MACRO_H
#define SAVE_ANYWHERE_MACRO_H

// SOH [SaveAnywhere/Macro] Phase 2a foundation.
// An input macro = a Save Anywhere start state + a recorded input timeline. Recording and playback both
// savewarp to the start state under a stored RNG seed, so the run is deterministic. For frame-perfect
// fidelity the recorded per-frame Input (cur/prev/press/rel, including the deadzone-adjusted rel stick the
// player actually reads) is replayed byte-for-byte. The movechain splices other macros' recorded frames in.
// Stored next to the slot as "<slot>.macro".

#ifdef __cplusplus
extern "C" {
#endif

// Per-frame hook, inserted in graph.c between GameState_ReqPadData and GameState_Update. Records the live
// input while recording, or overwrites it with the recorded macro while playing. No-op otherwise.
void SaveAnywhereMacro_ProcessFrame(void);

// Used by Play_Init's RNG seed (z_play.c). Returns a deterministic per-load seed during a macro
// record/playback, otherwise the normal time-based seed.
unsigned int SaveAnywhereMacro_GetInitSeed(void);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus

#include <string>
#include <vector>

namespace SohSaveAnywhere {

enum class MacroState { Idle, Recording, Playing };

// slotFileName is the Save Anywhere ".bin" file name; the macro lives at the same base name + ".macro".
void Macro_StartRecording(const std::string& slotFileName);
void Macro_StopRecording(); // finalize and write "<slot>.macro"
void Macro_Play(const std::string& slotFileName);
void Macro_Stop(); // abort an in-progress record or playback
MacroState Macro_GetState();
bool Macro_SlotHasMacro(const std::string& slotFileName);

// --- Editor support ---
// A button held over [startFrame, endFrame). The editor manipulates these; on save they regenerate the
// recorded frames' button bits (with re-derived press/rel) while the verbatim stick track is preserved.
struct EditClip {
    uint32_t button;
    uint32_t startFrame;
    uint32_t endFrame;
};
struct MacroEditView {
    uint32_t lengthFrames = 0;
    uint32_t rngSeed = 0;
    std::vector<EditClip> clips;
    std::vector<int8_t> stickX; // per-frame recorded stick (read-only display)
    std::vector<int8_t> stickY;
};
// Opens an edit session for a macro and fills outView (clips derived from the recording). False if none.
bool Macro_LoadForEdit(const std::string& slotFileName, MacroEditView& outView);
// Applies the edited clips (buttons) and per-frame stick to the open session's frames and writes the file.
// Only frames whose stick actually changed are touched, so unedited frames stay byte-for-byte (frame-perfect).
bool Macro_SaveEdit(const std::string& slotFileName, const std::vector<EditClip>& clips,
                    const std::vector<int8_t>& stickX, const std::vector<int8_t>& stickY);

} // namespace SohSaveAnywhere

#endif // __cplusplus

#endif // SAVE_ANYWHERE_MACRO_H
