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

// Frame stepper. Called from graph.c each frame: returns 1 if the game tick should run this frame, 0 to freeze
// it (the screen holds on the last frame, the menu stays live). Consumes one queued single-step when paused.
int SaveAnywhereMacro_FrameStepShouldRun(void);

// Called from graph.c at the end of each frame (the same safe point save states load at). Captures the
// frame-reverse ring during playback and services a pending back-step (restore + re-render).
void SaveAnywhereMacro_PostFrame(void);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus

#include <string>
#include <vector>

namespace SohSaveAnywhere {

enum class MacroState { Idle, Recording, Playing };

// A macro is referenced by an "id": a Save Anywhere ".bin" slot name (slot-attached macro stored at the
// slot's base name + ".macro"), or "macros/<name>" for a standalone library macro under save_anywhere/macros/.
void Macro_StartRecording(const std::string& slotFileName);  // record tied to a slot (savewarps to it)
void Macro_StartRecordingStandalone(const std::string& name); // record from the current position into macros/
void Macro_StopRecording(); // finalize and write the macro file
void Macro_AbortRecording(); // discard an in-progress recording without writing (keeps any existing file)
void Macro_Play(const std::string& macroRef); // slot-attached -> savewarp; standalone -> play from here
// Stop playback, or FINALIZE (write) an in-progress recording -- same as Stop & Save.
// To throw a recording away instead, use Macro_AbortRecording.
void Macro_Stop();
MacroState Macro_GetState();
bool Macro_SlotHasMacro(const std::string& slotFileName);
// While recording: the macro ref the take will be written to ("<slot>.bin" or "macros/<name>"); else "".
// Lets the editor tell whether a finishing recording targeted the macro it has open.
std::string Macro_GetRecordingTarget();
// Bumped every time Macro_StopRecording actually writes a file. Sample before/after a recording to tell
// whether it saved (Stop) or was discarded (Abort).
uint32_t Macro_GetWriteCounter();

// --- Frame stepper (pause / single-step the running game; works during macro playback or normal play) ---
void Macro_StepTogglePause();      // freeze <-> resume
void Macro_StepResume();           // unfreeze (run at normal speed)
void Macro_StepForward(int frames); // freeze if needed, then queue N single-step ticks
void Macro_StepBack(int frames);    // freeze if needed, then rewind N frames (instant within the ring window)
bool Macro_StepIsPaused();
// While a macro is playing, report the live playback position. Returns true and sets outFrame to the current
// frame if `ref` is the macro currently playing; false otherwise. Used to draw a moving playhead in the editor.
bool Macro_GetPlayhead(const std::string& ref, uint32_t& outFrame);
// While a macro is playing, report the controller state it is injecting this frame (so the input viewer can
// mirror it). Returns false when not playing. During the start-state savewarp it reports neutral, matching the
// input the game actually receives. buttons = CONTROLLERBUTTONS bitfield; stick = the raw recorded analog stick.
bool Macro_GetCurrentInput(uint32_t& outButtons, int8_t& outStickX, int8_t& outStickY);

// One entry in the macro library: 'ref' is the id to pass around, 'display' is the user-facing label.
struct MacroListItem {
    std::string ref;
    std::string display;
};
// All macros: slot-attached (top-level) and standalone (macros/). Used by the editor combo + chain library.
std::vector<MacroListItem> Macro_ListAll();
// Delete a macro's recording file (does not touch any Save Anywhere .bin slot it may be attached to).
// Clears the open edit session if it was this macro. Returns true if a file was removed.
bool Macro_Delete(const std::string& macroRef);
// Refs of macros whose movechain references `macroRef` as a child. Used to warn before deleting a macro
// that other chains splice in (playback silently skips a missing child). Reads every macro file; call on
// user action (e.g. opening the delete confirmation), not per frame.
std::vector<std::string> Macro_FindParentsOf(const std::string& macroRef);

// --- Editor support ---
// A button held over [startFrame, endFrame). The editor manipulates these; on save they regenerate the
// recorded frames' button bits (with re-derived press/rel) while the verbatim stick track is preserved.
struct EditClip {
    uint32_t button;
    uint32_t startFrame;
    uint32_t endFrame;
};
// A movechain reference: another macro's recorded frames spliced in at 'offset' (replace-in-span).
struct MacroChildRef {
    std::string macroName;
    uint32_t offset;
    uint32_t length; // the child's frame count, filled at load for display (not persisted in this field)
};
struct MacroEditView {
    uint32_t lengthFrames = 0;
    uint32_t rngSeed = 0;
    std::vector<EditClip> clips;
    std::vector<int8_t> stickX; // per-frame recorded stick (read-only display)
    std::vector<int8_t> stickY;
    std::vector<MacroChildRef> children; // movechain
};
// Opens an edit session for a macro and fills outView (clips derived from the recording). False if none.
bool Macro_LoadForEdit(const std::string& slotFileName, MacroEditView& outView);
// Applies the edited clips (buttons), per-frame stick, and movechain children, then writes the file.
// Only frames whose stick actually changed are touched, so unedited frames stay byte-for-byte (frame-perfect).
bool Macro_SaveEdit(const std::string& slotFileName, const std::vector<EditClip>& clips,
                    const std::vector<int8_t>& stickX, const std::vector<int8_t>& stickY,
                    const std::vector<MacroChildRef>& children);
// Number of recorded frames in a macro (0 if none); used to size movechain blocks in the editor.
uint32_t Macro_GetMacroLength(const std::string& slotFileName);
// Destructively crop a macro to keep only frames [startFrame, endFrame); children are shifted and any
// starting outside the kept range are dropped. Writes the file immediately. Save edits first.
bool Macro_Crop(const std::string& macroRef, uint32_t startFrame, uint32_t endFrame);
// Append `addFrames` neutral (no buttons, centered stick) frames to the end, lengthening the macro so you
// have room to paint held inputs. Writes the file immediately. Save edits first.
bool Macro_Extend(const std::string& macroRef, uint32_t addFrames);

} // namespace SohSaveAnywhere

#endif // __cplusplus

#endif // SAVE_ANYWHERE_MACRO_H
