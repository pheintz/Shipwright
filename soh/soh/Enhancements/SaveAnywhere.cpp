#include "SaveAnywhere.h"

#include <fstream>
#include <filesystem>
#include <cstring>
#include <cctype>
#include <ctime>
#include <algorithm>

#include <libultraship/libultraship.h>
#include <spdlog/spdlog.h>

#include "z64.h"
#include "z64save.h"
#include <variables.h>
#include <functions.h>

extern "C" SaveContext gSaveContext;
extern "C" PlayState* gPlayState;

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

} // namespace

bool IsPracticeMode() {
    return sPracticeMode;
}

void ClearPracticeMode() {
    sPracticeMode = false;
}

bool Save(const std::string& name) {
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

    auto path = GetFolder() / (SanitizeFileName(name) + ".bin");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        SPDLOG_ERROR("[SaveAnywhere] Failed to open {} for writing", path.string());
        return false;
    }
    out.write((const char*)&header, sizeof(header));
    out.write((const char*)&gSaveContext, sizeof(SaveContext));
    out.write((const char*)&respawn, sizeof(respawn));
    out.close();

    SPDLOG_INFO("[SaveAnywhere] Saved '{}' (scene {})", name, header.sceneNum);
    return true;
}

bool Load(const std::string& fileName) {
    if (gPlayState == nullptr) {
        SPDLOG_ERROR("[SaveAnywhere] Cannot load outside of gameplay");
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
    in.close();

    // Restore the savegame, then set up a Farore's-Wind-style warp to the stored spot
    // (respawnFlag = RESPAWN_MODE_TOP + 1 makes the player spawn at respawn[RESPAWN_MODE_TOP]).
    std::memcpy(&gSaveContext, &storedCtx, sizeof(SaveContext));
    gSaveContext.respawn[RESPAWN_MODE_TOP] = respawn;
    gSaveContext.respawnFlag = RESPAWN_MODE_TOP + 1;
    gSaveContext.entranceIndex = respawn.entranceIndex;

    // Practice mode: never write the player's real save file while a loaded state is active.
    sPracticeMode = true;

    // Trigger the scene reload.
    gPlayState->transitionTrigger = TRANS_TRIGGER_START;
    gPlayState->nextEntranceIndex = respawn.entranceIndex;
    gPlayState->transitionType = TRANS_TYPE_FADE_BLACK;

    SPDLOG_INFO("[SaveAnywhere] Loaded '{}' (scene {}); practice mode ON (real saving disabled)", header.name,
                header.sceneNum);
    return true;
}

std::vector<SlotInfo> List() {
    std::vector<SlotInfo> slots;
    std::error_code ec;
    for (auto& entry : std::filesystem::directory_iterator(GetFolder(), ec)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".bin") {
            continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        FileHeader header = {};
        in.read((char*)&header, sizeof(header));
        if (in.gcount() == (std::streamsize)sizeof(header) && std::memcmp(header.magic, kMagic, sizeof(kMagic)) == 0 &&
            header.version == kVersion) {
            SlotInfo slot;
            slot.fileName = entry.path().filename().string();
            slot.name = header.name;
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
    std::error_code ec;
    return std::filesystem::remove(GetFolder() / fileName, ec);
}

} // namespace SohSaveAnywhere
