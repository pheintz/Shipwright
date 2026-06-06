#include "SaveAnywhereMacro.h"
#include "SaveAnywhere.h"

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
    Load(slotFileName); // savewarp to the start state under sBaseSeed
    SPDLOG_INFO("[Macro] Recording armed for '{}' (seed {:08x})", slotFileName, sBaseSeed);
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

void Macro_Play(const std::string& slotFileName) {
    if (gPlayState == nullptr) {
        return;
    }
    MacroData m;
    if (!ReadMacroFile(MacroPathForSlot(slotFileName), m)) {
        SPDLOG_ERROR("[Macro] No macro for '{}'", slotFileName);
        return;
    }
    ResetRuntime();
    sSlotFileName = slotFileName;
    std::vector<std::string> visiting;
    FlattenInto(m, sPlayFrames, 0, visiting);
    sPlayIndex = 0;
    sBaseSeed = m.rngSeed;
    sLoadCounter = 0;
    sSeedOverrideActive = true;
    sState = MacroState::Playing;
    sPhase = Phase::WaitTransStart;
    Load(slotFileName); // savewarp to the start state under m.rngSeed
    SPDLOG_INFO("[Macro] Playback armed for '{}' ({} frames)", slotFileName, (uint32_t)sPlayFrames.size());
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

bool Macro_SlotHasMacro(const std::string& slotFileName) {
    std::error_code ec;
    return std::filesystem::exists(MacroPathForSlot(slotFileName), ec);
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
    return true;
}

bool Macro_SaveEdit(const std::string& slotFileName, const std::vector<EditClip>& clips,
                    const std::vector<int8_t>& stickX, const std::vector<int8_t>& stickY) {
    if (sEditSlot != slotFileName || sEditFrames.empty()) {
        MacroEditView tmp;
        if (!Macro_LoadForEdit(slotFileName, tmp)) {
            return false;
        }
    }
    MacroData m;
    m.rngSeed = sEditSeed;
    m.children = sEditChildren;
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

    // Both record and playback begin from the same settled frame after the start-state savewarp.
    if (sPhase == Phase::WaitTransStart) {
        if (gPlayState->transitionTrigger != TRANS_TRIGGER_OFF) {
            sPhase = Phase::WaitTransEnd;
        }
        return;
    }
    if (sPhase == Phase::WaitTransEnd) {
        if (gPlayState->transitionTrigger != TRANS_TRIGGER_OFF) {
            return;
        }
        sPhase = Phase::Active;
    }

    Input* input = &gPlayState->state.input[0];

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
