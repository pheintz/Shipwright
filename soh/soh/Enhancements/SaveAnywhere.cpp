#include "SaveAnywhere.h"

#include <fstream>
#include <filesystem>
#include <cstring>
#include <cctype>
#include <ctime>
#include <algorithm>

#include <libultraship/libultraship.h>
#include <libultraship/bridge.h>
#include <spdlog/spdlog.h>
#include <imgui.h>
#include <cfloat>
#include <chrono>

#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/debugger/valueViewer.h" // cutscene pointer injector (plant / query)

#include "soh/SohGui/SohGui.hpp"

#include "z64.h"
#include "z64save.h"
#include <variables.h>
#include <functions.h>
#include <macros.h> // ARRAY_COUNT

extern "C" SaveContext gSaveContext;
extern "C" PlayState* gPlayState;

// Owned and registered by SohGui::SetupGuiElements(); may be null before setup / after teardown.
namespace SohGui {
extern std::shared_ptr<SaveAnywhereNoteWindow> mSaveAnywhereNoteWindow;
}

namespace SohSaveAnywhere {

namespace {

constexpr char kMagic[8] = { 'S', 'O', 'H', 'S', 'A', 'V', 'A', 'W' };
constexpr uint32_t kVersion = 1;

#pragma pack(push, 1)
struct FileHeader {
    char magic[8];
    uint32_t version;
    uint32_t saveContextSize; // sizeof(SaveContext) — rejects files from an incompatible layout
    int32_t sceneNum;
    uint64_t timestamp; // unix seconds
    char name[64];
    uint32_t macroFrameCount; // reserved for the macro feature (Phase 2); 0 for now
    uint32_t reserved[3];
};
#pragma pack(pop)

bool sPracticeMode = false;
std::string sLoadedNote;      // note of the spot loaded most recently, for the on-screen panel
std::string sLoadedNoteTitle; // that spot's name, shown as the panel's heading

// Root-level folder holding standalone library macros (see SaveAnywhereMacro). Never a save-spot folder.
constexpr const char* kReservedFolder = "macros";

// Byte offset of the note block, which sits after the fixed payload. Notes were added later, so files
// written before them simply end here and read back as "" -- no version bump, nothing to migrate.
constexpr std::streamoff kNoteOffset =
    (std::streamoff)(sizeof(FileHeader) + sizeof(SaveContext) + sizeof(RespawnData));

// Note block: u32 length + that many chars. Absent (short file) means no note.
// outNextOffset receives the offset of whatever follows the note, so later blocks can be appended after it.
std::string ReadNote(std::ifstream& in, std::streamoff* outNextOffset = nullptr) {
    if (outNextOffset != nullptr) {
        *outNextOffset = kNoteOffset;
    }
    in.clear(); // a previous read may have hit EOF; seeking needs the flags reset
    in.seekg(kNoteOffset, std::ios::beg);
    if (!in) {
        return std::string();
    }
    uint32_t len = 0;
    in.read((char*)&len, sizeof(len));
    if (in.gcount() != (std::streamsize)sizeof(len)) {
        return std::string();
    }
    // Skip by the length actually stored, even if we clamp what we read back, so the next block is found.
    if (outNextOffset != nullptr) {
        *outNextOffset = kNoteOffset + (std::streamoff)sizeof(len) + (std::streamoff)len;
    }
    if (len == 0) {
        return std::string();
    }
    const uint32_t readLen = len > kMaxNoteLength ? (uint32_t)kMaxNoteLength : len; // don't trust a corrupt length
    std::string note(readLen, '\0');
    in.read(note.data(), readLen);
    note.resize((size_t)in.gcount());
    return note;
}

// Cutscene block, appended after the note. Stores the live cutscene pointer so a spot can be resumed with the
// same cutscene armed -- central to wrong-warp setups, and not otherwise recoverable from gSaveContext.
//
// csCtx.segment is a real host pointer: it aims either into the loaded scene resource or at a static array in
// an actor overlay. Neither address survives the process exiting, so the block carries a token identifying the
// run that wrote it and the pointer is only reapplied when that token still matches. Everything else about the
// cutscene state that IS portable (gSaveContext.cutsceneIndex / nextCutsceneIndex) already rides along inside
// the SaveContext copy.
constexpr uint32_t kCutsceneBlockVersion = 1;
constexpr size_t kCutscenePathMax = 128;

#pragma pack(push, 1)
struct CutsceneBlock {
    uint32_t version;
    uint64_t sessionToken;
    uint64_t segment; // csCtx.segment as an integer -- only meaningful within the writing session
    uint32_t state;   // csCtx.state
    uint32_t frames;  // csCtx.frames
    // Set when the pointer was one the injector planted. Being a name rather than an address, this restores
    // across sessions and builds; the raw `segment` above is only the fallback for pointers we can't name.
    char injectedPath[kCutscenePathMax];
};
#pragma pack(pop)

// Identifies this run of the game. Mixing the clock with a static's address makes a collision across two runs
// vanishingly unlikely, which is all this needs to do.
uint64_t SessionToken() {
    static const uint64_t token = (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count() ^
                                  (uint64_t)(uintptr_t)&sPracticeMode;
    return token;
}

// A cutscene restore waiting for the scene reload to finish (the scene's own commands set csCtx.segment
// during init, so this has to be applied afterwards).
struct PendingCutscene {
    bool armed = false;
    bool usePath = false; // re-plant by name via the injector, rather than writing a raw address back
    std::string path;
    uint64_t segment = 0;
    uint32_t state = 0;
    uint32_t frames = 0;
};
PendingCutscene sPendingCutscene;

void ArmCutsceneRestore(const CutsceneBlock& block) {
    sPendingCutscene = {};
    sPendingCutscene.state = block.state;
    sPendingCutscene.frames = block.frames;

    if (block.injectedPath[0] != '\0') {
        // Named plant: portable, and re-planting goes through the injector so the pointer is one of its own
        // literals -- identical to having pressed "Inject Cutscene Pointer" by hand.
        sPendingCutscene.usePath = true;
        sPendingCutscene.path.assign(block.injectedPath,
                                     strnlen(block.injectedPath, sizeof(block.injectedPath)));
        sPendingCutscene.armed = true;
    } else if (block.segment != 0 && block.sessionToken == SessionToken()) {
        // Unnamed pointer (scene-embedded cutscene data, or something planted outside the injector). The
        // address is only meaningful while the run that recorded it is still alive.
        sPendingCutscene.segment = block.segment;
        sPendingCutscene.armed = true;
    } else if (block.segment != 0) {
        SPDLOG_INFO("[SaveAnywhere] Cutscene pointer {:#x} not restored: it was a raw address from an earlier "
                    "run. Plant it with the injector and re-save the spot to make it persistent.",
                    block.segment);
        return;
    } else {
        return; // nothing was set when the spot was saved
    }

    // Registered on first use rather than at startup, since this file has no init entry point. The hook is
    // permanent but inert unless a restore is armed. OnSceneInit fires after OTRPlay_InitScene has run the
    // scene's commands, so this overrides the pointer the scene just installed.
    static bool hookRegistered = false;
    if (!hookRegistered) {
        hookRegistered = true;
        GameInteractor::Instance->RegisterGameHook<GameInteractor::OnSceneInit>([](int16_t sceneNum) {
            if (!sPendingCutscene.armed || gPlayState == nullptr) {
                return;
            }
            sPendingCutscene.armed = false;
            if (sPendingCutscene.usePath) {
                if (!CutsceneInjector_PlantPath(sPendingCutscene.path.c_str())) {
                    SPDLOG_WARN("[SaveAnywhere] Cutscene '{}' is no longer a known injectable path; pointer left "
                                "as the scene set it",
                                sPendingCutscene.path);
                    return;
                }
                SPDLOG_INFO("[SaveAnywhere] Re-planted cutscene pointer '{}' in scene {}", sPendingCutscene.path,
                            sceneNum);
            } else {
                gPlayState->csCtx.segment = (void*)(uintptr_t)sPendingCutscene.segment;
                SPDLOG_INFO("[SaveAnywhere] Restored raw cutscene pointer {:#x} in scene {}",
                            sPendingCutscene.segment, sceneNum);
            }
            gPlayState->csCtx.state = (u8)sPendingCutscene.state;
            gPlayState->csCtx.frames = (u16)sPendingCutscene.frames;
        });
    }
}

void WriteNote(std::ofstream& out, const std::string& note) {
    const uint32_t len = (uint32_t)(note.size() > kMaxNoteLength ? kMaxNoteLength : note.size());
    out.write((const char*)&len, sizeof(len));
    if (len > 0) {
        out.write(note.data(), len);
    }
}

std::filesystem::path GetFolder() {
    auto path = std::filesystem::path(Ship::Context::GetPathRelativeToAppDirectory("Save")) / "save_anywhere";
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return path;
}

std::string SanitizeFileName(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (std::isalnum((unsigned char)c) || c == '-' || c == '_') {
            out += c;
        } else {
            out += '_'; // spaces/punctuation -> underscore so the filename is a single console token
        }
    }
    if (out.empty()) {
        out = "state";
    }
    return out;
}

// Sanitize a user-typed folder path: each component gets the filename rules, joined with '/'.
// Empty and "."/".." components are dropped, so the result can never escape save_anywhere.
std::string SanitizeFolder(const std::string& folder) {
    std::string out;
    std::string comp;
    auto flush = [&]() {
        if (comp.empty() || comp == "." || comp == "..") {
            comp.clear();
            return;
        }
        if (!out.empty()) {
            out += '/';
        }
        out += SanitizeFileName(comp);
        comp.clear();
    };
    for (char c : folder) {
        if (c == '/' || c == '\\') {
            flush();
        } else {
            comp += c;
        }
    }
    flush();
    return out;
}

// True when `folder` is (or sits under) the reserved macro-library folder.
bool IsReservedFolder(const std::string& folder) {
    return folder == kReservedFolder || folder.rfind(std::string(kReservedFolder) + "/", 0) == 0;
}

// Guard for caller-supplied relative names: must stay inside save_anywhere.
bool IsSafeRelative(const std::string& rel) {
    if (rel.empty()) {
        return false;
    }
    std::filesystem::path p(rel);
    if (p.is_absolute() || p.has_root_name() || p.has_root_directory()) {
        return false;
    }
    for (const auto& part : p) {
        const std::string s = part.string();
        if (s == ".." || s == ".") {
            return false;
        }
    }
    return true;
}

// save_anywhere-relative, '/'-separated form of an absolute path under the root.
std::string RelName(const std::filesystem::path& abs) {
    std::error_code ec;
    auto rel = std::filesystem::relative(abs, GetFolder(), ec);
    return ec ? abs.filename().generic_string() : rel.generic_string();
}

// A slot's recorded macro sits next to its .bin with the same stem
// (kept in sync with SaveAnywhereMacro's MacroPathForSlot).
std::filesystem::path MacroSidecar(const std::filesystem::path& binPath) {
    auto p = binPath;
    p.replace_extension(".macro");
    return p;
}

// On-screen warning for problems the user would otherwise only find in the log. Null-checked link by link:
// a missing window/GUI must not turn a diagnostic into a crash.
void NotifySaveAnywhere(const char* msg) {
    auto ctx = Ship::Context::GetInstance();
    if (ctx == nullptr || ctx->GetWindow() == nullptr || ctx->GetWindow()->GetGui() == nullptr) {
        return;
    }
    auto overlay = ctx->GetWindow()->GetGui()->GetGameOverlay();
    if (overlay != nullptr) {
        overlay->TextDrawNotification(4.0f, true, "%s", msg);
    }
}

// Move a slot's .bin plus its attached .macro. Assumes the destination .bin does not exist.
bool MoveSlotFiles(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code ec;
    std::filesystem::rename(from, to, ec);
    if (ec) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to move {} -> {}: {}", from.string(), to.string(), ec.message());
        return false;
    }
    auto fromMacro = MacroSidecar(from);
    if (std::filesystem::exists(fromMacro, ec)) {
        std::error_code macroEc;
        std::filesystem::rename(fromMacro, MacroSidecar(to), macroEc);
        if (macroEc) {
            // The spot itself moved; a stranded macro is recoverable, so warn instead of failing the move.
            SPDLOG_WARN("[SaveAnywhere] Moved the spot but not its macro ({}): {}", fromMacro.string(),
                        macroEc.message());
        }
    }
    return true;
}

// The game only writes the live scene flags back into gSaveContext when the scene is torn down or a real save
// happens (Play_SaveSceneFlags). A mid-scene snapshot of gSaveContext therefore still holds whatever those
// flags were when the scene loaded -- so everything done since would be undone on reload: a defeated boss back
// alive, chests shut again, switches unpressed. Flush them into the copy we're about to write. Done on a copy,
// never on the live gSaveContext, so saving stays free of side effects.
void FlushLiveSceneFlags(SaveContext& ctx) {
    if (gPlayState == nullptr) {
        return;
    }
    const s32 scene = gPlayState->sceneNum;
    if (scene < 0 || scene >= (s32)ARRAY_COUNT(ctx.sceneFlags)) {
        SPDLOG_WARN("[SaveAnywhere] Scene {} is outside sceneFlags[{}]; scene progress not stored", scene,
                    (int)ARRAY_COUNT(ctx.sceneFlags));
        return;
    }
    SavedSceneFlags* saved = &ctx.sceneFlags[scene];
    saved->chest = gPlayState->actorCtx.flags.chest;
    saved->swch = gPlayState->actorCtx.flags.swch;
    saved->clear = gPlayState->actorCtx.flags.clear;
    saved->collect = gPlayState->actorCtx.flags.collect;
}

// Capture the live game into `path`, labelled `name` and carrying `note`. Shared by Save (new file) and
// Overwrite (existing file, keeping its name/folder/note), so both produce byte-identical captures.
bool WriteSpot(const std::filesystem::path& path, const std::string& name, const std::string& note) {
    if (gPlayState == nullptr) {
        SPDLOG_ERROR("[SaveAnywhere] Cannot save outside of gameplay");
        return false;
    }

    Actor* player = gPlayState->actorCtx.actorLists[ACTORCAT_PLAYER].head;
    if (player == nullptr) {
        SPDLOG_ERROR("[SaveAnywhere] No player actor");
        return false;
    }

    // Build the respawn point from the LIVE player position — this does not mutate any game state.
    RespawnData respawn = {};
    respawn.pos = player->world.pos;
    respawn.yaw = player->shape.rot.y;
    respawn.playerParams = 0x0DFF; // normal standing spawn
    respawn.entranceIndex = (s16)gSaveContext.entranceIndex;
    respawn.roomIndex = gPlayState->roomCtx.curRoom.num;
    respawn.data = 0;
    respawn.tempSwchFlags = gPlayState->actorCtx.flags.tempSwch;
    respawn.tempCollectFlags = gPlayState->actorCtx.flags.tempCollect;

    FileHeader header = {};
    std::memcpy(header.magic, kMagic, sizeof(kMagic));
    header.version = kVersion;
    header.saveContextSize = (uint32_t)sizeof(SaveContext);
    header.sceneNum = gPlayState->sceneNum;
    header.timestamp = (uint64_t)time(nullptr);
    std::strncpy(header.name, name.c_str(), sizeof(header.name) - 1);
    header.macroFrameCount = 0;

    // A spot is only reloadable if its entrance actually leads back to the scene it was taken in. That can
    // come apart when gSaveContext.entranceIndex has drifted from the live scene (wrong-warp setups do this
    // routinely), and the result would be a spot that silently reloads somewhere else -- so say so now,
    // while the user is standing where they meant to save, rather than at load time.
    {
        const s16 entr = respawn.entranceIndex;
        const bool entranceInTable = entr >= 0 && entr < (s16)ENTR_MAX;
        const s8 targetScene = entranceInTable ? gEntranceTable[entr].scene : (s8)-1;
        if (!entranceInTable || targetScene != (s8)header.sceneNum) {
            SPDLOG_WARN("[SaveAnywhere] '{}' is being saved in scene {}, but entranceIndex {:#x} leads to scene "
                        "{} -- loading it will not come back here",
                        name, header.sceneNum, (uint16_t)entr, targetScene);
            NotifySaveAnywhere("spot saved, but its entrance points at another scene");
        }
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to open {} for writing", path.string());
        return false;
    }
    // Snapshot the savegame with this scene's live progress folded in (see FlushLiveSceneFlags).
    SaveContext ctxCopy;
    std::memcpy(&ctxCopy, &gSaveContext, sizeof(SaveContext));
    FlushLiveSceneFlags(ctxCopy);

    CutsceneBlock cs = {};
    cs.version = kCutsceneBlockVersion;
    cs.sessionToken = SessionToken();
    cs.segment = (uint64_t)(uintptr_t)gPlayState->csCtx.segment;
    cs.state = gPlayState->csCtx.state;
    cs.frames = gPlayState->csCtx.frames;
    // If the pointer is one the injector planted, record it by name -- that survives restarts, where the raw
    // address doesn't. Identity check only; csCtx.segment is never dereferenced (it's garbage when idle).
    if (const char* planted = CutsceneInjector_GetPlantedPath()) {
        std::strncpy(cs.injectedPath, planted, sizeof(cs.injectedPath) - 1);
    }

    out.write((const char*)&header, sizeof(header));
    out.write((const char*)&ctxCopy, sizeof(SaveContext));
    out.write((const char*)&respawn, sizeof(respawn));
    WriteNote(out, note);
    out.write((const char*)&cs, sizeof(cs));
    out.close();

    SPDLOG_INFO("[SaveAnywhere] Saved '{}' as {} (scene {}{})", name, RelName(path), header.sceneNum,
                note.empty() ? "" : ", with note");
    return true;
}

} // namespace

bool IsPracticeMode() {
    return sPracticeMode;
}

void ClearPracticeMode() {
    sPracticeMode = false;
}

bool Save(const std::string& name, const std::string& folder, const std::string& note) {
    const std::string dest = SanitizeFolder(folder);
    if (IsReservedFolder(dest)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' is reserved for the macro library", dest);
        return false;
    }
    auto dir = dest.empty() ? GetFolder() : GetFolder() / dest;
    if (!dest.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            SPDLOG_ERROR("[SaveAnywhere] Failed to create folder {}: {}", dir.string(), ec.message());
            return false;
        }
    }
    return WriteSpot(dir / (SanitizeFileName(name) + ".bin"), name, note);
}

bool Overwrite(const std::string& fileName) {
    if (!IsSafeRelative(fileName)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to overwrite '{}': not a path inside save_anywhere", fileName);
        return false;
    }
    const auto path = GetFolder() / fileName;

    // Re-capture in place: keep the spot's label and note so tweak-and-resave doesn't cost you either. The
    // file name and folder are untouched by construction, and the attached macro is left alone (its start
    // state moves with this capture -- the UI warns about that before getting here).
    std::string name;
    std::string note;
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            SPDLOG_ERROR("[SaveAnywhere] '{}' no longer exists", fileName);
            return false;
        }
        FileHeader header = {};
        in.read((char*)&header, sizeof(header));
        if (in.gcount() != (std::streamsize)sizeof(header) ||
            std::memcmp(header.magic, kMagic, sizeof(kMagic)) != 0) {
            SPDLOG_ERROR("[SaveAnywhere] {} is not a valid save-anywhere file; refusing to overwrite it", fileName);
            return false;
        }
        header.name[sizeof(header.name) - 1] = '\0';
        name = header.name;
        note = ReadNote(in);
    }

    if (!WriteSpot(path, name, note)) {
        return false;
    }
    SPDLOG_INFO("[SaveAnywhere] Overwrote '{}' in place", fileName);
    return true;
}

bool Load(const std::string& fileName) {
    if (gPlayState == nullptr) {
        SPDLOG_ERROR("[SaveAnywhere] Cannot load outside of gameplay");
        return false;
    }
    if (!IsSafeRelative(fileName)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to load '{}': not a path inside save_anywhere", fileName);
        return false;
    }

    auto path = GetFolder() / fileName;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to open {}", path.string());
        return false;
    }

    FileHeader header = {};
    in.read((char*)&header, sizeof(header));
    if (in.gcount() != (std::streamsize)sizeof(header) || std::memcmp(header.magic, kMagic, sizeof(kMagic)) != 0) {
        SPDLOG_ERROR("[SaveAnywhere] {} is not a valid save-anywhere file", fileName);
        return false;
    }
    if (header.version != kVersion || header.saveContextSize != sizeof(SaveContext)) {
        SPDLOG_ERROR("[SaveAnywhere] {} was made by an incompatible version", fileName);
        return false;
    }

    SaveContext storedCtx;
    RespawnData respawn;
    in.read((char*)&storedCtx, sizeof(storedCtx));
    if (in.gcount() != (std::streamsize)sizeof(storedCtx)) {
        SPDLOG_ERROR("[SaveAnywhere] {} is truncated", fileName);
        return false;
    }
    in.read((char*)&respawn, sizeof(respawn));
    if (in.gcount() != (std::streamsize)sizeof(respawn)) {
        SPDLOG_ERROR("[SaveAnywhere] {} is truncated", fileName);
        return false;
    }
    std::streamoff afterNote = kNoteOffset;
    const std::string note = ReadNote(in, &afterNote); // absent on files written before notes existed

    // Cutscene block, if this file has one (absent on spots written before it existed).
    CutsceneBlock cs = {};
    bool haveCutscene = false;
    in.clear();
    in.seekg(afterNote, std::ios::beg);
    if (in) {
        in.read((char*)&cs, sizeof(cs));
        haveCutscene = in.gcount() == (std::streamsize)sizeof(cs) && cs.version == kCutsceneBlockVersion;
    }
    in.close();

    // Restore the savegame, then set up a Farore's-Wind-style warp to the stored spot
    // (respawnFlag = RESPAWN_MODE_TOP + 1 makes the player spawn at respawn[RESPAWN_MODE_TOP]).
    std::memcpy(&gSaveContext, &storedCtx, sizeof(SaveContext));

    // The scene teardown this load triggers runs Play_SaveSceneFlags, which flushes the CURRENT scene's live
    // actorCtx flags into the savegame we just restored -- stamping pre-load progress onto it. Without this,
    // killing a boss and then loading a spot saved before the fight would leave the boss dead. Point the live
    // flags at the restored values so that flush writes back exactly what was loaded.
    if (gPlayState->sceneNum >= 0 && gPlayState->sceneNum < (s32)ARRAY_COUNT(gSaveContext.sceneFlags)) {
        const SavedSceneFlags& restored = gSaveContext.sceneFlags[gPlayState->sceneNum];
        gPlayState->actorCtx.flags.chest = restored.chest;
        gPlayState->actorCtx.flags.swch = restored.swch;
        gPlayState->actorCtx.flags.clear = restored.clear;
        gPlayState->actorCtx.flags.collect = restored.collect;
    }

    // Commit the restored age against the scene teardown this load triggers. `linkAgeOnLoad`, not `linkAge`,
    // is what survives a transition: Player_Destroy does `gSaveContext.linkAge = play->linkAgeOnLoad`, and
    // Play_Destroy calls Inventory_SwapAgeEquipment() when the two disagree. Restoring gSaveContext alone
    // would therefore be undone on the way out -- the age reverting to whatever the CURRENT scene loaded as,
    // and the restored equipment swapped to the wrong age on top. Setting both is how the game's own age
    // changes commit (the Temple of Time cutscenes write linkAgeOnLoad for exactly this reason).
    gPlayState->linkAgeOnLoad = gSaveContext.linkAge;

    // Force the incoming scene to (re)start its music. Environment_PlaySceneSequence only queues a sequence
    // when `gSaveContext.seqId != play->sequenceCtx.seqId`, and seqId is a "what is already playing" tracker
    // that we just overwrote from the file. Restoring a spot whose stored seqId happens to match the target
    // scene's -- which is the common case, since the spot was saved in that scene -- would convince the game
    // the right music is already playing and it would never start it. Same reset the game uses after a death
    // or a Sun's Song time skip.
    gSaveContext.seqId = (u8)NA_BGM_DISABLED;
    gSaveContext.natureAmbienceId = NATURE_ID_DISABLED;

    // Room_AllocateAndLoad takes the room to load from respawn[respawnFlag - 1].roomIndex, which is what we're
    // about to set. That index only means anything in the scene it was captured in: when this spot's entrance
    // leads somewhere else -- which happens whenever gSaveContext.entranceIndex had drifted away from the live
    // scene at save time, routine during wrong-warp setups -- it can exceed the target scene's room count and
    // trip the `roomNum < play->numRooms` assert during scene init, before anything else gets a chance to run.
    // Room 0 always exists, so fall back to it rather than loading with an index we can't vouch for.
    {
        const s16 entr = respawn.entranceIndex;
        const bool entranceInTable = entr >= 0 && entr < (s16)ENTR_MAX;
        const s8 targetScene = entranceInTable ? gEntranceTable[entr].scene : (s8)-1;
        if (!entranceInTable || targetScene != (s8)header.sceneNum) {
            if (respawn.roomIndex != 0) {
                SPDLOG_WARN("[SaveAnywhere] '{}' was saved in scene {} room {}, but its entrance {:#x} leads to "
                            "scene {}; falling back to room 0",
                            fileName, header.sceneNum, respawn.roomIndex, (uint16_t)entr, targetScene);
                respawn.roomIndex = 0;
            }
        }
    }

    gSaveContext.respawn[RESPAWN_MODE_TOP] = respawn;
    gSaveContext.respawnFlag = RESPAWN_MODE_TOP + 1;
    gSaveContext.entranceIndex = respawn.entranceIndex;

    // Practice mode: never write the player's real save file while a loaded state is active.
    sPracticeMode = true;

    // Trigger the scene reload.
    gPlayState->transitionTrigger = TRANS_TRIGGER_START;
    gPlayState->nextEntranceIndex = respawn.entranceIndex;
    gPlayState->transitionType = TRANS_TYPE_FADE_BLACK;

    // Surface the spot's instructions. Pure UI -- it never touches game state, so a macro recorded or played
    // from this spot behaves identically whether or not the panel is up.
    // Queue the cutscene pointer for reapplication once the scene reload finishes. Cleared first so a load
    // that carries no cutscene can't inherit a stale arm from a previous one.
    sPendingCutscene = {};
    if (haveCutscene) {
        ArmCutsceneRestore(cs);
    }

    sLoadedNote = note;
    sLoadedNoteTitle = header.name;
    if (!sLoadedNote.empty() && SohGui::mSaveAnywhereNoteWindow != nullptr) {
        SohGui::mSaveAnywhereNoteWindow->Show();
    }

    SPDLOG_INFO("[SaveAnywhere] Loaded '{}' (scene {}); practice mode ON (real saving disabled)", header.name,
                header.sceneNum);
    return true;
}

std::vector<SlotInfo> List() {
    std::vector<SlotInfo> slots;
    std::error_code ec;
    const auto root = GetFolder();
    // Recursive so spots inside folders are listed too; the macro library is skipped.
    for (auto& entry : std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".bin") {
            continue;
        }
        const std::string rel = RelName(entry.path());
        auto folder = std::filesystem::path(rel).parent_path().generic_string();
        if (IsReservedFolder(folder)) {
            continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        FileHeader header = {};
        in.read((char*)&header, sizeof(header));
        if (in.gcount() == (std::streamsize)sizeof(header) && std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0 &&
            header.version == kVersion) {
            SlotInfo slot;
            slot.fileName = rel;
            slot.folder = folder;
            slot.name = header.name;
            slot.note = ReadNote(in); // seeks past the payload; "" for pre-note files
            slot.sceneNum = header.sceneNum;
            slot.timestamp = header.timestamp;
            slots.push_back(slot);
        }
    }
    std::sort(slots.begin(), slots.end(),
              [](const SlotInfo& a, const SlotInfo& b) { return a.timestamp > b.timestamp; });
    return slots;
}

bool Delete(const std::string& fileName) {
    if (!IsSafeRelative(fileName)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to delete '{}': not a path inside save_anywhere", fileName);
        return false;
    }
    std::error_code ec;
    return std::filesystem::remove(GetFolder() / fileName, ec);
}

std::vector<std::string> ListFolders() {
    std::vector<std::string> folders;
    std::error_code ec;
    const auto root = GetFolder();
    for (auto& entry : std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_directory(ec)) {
            continue;
        }
        const std::string rel = RelName(entry.path());
        if (!IsReservedFolder(rel)) {
            folders.push_back(rel);
        }
    }
    std::sort(folders.begin(), folders.end());
    return folders;
}

bool CreateFolder(const std::string& folder) {
    const std::string clean = SanitizeFolder(folder);
    if (clean.empty()) {
        SPDLOG_ERROR("[SaveAnywhere] Folder name is empty after sanitizing '{}'", folder);
        return false;
    }
    if (IsReservedFolder(clean)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' is reserved for the macro library", clean);
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(GetFolder() / clean, ec);
    if (ec) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to create folder '{}': {}", clean, ec.message());
        return false;
    }
    SPDLOG_INFO("[SaveAnywhere] Created folder '{}'", clean);
    return true;
}

bool DeleteFolder(const std::string& folder, bool withContents) {
    const std::string clean = SanitizeFolder(folder);
    if (clean.empty() || IsReservedFolder(clean) || !IsSafeRelative(clean)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to delete folder '{}'", folder);
        return false;
    }
    const auto path = GetFolder() / clean;
    std::error_code ec;
    if (!std::filesystem::is_directory(path, ec)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' is not a folder", clean);
        return false;
    }
    if (withContents) {
        const auto removed = std::filesystem::remove_all(path, ec);
        if (ec) {
            SPDLOG_ERROR("[SaveAnywhere] Failed to delete folder '{}': {}", clean, ec.message());
            return false;
        }
        SPDLOG_INFO("[SaveAnywhere] Deleted folder '{}' and {} item(s) inside", clean, (uint64_t)removed);
        return true;
    }
    // Non-recursive: std::filesystem::remove only succeeds on an empty directory, which is the guard we want.
    if (!std::filesystem::remove(path, ec) || ec) {
        SPDLOG_ERROR("[SaveAnywhere] Folder '{}' is not empty", clean);
        return false;
    }
    SPDLOG_INFO("[SaveAnywhere] Deleted empty folder '{}'", clean);
    return true;
}

bool MoveToFolder(const std::string& fileName, const std::string& folder, std::string* outNewFileName) {
    if (!IsSafeRelative(fileName)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to move '{}': not a path inside save_anywhere", fileName);
        return false;
    }
    const std::string dest = SanitizeFolder(folder);
    if (IsReservedFolder(dest)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' is reserved for the macro library", dest);
        return false;
    }
    const auto root = GetFolder();
    const auto from = root / fileName;
    const auto destDir = dest.empty() ? root : root / dest;
    const auto to = destDir / std::filesystem::path(fileName).filename();
    std::error_code ec;
    if (from == to) {
        if (outNewFileName != nullptr) {
            *outNewFileName = fileName;
        }
        return true; // already there
    }
    if (!std::filesystem::exists(from, ec)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' no longer exists", fileName);
        return false;
    }
    std::filesystem::create_directories(destDir, ec);
    if (std::filesystem::exists(to, ec)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' already holds a spot named {}", dest.empty() ? std::string("(root)") : dest,
                     to.filename().string());
        return false;
    }
    if (!MoveSlotFiles(from, to)) {
        return false;
    }
    const std::string rel = RelName(to);
    if (outNewFileName != nullptr) {
        *outNewFileName = rel;
    }
    SPDLOG_INFO("[SaveAnywhere] Moved '{}' -> '{}'", fileName, rel);
    return true;
}

bool SetNote(const std::string& fileName, const std::string& note) {
    if (!IsSafeRelative(fileName)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to edit '{}': not a path inside save_anywhere", fileName);
        return false;
    }
    const auto path = GetFolder() / fileName;
    // The note sits mid-file, so the payload ahead of it and everything after it are read back verbatim and
    // rewritten around the new text. Cheap: the fixed payload is a header plus one SaveContext, not the
    // multi-MB heaps a save state holds. Preserving the tail is what keeps the cutscene block (and any block
    // added after it) intact when a note is edited.
    std::vector<char> payload((size_t)kNoteOffset);
    std::vector<char> tail;
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            SPDLOG_ERROR("[SaveAnywhere] Failed to open {}", path.string());
            return false;
        }
        in.read(payload.data(), (std::streamsize)payload.size());
        if (in.gcount() != (std::streamsize)payload.size()) {
            SPDLOG_ERROR("[SaveAnywhere] {} is truncated; refusing to rewrite it", fileName);
            return false;
        }
        std::streamoff afterNote = kNoteOffset;
        ReadNote(in, &afterNote);
        in.clear();
        in.seekg(afterNote, std::ios::beg);
        if (in) {
            tail.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to open {} for writing", path.string());
        return false;
    }
    out.write(payload.data(), (std::streamsize)payload.size());
    WriteNote(out, note);
    if (!tail.empty()) {
        out.write(tail.data(), (std::streamsize)tail.size());
    }
    if (!out) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to write the note for '{}'", fileName);
        return false;
    }
    SPDLOG_INFO("[SaveAnywhere] {} the note on '{}'", note.empty() ? "Cleared" : "Updated", fileName);
    return true;
}

const std::string& GetLoadedNote() {
    return sLoadedNote;
}

const std::string& GetLoadedNoteTitle() {
    return sLoadedNoteTitle;
}

void ClearLoadedNote() {
    sLoadedNote.clear();
    sLoadedNoteTitle.clear();
}

void PreviewNote(const std::string& title, const std::string& note) {
    sLoadedNote = note;
    sLoadedNoteTitle = title;
    if (!note.empty() && SohGui::mSaveAnywhereNoteWindow != nullptr) {
        SohGui::mSaveAnywhereNoteWindow->Show();
    }
}

bool Rename(const std::string& fileName, const std::string& newName, std::string* outNewFileName) {
    if (!IsSafeRelative(fileName)) {
        SPDLOG_ERROR("[SaveAnywhere] Refusing to rename '{}': not a path inside save_anywhere", fileName);
        return false;
    }
    if (newName.empty()) {
        SPDLOG_ERROR("[SaveAnywhere] Rename needs a non-empty name");
        return false;
    }
    const auto root = GetFolder();
    auto path = root / fileName;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        SPDLOG_ERROR("[SaveAnywhere] '{}' no longer exists", fileName);
        return false;
    }
    // Keep the file name in step with the display name, staying in the same folder.
    const auto target = path.parent_path() / (SanitizeFileName(newName) + ".bin");
    if (target != path) {
        if (std::filesystem::exists(target, ec)) {
            SPDLOG_ERROR("[SaveAnywhere] A spot named {} already exists here", target.filename().string());
            return false;
        }
        if (!MoveSlotFiles(path, target)) {
            return false;
        }
        path = target;
    }
    // The label shown in the list comes from the header, so patch it in place.
    std::fstream f(path, std::ios::binary | std::ios::in | std::ios::out);
    if (f) {
        FileHeader header = {};
        f.read((char*)&header, sizeof(header));
        if (f.gcount() == (std::streamsize)sizeof(header) && std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0) {
            std::memset(header.name, 0, sizeof(header.name));
            std::strncpy(header.name, newName.c_str(), sizeof(header.name) - 1);
            f.clear();
            f.seekp(0);
            f.write((const char*)&header, sizeof(header));
        } else {
            SPDLOG_WARN("[SaveAnywhere] Renamed the file but could not update the label inside '{}'", fileName);
        }
    }
    const std::string rel = RelName(path);
    if (outNewFileName != nullptr) {
        *outNewFileName = rel;
    }
    SPDLOG_INFO("[SaveAnywhere] Renamed '{}' -> '{}' ({})", fileName, newName, rel);
    return true;
}

} // namespace SohSaveAnywhere

// Skips Ship::GuiWindow::Draw()'s default Begin/End so DrawElement can frame the window itself.
void SaveAnywhereNoteWindow::Draw() {
    if (!IsVisible()) {
        return;
    }
    DrawElement();
    SyncVisibilityConsoleVariable();
}

void SaveAnywhereNoteWindow::DrawElement() {
    const std::string& note = SohSaveAnywhere::GetLoadedNote();
    if (note.empty()) {
        Hide(); // nothing to say (spot had no note, or it was cleared) -- don't leave an empty box up
        return;
    }
    const std::string& title = SohSaveAnywhere::GetLoadedNoteTitle();

    const float fontScale = CVarGetFloat(CVAR_NOTE_PANEL("FontScale"), 1.4f);
    const int anchor = CVarGetInteger(CVAR_NOTE_PANEL("Anchor"), NOTE_ANCHOR_FREE);
    const float width = CVarGetFloat(CVAR_NOTE_PANEL("Width"), 380.0f);
    const float bgAlpha = CVarGetFloat(CVAR_NOTE_PANEL("BgAlpha"), 0.85f);
    const bool titleBar = CVarGetInteger(CVAR_NOTE_PANEL("TitleBar"), 0) != 0;
    const bool showName = CVarGetInteger(CVAR_NOTE_PANEL("SpotName"), 1) != 0;

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (!titleBar) {
        flags |= ImGuiWindowFlags_NoTitleBar;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    if (anchor != NOTE_ANCHOR_FREE) {
        // Pinned to a screen edge at a fixed width: identical framing every take, and it can't be nudged
        // out of shot mid-recording. Height still tracks the text, capped to the viewport.
        const float x = (anchor == NOTE_ANCHOR_LEFT) ? vp->WorkPos.x : (vp->WorkPos.x + vp->WorkSize.x - width);
        ImGui::SetNextWindowPos(ImVec2(x, vp->WorkPos.y), ImGuiCond_Always);
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, vp->WorkSize.y));
        flags |= ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoDocking |
                 ImGuiWindowFlags_AlwaysAutoResize;
    } else {
        ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(ImVec2(160.0f, 0.0f), ImVec2(FLT_MAX, vp->WorkSize.y));
    }
    ImGui::SetNextWindowBgAlpha(bgAlpha);

    // Roomy padding and soft corners: the default ImGui frame reads as debug UI on camera.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 16.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 10.0f);

    bool open = true;
    if (ImGui::Begin("Save Spot Note", titleBar ? &open : nullptr, flags)) {
        ImGui::SetWindowFontScale(fontScale);

        if (showName && !title.empty()) {
            // Accent bar in the padding gutter + the spot name, so the note reads as a titled card.
            const ImU32 accent = IM_COL32(120, 190, 255, 255);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float lineH = ImGui::GetTextLineHeight();
            dl->AddRectFilled(ImVec2(p.x - 9.0f, p.y), ImVec2(p.x - 5.0f, p.y + lineH), accent, 2.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(accent));
            ImGui::TextUnformatted(title.c_str());
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(0.0f, lineH * 0.35f));
        }

        // Rendered a line at a time (still wrapped) so blank lines act as paragraph breaks -- step lists in a
        // note stay legible instead of collapsing into one block.
        ImGui::PushTextWrapPos(0.0f);
        size_t start = 0;
        while (start <= note.size()) {
            const size_t nl = note.find('\n', start);
            std::string line = note.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty()) {
                ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight() * 0.45f));
            } else {
                ImGui::TextUnformatted(line.c_str());
            }
            if (nl == std::string::npos) {
                break;
            }
            start = nl + 1;
        }
        ImGui::PopTextWrapPos();

        // With no title bar there's no X, so reveal a Close button only on hover -- nothing to see on camera.
        if (!titleBar && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (ImGui::SmallButton("Close")) {
                Hide();
            }
        }
        ImGui::SetWindowFontScale(1.0f); // leave the window's scale neutral for anything drawn later
    }
    ImGui::End();
    ImGui::PopStyleVar(4);

    if (!open) {
        Hide();
    }
}
