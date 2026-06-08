#include "SaveAnywhereMacro.h"
#include "SaveAnywhere.h"
#include "savestates.h"

#include <fstream>
#include <filesystem>
#include <cstring>
#include <algorithm>
#include <vector>

#include <libultraship/libultraship.h>
#include <spdlog/spdlog.h>

#include "z64.h"
#include <variables.h>
#include <functions.h>

extern "C" PlayState* gPlayState;

namespace SohSaveAnywhere {

namespace {

constexpr char kMacroMagic[8] = { 'S', 'O', 'H', 'M', 'A', 'C', 'R', 'O' };
constexpr uint32_t kMacroVersion = 2; // 2 = raw verbatim Input frames

// A macro's source of truth is its recorded per-frame Input. The movechain references other macros whose
// recorded frames are spliced in (replace-in-span) at an offset.
struct MacroRefData {
    std::string macroName;
    uint32_t offset;
};
struct MacroData {
    uint32_t rngSeed = 0;
    std::vector<Input> frames;
    std::vector<MacroRefData> children;
};

// Runtime state
MacroState sState = MacroState::Idle;

// Frame stepper (pause / single-step the game loop)
bool sStepPaused = false;  // when true the game tick is frozen each frame
int sStepFwdPending = 0;   // queued single-step ticks to run while paused

// Frame-reverse ring: a circular set of full save states, one per recently-played frame ("state after i
// inputs", keyed by sPlayIndex). Lets us instantly restore a recent frame to step backward. Uses a dedicated
// high slot range so it never collides with the user's F5/F7 save-state slots.
constexpr unsigned int kRingSlotBase = 0x53420000u; // arbitrary high base, away from user slots
constexpr uint32_t kRingFrames = 20;                // instant-rewind depth (~7.5 MB each -> ~150 MB)
bool sRingActive = false;       // capturing during this playback session
bool sRingHasAny = false;
uint32_t sRingLatest = 0;       // highest sPlayIndex captured into the ring
bool sRewindPending = false;    // a back-step is queued; serviced at the post-frame safe point
uint32_t sRewindRestoreIdx = 0; // sPlayIndex to restore (= target display - 1)

unsigned int RingSlot(uint32_t frameIdx) {
    return kRingSlotBase + (frameIdx % kRingFrames);
}
bool RingHas(uint32_t frameIdx) {
    if (!sRingHasAny || frameIdx > sRingLatest) {
        return false;
    }
    if (sRingLatest >= kRingFrames && frameIdx <= sRingLatest - kRingFrames) {
        return false; // older than the ring window -> already overwritten
    }
    return SaveStates::Has(RingSlot(frameIdx));
}
void RingClear() {
    for (uint32_t i = 0; i < kRingFrames; i++) {
        SaveStates::Erase(kRingSlotBase + i);
    }
    sRingHasAny = false;
    sRingLatest = 0;
    sRewindPending = false;
}
bool sSeedOverrideActive = false;
uint32_t sBaseSeed = 0;
uint32_t sLoadCounter = 0;

enum class Phase { None, WaitTransStart, WaitTransEnd, Active };
Phase sPhase = Phase::None;

std::string sSlotFileName;
std::vector<Input> sRecordFrames;
std::vector<Input> sPlayFrames;
uint32_t sPlayIndex = 0;

std::filesystem::path GetFolder() {
    return std::filesystem::path(Ship::Context::GetPathRelativeToAppDirectory("Save")) / "save_anywhere";
}

std::filesystem::path MacroPathForSlot(const std::string& slotFileName) {
    std::string base = slotFileName;
    auto dot = base.rfind('.');
    if (dot != std::string::npos) {
        base = base.substr(0, dot);
    }
    return GetFolder() / (base + ".macro");
}

template <typename T> void Write(std::ofstream& o, const T& v) {
    o.write((const char*)&v, sizeof(T));
}
template <typename T> bool Read(std::ifstream& i, T& v) {
    i.read((char*)&v, sizeof(T));
    return i.gcount() == (std::streamsize)sizeof(T);
}

bool WriteMacroFile(const std::filesystem::path& path, const MacroData& m) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec); // ensures save_anywhere/macros/ exists
    std::ofstream o(path, std::ios::binary | std::ios::trunc);
    if (!o) {
        return false;
    }
    o.write(kMacroMagic, sizeof(kMacroMagic));
    Write(o, kMacroVersion);
    Write(o, (uint32_t)sizeof(Input)); // layout sanity
    Write(o, m.rngSeed);
    Write(o, (uint32_t)m.frames.size());
    for (const auto& f : m.frames) {
        Write(o, f);
    }
    Write(o, (uint32_t)m.children.size());
    for (const auto& ch : m.children) {
        Write(o, (uint32_t)ch.macroName.size());
        o.write(ch.macroName.data(), ch.macroName.size());
        Write(o, ch.offset);
    }
    return true;
}

bool ReadMacroFile(const std::filesystem::path& path, MacroData& m) {
    std::ifstream i(path, std::ios::binary);
    if (!i) {
        return false;
    }
    char magic[8];
    i.read(magic, sizeof(magic));
    if (i.gcount() != (std::streamsize)sizeof(magic) || std::memcmp(magic, kMacroMagic, sizeof(magic)) != 0) {
        return false;
    }
    uint32_t version = 0, inputSize = 0, numFrames = 0;
    if (!Read(i, version) || version != kMacroVersion) {
        return false;
    }
    if (!Read(i, inputSize) || inputSize != (uint32_t)sizeof(Input)) {
        return false; // built by an incompatible Input layout
    }
    if (!Read(i, m.rngSeed) || !Read(i, numFrames) || numFrames > 10000000) {
        return false;
    }
    m.frames.resize(numFrames);
    for (auto& f : m.frames) {
        if (!Read(i, f)) {
            return false;
        }
    }
    uint32_t numChildren = 0;
    if (!Read(i, numChildren) || numChildren > 100000) {
        return false;
    }
    m.children.resize(numChildren);
    for (auto& ch : m.children) {
        uint32_t len = 0;
        if (!Read(i, len) || len > 1024) {
            return false;
        }
        ch.macroName.resize(len);
        i.read(ch.macroName.data(), len);
        if (i.gcount() != (std::streamsize)len || !Read(i, ch.offset)) {
            return false;
        }
    }
    return true;
}

// Resolve a macro (and its movechain) into a flat per-frame Input stream, replayed verbatim.
void FlattenInto(const MacroData& m, std::vector<Input>& out, uint32_t base, std::vector<std::string>& visiting) {
    if (out.size() < base + m.frames.size()) {
        out.resize(base + m.frames.size());
    }
    for (size_t f = 0; f < m.frames.size(); f++) {
        out[base + f] = m.frames[f];
    }
    for (const auto& ch : m.children) {
        if (std::find(visiting.begin(), visiting.end(), ch.macroName) != visiting.end()) {
            continue; // cycle guard
        }
        MacroData cm;
        if (!ReadMacroFile(MacroPathForSlot(ch.macroName), cm)) {
            continue;
        }
        visiting.push_back(ch.macroName);
        std::vector<Input> cf;
        FlattenInto(cm, cf, 0, visiting);
        visiting.pop_back();
        for (size_t f = 0; f < cf.size(); f++) {
            const uint32_t t = base + ch.offset + (uint32_t)f;
            if (out.size() <= t) {
                out.resize(t + 1);
            }
            out[t] = cf[f]; // replace-in-span
        }
    }
}

// Editor session (the macro currently open in the editor)
std::string sEditSlot;
uint32_t sEditSeed = 0;
std::vector<Input> sEditFrames;
std::vector<MacroRefData> sEditChildren;

// Derive per-button held intervals from a recording's cur.button stream.
std::vector<EditClip> DeriveClips(const std::vector<Input>& frames) {
    std::vector<EditClip> clips;
    uint32_t allButtons = 0;
    for (const auto& f : frames) {
        allButtons |= (uint32_t)f.cur.button;
    }
    for (uint32_t bit = 0; bit < 32; bit++) {
        const uint32_t mask = 1u << bit;
        if (!(allButtons & mask)) {
            continue;
        }
        bool held = false;
        uint32_t start = 0;
        for (uint32_t f = 0; f <= (uint32_t)frames.size(); f++) {
            const bool now = (f < frames.size()) && ((uint32_t)frames[f].cur.button & mask);
            if (now && !held) {
                start = f;
                held = true;
            } else if (!now && held) {
                clips.push_back({ mask, start, f });
                held = false;
            }
        }
    }
    return clips;
}

void ResetRuntime() {
    sState = MacroState::Idle;
    sPhase = Phase::None;
    sSeedOverrideActive = false;
    sLoadCounter = 0;
    sRecordFrames.clear();
    sPlayFrames.clear();
    sPlayIndex = 0;
    sSlotFileName.clear();
    sRingActive = false;
    RingClear(); // free the frame-reverse snapshots
}

} // namespace

void Macro_StartRecording(const std::string& slotFileName) {
    if (gPlayState == nullptr) {
        return;
    }
    ResetRuntime();
    sSlotFileName = slotFileName;
    sBaseSeed = (uint32_t)osGetTime();
    sLoadCounter = 0;
    sSeedOverrideActive = true;
    sState = MacroState::Recording;
    sPhase = Phase::WaitTransStart;
    if (!Load(slotFileName)) { // savewarp to the start state under sBaseSeed
        SPDLOG_ERROR("[Macro] Failed to load start state '{}'; recording aborted", slotFileName);
        ResetRuntime(); // undo the armed state so the seed override doesn't leak into normal play
        return;
    }
    SPDLOG_INFO("[Macro] Recording armed for '{}' (seed {:08x})", slotFileName, sBaseSeed);
}

void Macro_StartRecordingStandalone(const std::string& name) {
    if (gPlayState == nullptr) {
        return;
    }
    ResetRuntime();
    sSlotFileName = "macros/" + name; // StopRecording writes MacroPathForSlot(sSlotFileName) -> macros/<name>.macro
    sBaseSeed = (uint32_t)osGetTime();
    sLoadCounter = 0;
    sSeedOverrideActive = false; // recording from the current position; no deterministic start-state warp
    sState = MacroState::Recording;
    sPhase = Phase::Active; // no savewarp transition to wait for; capture from the next frame
    SPDLOG_INFO("[Macro] Standalone recording started: 'macros/{}'", name);
}

void Macro_StopRecording() {
    if (sState != MacroState::Recording) {
        return;
    }
    if (!sRecordFrames.empty()) {
        MacroData m;
        m.rngSeed = sBaseSeed;
        m.frames = sRecordFrames;
        if (WriteMacroFile(MacroPathForSlot(sSlotFileName), m)) {
            SPDLOG_INFO("[Macro] Saved macro for '{}' ({} frames)", sSlotFileName, (uint32_t)m.frames.size());
        }
    }
    ResetRuntime();
}

void Macro_Play(const std::string& macroRef) {
    if (gPlayState == nullptr) {
        return;
    }
    MacroData m;
    if (!ReadMacroFile(MacroPathForSlot(macroRef), m)) {
        SPDLOG_ERROR("[Macro] No macro for '{}'", macroRef);
        return;
    }
    ResetRuntime();
    sSlotFileName = macroRef;
    std::vector<std::string> visiting;
    FlattenInto(m, sPlayFrames, 0, visiting);
    sPlayIndex = 0;
    sState = MacroState::Playing;
    sRingActive = true; // start capturing frame-reverse snapshots for this playback
    if (macroRef.rfind("macros/", 0) == 0) {
        // Standalone library macro: no bound start state, so play from the current position immediately.
        sSeedOverrideActive = false;
        sPhase = Phase::Active;
    } else {
        // Slot-attached: savewarp to the start state under the recorded seed (deterministic).
        sBaseSeed = m.rngSeed;
        sLoadCounter = 0;
        sSeedOverrideActive = true;
        sPhase = Phase::WaitTransStart;
        if (!Load(macroRef)) {
            SPDLOG_ERROR("[Macro] Failed to load start state '{}'; playback aborted", macroRef);
            ResetRuntime(); // undo the armed state so the seed override doesn't leak into normal play
            return;
        }
    }
    SPDLOG_INFO("[Macro] Playback armed for '{}' ({} frames)", macroRef, (uint32_t)sPlayFrames.size());
}

void Macro_Stop() {
    if (sState == MacroState::Recording) {
        Macro_StopRecording();
    } else {
        ResetRuntime();
    }
}

MacroState Macro_GetState() {
    return sState;
}

void Macro_StepTogglePause() {
    sStepPaused = !sStepPaused;
    sStepFwdPending = 0;
}
void Macro_StepResume() {
    sStepPaused = false;
    sStepFwdPending = 0;
}
void Macro_StepForward(int frames) {
    sStepPaused = true; // stepping implies a paused timeline
    if (frames > 0) {
        sStepFwdPending += frames;
    }
}
void Macro_StepBack(int frames) {
    if (frames <= 0) {
        frames = 1;
    }
    sStepPaused = true; // back-stepping implies a paused timeline
    // Current display index == sPlayIndex (state after sPlayIndex inputs). To show (sPlayIndex - frames) we
    // restore the snapshot at (target - 1) inputs, then re-apply one input (re-rendering that exact frame).
    int64_t target = (int64_t)sPlayIndex - frames;
    if (target < 1) {
        target = 1; // can't re-render before the first captured frame
    }
    uint32_t restoreIdx = (uint32_t)(target - 1);
    if (RingHas(restoreIdx)) {
        sRewindRestoreIdx = restoreIdx;
        sRewindPending = true;
    }
    // else: target is older than the ring window -> long-range rewind (keyframes) not wired yet.
}
bool Macro_StepIsPaused() {
    return sStepPaused;
}

bool Macro_GetPlayhead(const std::string& ref, uint32_t& outFrame) {
    if (sState != MacroState::Playing || sSlotFileName != ref || sPlayFrames.empty()) {
        return false;
    }
    outFrame = sPlayIndex < sPlayFrames.size() ? sPlayIndex : (uint32_t)(sPlayFrames.size() - 1);
    return true;
}

bool Macro_GetCurrentInput(uint32_t& outButtons, int8_t& outStickX, int8_t& outStickY) {
    if (sState != MacroState::Playing) {
        return false;
    }
    // Not yet under macro control (start-state savewarp in flight): the game gets neutral, so report neutral.
    if (sPhase != Phase::Active || sPlayFrames.empty()) {
        outButtons = 0;
        outStickX = 0;
        outStickY = 0;
        return true;
    }
    uint32_t idx = sPlayIndex > 0 ? sPlayIndex - 1 : 0; // sPlayIndex was advanced after applying this frame
    if (idx >= sPlayFrames.size()) {
        idx = (uint32_t)(sPlayFrames.size() - 1);
    }
    const Input& fr = sPlayFrames[idx];
    outButtons = fr.cur.button; // raw controller state (matches what the input viewer reads from GetPads)
    outStickX = fr.cur.stick_x;
    outStickY = fr.cur.stick_y;
    return true;
}

bool Macro_SlotHasMacro(const std::string& slotFileName) {
    std::error_code ec;
    return std::filesystem::exists(MacroPathForSlot(slotFileName), ec);
}

uint32_t Macro_GetMacroLength(const std::string& slotFileName) {
    MacroData m;
    if (!ReadMacroFile(MacroPathForSlot(slotFileName), m)) {
        return 0;
    }
    return (uint32_t)m.frames.size();
}

std::vector<MacroListItem> Macro_ListAll() {
    std::vector<MacroListItem> out;
    std::error_code ec;
    // Slot-attached macros: <slot>.macro sitting next to the .bin in save_anywhere/
    for (auto& e : std::filesystem::directory_iterator(GetFolder(), ec)) {
        if (e.is_regular_file() && e.path().extension() == ".macro") {
            std::string stem = e.path().stem().string();
            out.push_back({ stem + ".bin", stem });
        }
    }
    // Standalone library macros: save_anywhere/macros/<name>.macro
    for (auto& e : std::filesystem::directory_iterator(GetFolder() / "macros", ec)) {
        if (e.is_regular_file() && e.path().extension() == ".macro") {
            std::string stem = e.path().stem().string();
            out.push_back({ "macros/" + stem, stem + "  (lib)" });
        }
    }
    return out;
}

bool Macro_Crop(const std::string& macroRef, uint32_t startFrame, uint32_t endFrame) {
    MacroData m;
    if (!ReadMacroFile(MacroPathForSlot(macroRef), m)) {
        return false;
    }
    if (endFrame > (uint32_t)m.frames.size()) {
        endFrame = (uint32_t)m.frames.size();
    }
    if (startFrame >= endFrame) {
        return false;
    }
    MacroData out;
    out.rngSeed = m.rngSeed;
    out.frames.assign(m.frames.begin() + startFrame, m.frames.begin() + endFrame);
    for (const auto& ch : m.children) {
        if (ch.offset >= startFrame && ch.offset < endFrame) {
            out.children.push_back({ ch.macroName, ch.offset - startFrame }); // shift; drop those outside
        }
    }
    SPDLOG_INFO("[Macro] Cropped '{}' to [{}, {}) -> {} frames", macroRef, startFrame, endFrame,
                (uint32_t)out.frames.size());
    // If this macro is the open edit session, refresh it so a subsequent SaveEdit starts from the cropped frames.
    if (sEditSlot == macroRef) {
        sEditFrames = out.frames;
        sEditChildren = out.children;
    }
    return WriteMacroFile(MacroPathForSlot(macroRef), out);
}

bool Macro_Extend(const std::string& macroRef, uint32_t addFrames) {
    if (addFrames == 0) {
        return false;
    }
    MacroData m;
    if (!ReadMacroFile(MacroPathForSlot(macroRef), m)) {
        return false;
    }
    Input neutral{}; // zero-initialized: no buttons held, stick centered
    m.frames.insert(m.frames.end(), (size_t)addFrames, neutral);
    SPDLOG_INFO("[Macro] Extended '{}' by {} -> {} frames", macroRef, addFrames, (uint32_t)m.frames.size());
    // Keep the open edit session's frame buffer in sync so a later SaveEdit writes the new length.
    if (sEditSlot == macroRef) {
        sEditFrames = m.frames;
    }
    return WriteMacroFile(MacroPathForSlot(macroRef), m);
}

bool Macro_LoadForEdit(const std::string& slotFileName, MacroEditView& outView) {
    MacroData m;
    if (!ReadMacroFile(MacroPathForSlot(slotFileName), m)) {
        return false;
    }
    sEditSlot = slotFileName;
    sEditSeed = m.rngSeed;
    sEditFrames = m.frames;
    sEditChildren = m.children;
    outView.lengthFrames = (uint32_t)m.frames.size();
    outView.rngSeed = m.rngSeed;
    outView.clips = DeriveClips(m.frames);
    outView.stickX.resize(m.frames.size());
    outView.stickY.resize(m.frames.size());
    for (size_t f = 0; f < m.frames.size(); f++) {
        outView.stickX[f] = m.frames[f].rel.stick_x; // the adjusted stick the player actually reads
        outView.stickY[f] = m.frames[f].rel.stick_y;
    }
    outView.children.clear();
    for (const auto& ch : m.children) {
        outView.children.push_back({ ch.macroName, ch.offset, Macro_GetMacroLength(ch.macroName) });
    }
    return true;
}

bool Macro_SaveEdit(const std::string& slotFileName, const std::vector<EditClip>& clips,
                    const std::vector<int8_t>& stickX, const std::vector<int8_t>& stickY,
                    const std::vector<MacroChildRef>& children) {
    if (sEditSlot != slotFileName || sEditFrames.empty()) {
        MacroEditView tmp;
        if (!Macro_LoadForEdit(slotFileName, tmp)) {
            return false;
        }
    }
    MacroData m;
    m.rngSeed = sEditSeed;
    for (const auto& ch : children) {
        m.children.push_back({ ch.macroName, ch.offset }); // movechain refs (length is display-only)
    }
    m.frames = sEditFrames; // start from the verbatim recording (preserves right-stick etc.)
    uint32_t prevButton = 0;
    for (uint32_t f = 0; f < (uint32_t)m.frames.size(); f++) {
        uint32_t btn = 0;
        for (const auto& c : clips) {
            if (f >= c.startFrame && f < c.endFrame) {
                btn |= c.button;
            }
        }
        m.frames[f].cur.button = btn;
        m.frames[f].press.button = btn & ~prevButton; // exact game formula -> frame-perfect for buttons
        m.frames[f].rel.button = prevButton & ~btn;
        prevButton = btn;

        // Stick: only touch frames whose value actually changed, so unedited frames stay byte-for-byte.
        if (f < stickX.size() && f < stickY.size() &&
            (stickX[f] != m.frames[f].rel.stick_x || stickY[f] != m.frames[f].rel.stick_y)) {
            m.frames[f].rel.stick_x = stickX[f]; // the field the player reads -> drives movement
            m.frames[f].rel.stick_y = stickY[f];
            m.frames[f].cur.stick_x = stickX[f]; // keep cur in sync (input viewer)
            m.frames[f].cur.stick_y = stickY[f];
        }
    }
    return WriteMacroFile(MacroPathForSlot(slotFileName), m);
}

} // namespace SohSaveAnywhere

// --- C hooks (called from the decomp) ---

extern "C" void SaveAnywhereMacro_ProcessFrame(void) {
    using namespace SohSaveAnywhere;
    if (sState == MacroState::Idle || gPlayState == nullptr) {
        return;
    }

    Input* input = &gPlayState->state.input[0];

    // Both record and playback begin from the same settled frame after the start-state savewarp. While the
    // savewarp transition is in flight the run isn't under macro control yet, so neutralize the live
    // controller for BOTH record and playback. This keeps the start state identical across runs regardless
    // of what's held during the fade: otherwise input read mid-transition could perturb state and desync,
    // and record (live input) vs playback (no input) would themselves diverge.
    if (sPhase == Phase::WaitTransStart) {
        if (gPlayState->transitionTrigger != TRANS_TRIGGER_OFF) {
            sPhase = Phase::WaitTransEnd;
        }
        *input = {};
        return;
    }
    if (sPhase == Phase::WaitTransEnd) {
        if (gPlayState->transitionTrigger != TRANS_TRIGGER_OFF) {
            *input = {};
            return;
        }
        sPhase = Phase::Active;
    }

    if (sState == MacroState::Recording) {
        sRecordFrames.push_back(*input); // full Input, verbatim
    } else if (sState == MacroState::Playing) {
        if (sPlayIndex < sPlayFrames.size()) {
            *input = sPlayFrames[sPlayIndex];
            sPlayIndex++;
        } else {
            ResetRuntime(); // macro finished
        }
    }
}

extern "C" unsigned int SaveAnywhereMacro_GetInitSeed(void) {
    using namespace SohSaveAnywhere;
    if (sSeedOverrideActive) {
        return sBaseSeed + 0x9E3779B9u * (sLoadCounter++); // deterministic per-load sequence
    }
    return (unsigned int)osGetTime();
}

extern "C" int SaveAnywhereMacro_FrameStepShouldRun(void) {
    using namespace SohSaveAnywhere;
    if (!sStepPaused) {
        return 1; // not paused: run the frame normally
    }
    if (sStepFwdPending > 0) {
        sStepFwdPending--;
        return 1; // run exactly one queued single-step tick
    }
    return 0; // paused with nothing queued: freeze this frame
}

extern "C" void SaveAnywhereMacro_PostFrame(void) {
    using namespace SohSaveAnywhere;
    if (gPlayState == nullptr) {
        return;
    }
    // (1) Service a queued back-step here -- the same safe point F5/F7 load at. Restore the snapshot, rewind
    //     sPlayIndex, and queue a single step so the next tick re-renders the exact target frame.
    if (sRewindPending) {
        sRewindPending = false;
        if (RingHas(sRewindRestoreIdx)) {
            SaveStates::QuietLoad(RingSlot(sRewindRestoreIdx));
            sPlayIndex = sRewindRestoreIdx;
            sStepPaused = true;
            sStepFwdPending += 1;
        }
    }
    // (2) Capture the ring while playing and advancing into a new frame (skip re-captures while paused/rewound).
    if (sRingActive && sState == MacroState::Playing && sPhase == Phase::Active) {
        if (!sRingHasAny || sPlayIndex > sRingLatest) {
            SaveStates::QuietSave(RingSlot(sPlayIndex));
            sRingLatest = sPlayIndex;
            sRingHasAny = true;
        }
    }
}
