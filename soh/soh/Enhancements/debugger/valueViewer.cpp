#include "valueViewer.h"
#include "soh/SohGui/UIWidgets.hpp"
#include "soh/SohGui/SohGui.hpp"
#include "soh/OTRGlobals.h"
#include "soh/ShipInit.hpp"
#include <cstring>
#include <cstdio>

extern "C" {
#include <z64.h>
#include "variables.h"
#include "functions.h"
#include "macros.h"
#include "soh/cvar_prefixes.h"
// DoorWarp1 struct for the blue warp timer row. Included inside extern "C" so everything global.h pulls in
// keeps C linkage.
#include "overlays/actors/ovl_Door_Warp1/z_door_warp1.h"
extern PlayState* gPlayState;
extern s16 sWarpTimerTarget; // blue warp: the value warpTimer is compared against (door_warp_1 file global)
void GfxPrint_SetColor(GfxPrint* printer, u32 r, u32 g, u32 b, u32 a);
void GfxPrint_SetPos(GfxPrint* printer, s32 x, s32 y);
s32 GfxPrint_Printf(GfxPrint* printer, const char* fmt, ...);
// Detects whether a cutscene pointer is actually an OTR resource path (how the engine resolves actor cutscenes).
int ResourceMgr_OTRSigCheck(char* imgData);
}

#define CVAR_NAME CVAR_DEVELOPER_TOOLS("ValueViewerEnablePrinting")
#define CVAR_DEFAULT 0
#define CVAR_VALUE CVarGetInteger(CVAR_NAME, CVAR_DEFAULT)

ImVec4 WHITE = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);

// "Last watched cutscene" tracking shared by the CS name row and the injector panel. The row only
// dereferences csCtx.segment while the cutscene system is actively running it; pointers planted by the
// injector are marked known here (their identity is certain -- they're our own literals), so the row
// names them immediately without ever reading through an unverified pointer.
static char sCsNameBuf[96] = "(none)";
static void* sCsLastKnownSeg = NULL;

// Cutscene pointers the injector can plant. These are string literals with static storage, so their addresses
// are stable for the whole run -- that's what makes a planted pointer identifiable later (and what lets Save
// Anywhere store a plant by NAME and re-plant the identical literal on load, see CutsceneInjector_* below).
static const char* kInjectableCutscenePaths[] = {
    "__OTR__scenes/shared/spot05_scene/gMinuetCs",
    "__OTR__scenes/shared/spot17_scene/gDeathMountainCraterBoleroCs",
    "__OTR__scenes/nonmq/ice_doukutu_scene/gIceCavernSerenadeCs",
    "__OTR__scenes/shared/tokinoma_scene/gTempleOfTimePreludeCs",
    "__OTR__scenes/shared/hakasitarelay_scene/gSongOfStormsCs",
    "__OTR__scenes/shared/hakaana_ouke_scene/gSunSongGraveSunSongTeachCs",
    "__OTR__scenes/shared/hakaana_ouke_scene/gSunSongGraveSunSongTeachPart2Cs",
    "__OTR__scenes/shared/nakaniwa_scene/gZeldasCourtyardLullabyCs",
    "__OTR__scenes/shared/nakaniwa_scene/gZeldasCourtyardMeetCs",
    "__OTR__scenes/shared/nakaniwa_scene/gZeldasCourtyardWindowCs",
    "__OTR__scenes/shared/nakaniwa_scene/gZeldasCourtyardGanonCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldIntroCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldGetOoTCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldZeldaSongOfTimeCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldEastEponaJumpCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldWestEponaJumpCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldSouthEponaJumpCs",
    "__OTR__scenes/shared/spot00_scene/gHyruleFieldGateEponaJumpCs",
    "__OTR__scenes/shared/spot01_scene/gKakarikoVillageIntroCs",
    "__OTR__scenes/shared/spot02_scene/gGraveyardIntroCs",
    "__OTR__scenes/shared/spot04_scene/gKokiriForestDekuSproutCs",
    "__OTR__scenes/shared/spot06_scene/gLakeHyliaIntroCs",
    "__OTR__scenes/shared/spot06_scene/gLakeHyliaOwlCs",
    "__OTR__scenes/shared/spot07_scene/gZorasDomainIntroCs",
    "__OTR__scenes/shared/spot08_scene/gZorasFountainIntroCs",
    "__OTR__scenes/shared/spot09_scene/gGerudoValleyIntroCs",
    "__OTR__scenes/shared/spot09_scene/gGerudoValleyBridgeJumpFieldFortressCs",
    "__OTR__scenes/shared/spot09_scene/gGerudoValleyBridgeJumpFortressToFieldCs",
    "__OTR__scenes/shared/spot11_scene/gDesertColossusIntroCs",
    "__OTR__scenes/shared/spot12_scene/gGerudoFortressIntroCs",
    "__OTR__scenes/shared/spot12_scene/gGerudoFortressFirstCaptureCs",
    "__OTR__scenes/shared/spot15_scene/gHyruleCastleIntroCs",
    "__OTR__scenes/shared/spot16_scene/gDMTIntroCs",
    "__OTR__scenes/shared/spot16_scene/gDMTOwlCs",
    "__OTR__scenes/shared/spot17_scene/gDeathMountainCraterIntroCs",
    "__OTR__scenes/shared/spot18_scene/gGoronCityIntroCs",
    "__OTR__scenes/shared/spot18_scene/gGoronCityDarunia01Cs",
    "__OTR__scenes/shared/spot18_scene/gGoronCityDaruniaCorrectCs",
    "__OTR__scenes/shared/spot18_scene/gGoronCityDaruniaWrongCs",
    "__OTR__scenes/shared/spot20_scene/gLonLonRanchIntroCs",
    "__OTR__scenes/nonmq/ydan_scene/gDekuTreeIntroCs",
    "__OTR__scenes/nonmq/ddan_scene/gDcOpeningCs",
    "__OTR__scenes/nonmq/bdan_scene/gJabuJabuIntroCs",
    "__OTR__scenes/shared/jyasinboss_scene/gSpiritBossNabooruKnuckleIntroCs",
    "__OTR__scenes/shared/jyasinboss_scene/gSpiritBossNabooruKnuckleDefeatCs",
    "__OTR__scenes/shared/yousei_izumi_yoko_scene/gGreatFairyDinsFireCs",
    "__OTR__scenes/shared/yousei_izumi_yoko_scene/gGreatFairyFaroresWindCs",
    "__OTR__scenes/shared/yousei_izumi_yoko_scene/gGreatFairyNayrusLoveCs",
    "__OTR__scenes/shared/daiyousei_izumi_scene/gGreatFairyMagicCs",
    "__OTR__scenes/shared/daiyousei_izumi_scene/gGreatFairyDoubleMagicCs",
    "__OTR__scenes/shared/daiyousei_izumi_scene/gGreatFairyDoubleDefenseCs",
    "__OTR__scenes/shared/ganon_tou_scene/gGanonsCastleIntroCs",
    "__OTR__scenes/shared/ganon_tou_scene/gRainbowBridgeCs",
    "__OTR__scenes/nonmq/ganontika_scene/gForestBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gFireBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gWaterBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gShadowBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gSpiritBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gLightBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gTowerBarrierCs",
    "__OTR__scenes/nonmq/ganontika_scene/gForestTrialSageCs",
    "__OTR__scenes/nonmq/ganontika_scene/gFireTrialSageCs",
    "__OTR__scenes/nonmq/ganontika_scene/gWaterTrialSageCs",
    "__OTR__scenes/nonmq/ganontika_scene/gShadowTrialSageCs",
    "__OTR__scenes/nonmq/ganontika_scene/gSpiritTrialSageCs",
    "__OTR__scenes/nonmq/ganontika_scene/gLightTrialSageCs",
    "__OTR__scenes/shared/tokinoma_scene/gTempleOfTimeIntroCs",
    "__OTR__scenes/shared/tokinoma_scene/gTempleOfTimeFirstAdultCs",
};
constexpr int kNumInjectableCutscenes = (int)(sizeof(kInjectableCutscenePaths) / sizeof(kInjectableCutscenePaths[0]));

// Plant `path`'s literal into csCtx.segment and mark it as the last watched cutscene -- exactly what the
// "Inject Cutscene Pointer" button does, factored out so Save Anywhere can replay a stored plant on load.
static void CutsceneInjector_Plant(const char* path) {
    gPlayState->csCtx.segment = (void*)path;
    const char* slash = strrchr(path, '/');
    const char* nm = (slash != NULL) ? slash + 1 : path;
    strncpy(sCsNameBuf, nm, sizeof(sCsNameBuf) - 1);
    sCsNameBuf[sizeof(sCsNameBuf) - 1] = '\0';
    sCsLastKnownSeg = (void*)path;
}

const char* CutsceneInjector_GetPlantedPath() {
    if (gPlayState == NULL || gPlayState->csCtx.segment == NULL) {
        return NULL;
    }
    // Pointer identity only -- never dereferenced. When idle, csCtx.segment is recycled garbage by design
    // (wrong warps depend on that), so reading through it to sniff for "__OTR__" could fault.
    for (int i = 0; i < kNumInjectableCutscenes; i++) {
        if (gPlayState->csCtx.segment == (void*)kInjectableCutscenePaths[i]) {
            return kInjectableCutscenePaths[i];
        }
    }
    return NULL;
}

bool CutsceneInjector_PlantPath(const char* path) {
    if (gPlayState == NULL || path == NULL) {
        return false;
    }
    for (int i = 0; i < kNumInjectableCutscenes; i++) {
        if (strcmp(path, kInjectableCutscenePaths[i]) == 0) {
            CutsceneInjector_Plant(kInjectableCutscenePaths[i]);
            return true;
        }
    }
    return false;
}

// clang-format off
std::vector<ValueTableElement> valueTable = {
    { "Time",               "gSaveContext.dayTime",                 "TIME:",   TYPE_U16,   false, []() -> void* { return &gSaveContext.dayTime; },                      WHITE },
    { "Age",                "gSaveContext.linkAge",                 "AGE:",    TYPE_S32,   false, []() -> void* { return &gSaveContext.linkAge; },                      WHITE },
    { "Health",             "gSaveContext.health",                  "HP:",     TYPE_S16,   false, []() -> void* { return &gSaveContext.health; },                       WHITE },
    { "Navi Timer",         "gSaveContext.naviTimer",               "NAVI:",   TYPE_U16,   false, []() -> void* { return &gSaveContext.naviTimer; },                    WHITE },
    { "Scene ID",           "play->sceneNum",                       "SCENE:",  TYPE_S16,   true,  []() -> void* { return &gPlayState->sceneNum; },                      WHITE },
    // Counts ONLY frames where game logic actually ran: incremented inside Play_Update's
    // `if (!isPaused && (IREG(72) == 0))`. Frozen during every kaleido state, so the delta across a
    // pause/unpause is exactly how many game frames the cycle consumed -- the number to compare against a
    // reference platform when a trick's frame timing differs.
    { "Gameplay Frames",    "play->gameplayFrames",                 "GFRM:",   TYPE_U32,   true,  []() -> void* { return &gPlayState->gameplayFrames; },                WHITE },
    // Kaleido state machine: 0 = unpaused, 1-2 open, 18 = unpause setup, 0x13 (19) = unpause-close.
    { "Pause State",        "play->pauseCtx.state",                 "PAUSE:",  TYPE_U16,   true,  []() -> void* { return &gPlayState->pauseCtx.state; },                WHITE },
    { "Room ID",            "play->roomCtx.curRoom.num",            "ROOM:",   TYPE_S8,    true,  []() -> void* { return &gPlayState->roomCtx.curRoom.num; },           WHITE },
    { "Entrance ID",        "gSaveContext.entranceIndex",           "ENTR:",   TYPE_S32,   false, []() -> void* { return &gSaveContext.entranceIndex; },                WHITE },
    { "Cutscene ID",        "gSaveContext.cutsceneIndex",           "CUTS:",   TYPE_S32,   false, []() -> void* { return &gSaveContext.cutsceneIndex; },                WHITE },
    { "Next Cutscene ID",   "gSaveContext.nextCutsceneIndex",       "NCUT:",   TYPE_U16,   false, []() -> void* { return &gSaveContext.nextCutsceneIndex; },            WHITE },
    // >= 4 (SCENE_LAYER_CUTSCENE_FIRST) means the scene was entered on a cutscene layer. That is one of the
    // conditions that stops Interface_Update from ever calling func_80083108, so restricted items stay usable
    // -- the code behind "you can use restricted items after a wrong warp".
    { "Scene Setup Index",  "gSaveContext.sceneSetupIndex",         "SETU:",   TYPE_S32,   false, []() -> void* { return &gSaveContext.sceneSetupIndex; },              WHITE },
    // SREG(30). Scales how fast animations advance PER GAME FRAME:
    //     skelAnime->curFrame += skelAnime->playSpeed * (R_UPDATE_RATE * 0.5f)     (z_skelanime.c)
    // 3 = normal (1.5 anim frames per game frame), 2 = kaleido, 1 = set during some transitions
    // (z_play.c:807), restored to 3 when they end. SoH also derives its interpolation target from it:
    // `int original_fps = 60 / R_UPDATE_RATE` (OTRGlobals.cpp).
    //
    // This is the one thing that desyncs an ANIMATION length from a FRAME COUNT. Counters like the blue warp
    // timer tick once per game frame regardless, so a frame-perfect input still lands; but an animation
    // measured in game frames gets longer or shorter as this changes. If a death or spin looks the wrong
    // length against a console reference while every counter matches, read this first.
    { "Anim Update Rate",   "R_UPDATE_RATE (SREG 30)",              "URATE:",  TYPE_S16,   false, []() -> void* { return &R_UPDATE_RATE; },                             WHITE },
    // Farore's Wind cast gate. Player_UseItem lets FW through on EITHER of two conditions
    // (z_player.c, "Handle magic spells"):
    //   1. FWPT > 0            -- a warp point already exists; fires with no magic check at all
    //   2. MCAP != 0 && MSTA == 0 (MAGIC_STATE_IDLE) && MAGI >= 12
    // If neither holds you get NA_SE_SY_ERROR and nothing else, which is indistinguishable from a
    // missed frame. FWPT is derived at scene init by func_8002FA60 from fw.set (FWST) -- granting the
    // FW *item* in the save editor sets neither, so a save-editor grant lands on path 2 and needs magic.
    { "Magic",              "gSaveContext.magic",                   "MAGI:",   TYPE_S8,    false, []() -> void* { return &gSaveContext.magic; },                        WHITE },
    { "Magic Capacity",     "gSaveContext.magicCapacity",           "MCAP:",   TYPE_S16,   false, []() -> void* { return &gSaveContext.magicCapacity; },                WHITE },
    { "Magic State",        "gSaveContext.magicState (0=IDLE)",     "MSTA:",   TYPE_S16,   false, []() -> void* { return &gSaveContext.magicState; },                   WHITE },
    { "FW Set",             "gSaveContext.fw.set",                  "FWST:",   TYPE_S32,   false, []() -> void* { return &gSaveContext.fw.set; },                       WHITE },
    // The entrance the FW return writes into nextEntranceIndex, and therefore what the pending cutscene layer
    // offsets. This is what decides where an FW wrong warp lands: destination = gEntranceTable[FWEN + 5] for a
    // 0xFFF1 warp (Deku / Dodongo), +4 for Jabu's 0xFFF0.
    // Note it is NOT the entrance of the room you cast in -- Player_Action_808507F4 copies it from
    // respawn[RESPAWN_MODE_DOWN].entranceIndex, i.e. the void-out respawn entrance in effect at cast time.
    { "FW Entrance",        "gSaveContext.fw.entranceIndex",        "FWEN:",   TYPE_S32,   false, []() -> void* { return &gSaveContext.fw.entranceIndex; },             WHITE },
    { "FW Warp Point",      "respawn[RESPAWN_MODE_TOP].data",       "FWPT:",   TYPE_S8,    false, []() -> void* { return &gSaveContext.respawn[RESPAWN_MODE_TOP].data; }, WHITE },
    // Whether the button FW is equipped on is currently dimmed. This is the boss-room restriction, and it is
    // enforced in the C_BTN_ITEM macro (macros.h) -- a dimmed button makes Player_GetItemOnButton hand back
    // ITEM_NONE, so Player_UseItem is never reached and the press does nothing at all (not even an error sfx).
    //   0 = BTN_ENABLED (usable)   0xFF = BTN_DISABLED (dimmed)   0xFE = FW not on any button
    // func_80083108 is what re-dims it, and Interface_Update only calls it when ALL of these hold:
    //   pauseCtx.state == 0, sceneSetupIndex < 4, msgMode == MSGMODE_NONE, gameOverCtx inactive
    // plus func_80083108's own gate, cutsceneIndex < 0xFFF0. Any one of those failing leaves the button as
    // the pause menu left it -- which is the window this trick lives in. Watch FWBT flip 0 -> 255 to see the
    // exact frame it closes; MSGM staying non-zero is what holds it open.
    { "FW Button Status",   "buttonStatus[FW slot]",                "FWBT:",   TYPE_U8,    false, []() -> void* {
        static u8 status;
        status = 0xFE;
        for (size_t i = 0; i < ARRAY_COUNT(gSaveContext.equips.buttonItems); i++) {
            if (gSaveContext.equips.buttonItems[i] == ITEM_FARORES_WIND) {
                status = gSaveContext.buttonStatus[i];
                break;
            }
        }
        return &status;
    }, WHITE },
    { "Message Mode",       "play->msgCtx.msgMode (0=NONE)",        "MSGM:",   TYPE_U8,    true,  []() -> void* { return &gPlayState->msgCtx.msgMode; },                 WHITE },
    // Rendered as a string: segment is a host pointer (8 bytes on x64), so a TYPE_U32 read would show only
    // the truncated low half. Note that Play_Init's func_8006450C resets csCtx.state and unk_0C but NOT
    // segment -- it keeps whatever was in the recycled PlayState memory, which is what the row below relies on.
    { "Cutscene Pointer",   "play->csCtx.segment",                  "CSPTR:",  TYPE_STRING, true, []() -> void* {
        static char buf[24];
        snprintf(buf, sizeof(buf), "%p", gPlayState->csCtx.segment);
        return (void*)buf;
    }, WHITE },
    // Read-only: resolve the cutscene pointer to a name. Actor-set cutscenes (spells/songs/warps/medallions)
    // store an OTR path like "__OTR__scenes/.../gMinuetCs"; we show the trailing symbol (gMinuetCs). Scene-
    // embedded cutscenes hold raw command data (not a path), so those read as "(scene/non-OTR)".
    //
    // IMPORTANT: csCtx.segment is deliberately NEVER initialized by the engine (PlayState memory is recycled),
    // and wrong warps depend on the engine consuming that stale value -- so it must not be sanitized at the
    // source. We only dereference it here while the cutscene system is actively running it (a real writer set
    // it); when idle we keep showing the last resolved name if the pointer hasn't changed, and refuse to read
    // through values we never saw live (could be recycled garbage).
    { "Cutscene Name",      "csCtx.segment (resolved)",             "CS:",     TYPE_STRING, true, []() -> void* {
        char* seg = (char*)gPlayState->csCtx.segment;
        if (seg == NULL) {
            strcpy(sCsNameBuf, "(none)");
        } else if (gPlayState->csCtx.state != CS_STATE_IDLE) {
            if (ResourceMgr_OTRSigCheck(seg)) {
                const char* slash = strrchr(seg, '/');
                const char* nm = (slash != NULL) ? slash + 1 : seg;
                strncpy(sCsNameBuf, nm, sizeof(sCsNameBuf) - 1);
                sCsNameBuf[sizeof(sCsNameBuf) - 1] = '\0';
            } else {
                strcpy(sCsNameBuf, "(scene/non-OTR)");
            }
            sCsLastKnownSeg = seg;
        } else if (seg != sCsLastKnownSeg) {
            strcpy(sCsNameBuf, "(stale/unverified)"); // never seen live (e.g. wrong-warp leftover) -- don't deref
        }
        // else: idle but matching the last known pointer (watched live, or planted by the injector below)
        // -> sCsNameBuf still holds its name
        return (void*)sCsNameBuf;
    }, WHITE },
    // Blue warp (Door_Warp1). The live actor's counting timer is the one to watch: the warp fires when it
    // passes sWarpTimerTarget with nextCutsceneIndex == 0xFFEF. The numeric readers dereference the returned
    // pointer unconditionally, so this resolves to a static that reads 0 when no blue warp is loaded rather
    // than ever handing back NULL.
    { "Blue Warp Timer",    "DoorWarp1->warpTimer",                 "BWT:",    TYPE_U16,   true,  []() -> void* {
        static u16 timer;
        timer = 0;
        for (Actor* actor = gPlayState->actorCtx.actorLists[ACTORCAT_ITEMACTION].head; actor != NULL;
             actor = actor->next) {
            if (actor->id == ACTOR_DOOR_WARP1) {
                timer = ((DoorWarp1*)actor)->warpTimer;
                break;
            }
        }
        return &timer;
    }, WHITE },
    { "Blue Warp Target",   "sWarpTimerTarget",                     "BWTGT:",  TYPE_S16,   false, []() -> void* { return &sWarpTimerTarget; },                          WHITE },
    // Camera facing. Read through the Camera_Get* accessors rather than the struct fields directly, because
    // those substitute the debug camera's direction while it is active -- so these stay truthful with debug
    // cam on. Each resolves to a static so a missing active camera reads 0 instead of faulting the reader.
    { "Camera Yaw",         "Camera_GetCamDirYaw(active)",          "CAMY:",   TYPE_S16,   true,  []() -> void* {
        static s16 yaw;
        Camera* cam = GET_ACTIVE_CAM(gPlayState);
        yaw = (cam != NULL) ? Camera_GetCamDirYaw(cam) : 0;
        return &yaw;
    }, WHITE },
    { "Camera Pitch",       "Camera_GetCamDirPitch(active)",        "CAMP:",   TYPE_S16,   true,  []() -> void* {
        static s16 pitch;
        Camera* cam = GET_ACTIVE_CAM(gPlayState);
        pitch = (cam != NULL) ? Camera_GetCamDirPitch(cam) : 0;
        return &pitch;
    }, WHITE },
    // The yaw movement is actually measured against: Player_ProcessControlStick does
    // sControlStickWorldYaw = Camera_GetInputDirYaw(GET_ACTIVE_CAM(play)) + sControlStickAngle.
    // It can differ from the facing yaw above (e.g. while the camera is still settling).
    { "Camera Input Yaw",   "Camera_GetInputDirYaw(active)",        "CAMIN:",  TYPE_S16,   true,  []() -> void* {
        static s16 yaw;
        Camera* cam = GET_ACTIVE_CAM(gPlayState);
        yaw = (cam != NULL) ? Camera_GetInputDirYaw(cam) : 0;
        return &yaw;
    }, WHITE },
    { "Link X",             "Player->actor.world.pos.x",            "X:",      TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.world.pos.x; }, WHITE },
    { "Link Y",             "Player->actor.world.pos.y",            "Y:",      TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.world.pos.y; }, WHITE },
    { "Link Z",             "Player->actor.world.pos.z",            "Z:",      TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.world.pos.z; }, WHITE },
    { "Link Yaw",           "Player->actor.world.rot.y",            "ROT:",    TYPE_S16,   true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.world.rot.y; }, WHITE },
    { "Link Model Rotation","Player->actor.shape.rot.y",            "MROT:",   TYPE_S16,   true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.shape.rot.y; }, WHITE },
    { "Aim Pitch (Up/Down)","Player->actor.focus.rot.x",            "AIMP:",   TYPE_S16,   true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.focus.rot.x; }, WHITE },
    { "Aim Yaw (Left/Right)","Player->actor.focus.rot.y",           "AIMY:",   TYPE_S16,   true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.focus.rot.y; }, WHITE },
    { "Link Velocity",      "Player->linearVelocity",               "V:",      TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->linearVelocity; },    WHITE },
    { "Link X Velocity",    "Player->actor.velocity.x",             "XV:",     TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.velocity.x; },  WHITE },
    { "Link Y Velocity",    "Player->actor.velocity.y",             "YV:",     TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.velocity.y; },  WHITE },
    { "Link Z Velocity",    "Player->actor.velocity.z",             "ZV:",     TYPE_FLOAT, true,  []() -> void* { return &GET_PLAYER(gPlayState)->actor.velocity.z; },  WHITE },
    { "Text ID",            "play->msgCtx.textId",                  "TEXTID:", TYPE_U16,   true,  []() -> void* { return &gPlayState->msgCtx.textId; },                 WHITE },
    { "Analog Stick X",     "play->state.input->cur.stick_x",       "AX:",     TYPE_S8,    true,  []() -> void* { return &gPlayState->state.input->cur.stick_x; },      WHITE },
    { "Analog Stick Y",     "play->state.input->cur.stick_y",       "AY:",     TYPE_S8,    true,  []() -> void* { return &gPlayState->state.input->cur.stick_y; },      WHITE },
    { "getItemID",          "Player->getItemId",                    "ITEM:",   TYPE_S16,   true,  []() -> void* { return &GET_PLAYER(gPlayState)->getItemId; },         WHITE },
    { "getItemEntry",       "Player->getItemEntry",                 "IE:",     TYPE_S16,   true,  []() -> void* { return &GET_PLAYER(gPlayState)->getItemEntry.itemId; }, WHITE },
    /* TODO: Find these (from GZ)
    "XZ Units Traveled (Camera based speed variable)" f32 0x801C9018
    "Movement Angle" x16 0x801DBB1C
    "Camera Angle" u16 0x801C907C
    "Time of Day" x16 0x8011AC8C
    "Global Frame Counter" s32 0x801C8DFC
    "Lit Deku Stick Timer" u16 0x801DBB40
    "Get Item Value" s8 0x801DB714
    "Last RNG Value" x32 0x80105A80
    "Last Item Button Pressed" u8 0x801DB430
    "Last Damage Value" x32 0x801DB7DC
    "Temp B Value" u8 0x8011C062
    "Framerate Divisor" u8 0x801C7861
    "Heads Up Display (HUD)" u16 0x8011C068
    "Analog Stick Angle" s16 0x803AA698
    "Deku Tree Warp Timer (Reload Room)" u16 0x801F0352
    "Dodongo's Cavern Warp Timer" u16 0x801E30B2
    "Jabu-Jabu Warp Timer" u16 0x802008B2
    "Forest Temple Warp Timer" u16 0x801EC5B2
    "Fire Temple Warp Timer" u16 0x801F3E42
    "Water Temple Warp Timer" u16 0x801F8762
    "Shadow Temple Warp Timer" u16 0x801F48A2
    "Spirit Temple Warp Timer" u16 0x801FD562
    "Deku Tree Warp Timer" u16 0x801F83A2
    */
};
// clang-format on

extern "C" void ValueViewer_Draw(GfxPrint* printer) {
    for (size_t i = 0; i < valueTable.size(); i++) {
        ValueTableElement& element = valueTable[i];
        if (!element.isActive || !element.isPrinted || (gPlayState == NULL && element.requiresPlayState))
            continue;
        GfxPrint_SetColor(printer, element.color.x * 255, element.color.y * 255, element.color.z * 255,
                          element.color.w * 255);
        GfxPrint_SetPos(printer, element.x, element.y);
        switch (element.type) {
            case TYPE_S8:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s0x%x" : "%s%d"), element.prefix.c_str(),
                                *(s8*)element.valueFn());
                break;
            case TYPE_U8:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s0x%x" : "%s%u"), element.prefix.c_str(),
                                *(u8*)element.valueFn());
                break;
            case TYPE_S16:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s0x%x" : "%s%d"), element.prefix.c_str(),
                                *(s16*)element.valueFn());
                break;
            case TYPE_U16:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s0x%x" : "%s%u"), element.prefix.c_str(),
                                *(u16*)element.valueFn());
                break;
            case TYPE_S32:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s0x%x" : "%s%d"), element.prefix.c_str(),
                                *(s32*)element.valueFn());
                break;
            case TYPE_U32:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s0x%x" : "%s%u"), element.prefix.c_str(),
                                *(u32*)element.valueFn());
                break;
            case TYPE_CHAR:
                GfxPrint_Printf(printer, "%s%c", element.prefix.c_str(), *(char*)element.valueFn());
                break;
            case TYPE_STRING:
                GfxPrint_Printf(printer, "%s%s", element.prefix.c_str(), (char*)element.valueFn());
                break;
            case TYPE_FLOAT:
                GfxPrint_Printf(printer, (element.typeFormat ? "%s%4.1f" : "%s%f"), element.prefix.c_str(),
                                *(float*)element.valueFn());
                break;
        }
    }
}

extern "C" void ValueViewer_SetupDraw() {
    OPEN_DISPS(gGameState->gfxCtx);

    Gfx* gfx;
    Gfx* polyOpa;
    GfxPrint printer;

    polyOpa = POLY_OPA_DISP;
    gfx = Graph_GfxPlusOne(polyOpa);
    gSPDisplayList(OVERLAY_DISP++, gfx);

    GfxPrint_Init(&printer);
    GfxPrint_Open(&printer, gfx);

    ValueViewer_Draw(&printer);

    gfx = GfxPrint_Close(&printer);
    GfxPrint_Destroy(&printer);

    gSPEndDisplayList(gfx++);
    Graph_BranchDlist(polyOpa, gfx);
    POLY_OPA_DISP = gfx;

    CLOSE_DISPS(gGameState->gfxCtx);
}

void RegisterValueViewerHooks() {
    COND_HOOK(OnGameFrameUpdate, CVAR_VALUE, []() { ValueViewer_SetupDraw(); });
}

static RegisterShipInitFunc initFunc(RegisterValueViewerHooks, { CVAR_NAME });

void ValueViewerWindow::DrawElement() {
    ImGui::BeginDisabled(CVarGetInteger(CVAR_SETTING("DisableChanges"), 0));
    UIWidgets::CVarCheckbox("Enable Printing", CVAR_NAME, UIWidgets::CheckboxOptions().Color(THEME_COLOR));

    // One-click toggle: print Link's position (X/Y/Z) and model rotation in a column on screen.
    static bool showPositional = false;
    UIWidgets::PushStyleCheckbox(THEME_COLOR);
    if (ImGui::Checkbox("Show positional values", &showPositional)) {
        // top -> down on screen: all at column x=3, rows starting at y=7
        const char* posNames[] = { "Link X", "Link Y", "Link Z", "Link Model Rotation" };
        uint32_t py = 7;
        for (const char* nm : posNames) {
            for (auto& el : valueTable) {
                if (std::string(el.name) == nm) {
                    el.isActive = showPositional;
                    el.isPrinted = showPositional;
                    if (showPositional) {
                        el.x = 3;
                        el.y = py;
                    }
                    break;
                }
            }
            py++;
        }
        if (showPositional) {
            CVarSetInteger(CVAR_NAME, 1); // make sure on-screen printing is on so they actually appear
            CVarSave();
        }
    }
    UIWidgets::PopStyleCheckbox();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Activates Link X/Y/Z and model rotation, printed at column 3 (rows 7+).");
    }

    // One-click toggle for the Farore's Wind / blue-warp wrong-warp setup. Ordered the way the trick fails, so
    // the first row that reads wrong is the thing to fix:
    //
    //   FWBT  0 = the FW button is live, 255 = dimmed by the boss-room restriction. A dimmed button makes
    //         C_BTN_ITEM hand back ITEM_NONE, so the press does nothing at all -- no animation, no error sfx.
    //         This is the row that looks identical to a missed frame, and it is usually the real cause.
    //   MSGM  msgMode. Non-zero (a textbox open) is one of the things that stops func_80083108 re-dimming,
    //         so it is what holds the window open once FW is up.
    //   PAUSE pause state, for counting the unpause frames the window is measured in.
    //   FWPT  respawn[TOP].data. > 0 takes the textbox path (what this trick wants); <= 0 casts instead.
    //   FWST  fw.set.
    //   NCUT  nextCutsceneIndex. 0xFFF1 once the blue warp arms, 0 if the event flag or a cutscene-skip
    //         enhancement ate it, 0xFFEF if the warp has not fired yet.
    //   CUTS  cutsceneIndex. >= 0xFFF0 also disables the re-dimmer (func_80083108's own gate).
    //   SETU  sceneSetupIndex. >= 4 disables it too.
    //   BWT/BWTGT, ENTR, MAGI round out the timing and the entrance the warp resolves against.
    static bool showFaroresWarp = false;
    UIWidgets::PushStyleCheckbox(THEME_COLOR);
    if (ImGui::Checkbox("Show Farore's Wind / wrong warp values", &showFaroresWarp)) {
        const char* fwNames[] = {
            "FW Button Status", "Message Mode",   "Pause State",      "FW Warp Point",
            "FW Set",           "FW Entrance",      "Next Cutscene ID", "Cutscene ID",
            "Scene Setup Index","Anim Update Rate",
            "Blue Warp Timer",  "Blue Warp Target", "Entrance ID",    "Magic",
        };
        uint32_t fy = 7;
        for (const char* nm : fwNames) {
            for (auto& el : valueTable) {
                if (std::string(el.name) == nm) {
                    el.isActive = showFaroresWarp;
                    el.isPrinted = showFaroresWarp;
                    if (showFaroresWarp) {
                        el.x = 25; // right of the positional column so both can be up at once
                        el.y = fy;
                    }
                    break;
                }
            }
            fy++;
        }
        if (showFaroresWarp) {
            CVarSetInteger(CVAR_NAME, 1); // on-screen printing must be on for these to appear
            CVarSave();
        }
    }
    UIWidgets::PopStyleCheckbox();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Activates the 12 values behind the FW blue-warp setup (button restriction, message "
                          "mode, pause state, FW point, cutscene indices, warp timer), printed at column 25 "
                          "(rows 7+). Read top-down: the first row that looks wrong is the cause.");
    }

    // --- Cutscene pointer injection (wrong-warp research) ---
    // Sets the "last watched cutscene" state exactly as if the selected cutscene had just been watched:
    // csCtx.segment holds its pointer and the CS name row shows it. NOTHING PLAYS -- this only writes the
    // field the game's own actor cutscenes write. The engine consumes it later through its normal
    // entrance-cutscene path when cutsceneIndex >= 0xFFF0 (console: cs_index FFF3 then entrance/warp) --
    // the same consumption a real wrong-warp leftover gets.
    // Scene-EMBEDDED cutscenes aren't named assets and can't be listed here; capture those from a donor
    // scene with the cs_capture / cs_plant console commands instead.
    if (ImGui::CollapsingHeader("Cutscene Pointer Injection")) {
        static int selectedCs = 0;
        auto csLabel = [](const char* path) -> const char* {
            const char* slash = strrchr(path, '/');
            return slash != NULL ? slash + 1 : path;
        };

        UIWidgets::PushStyleCombobox(THEME_COLOR);
        ImGui::SetNextItemWidth(320.0f);
        if (ImGui::BeginCombo("##csInjectSelect", csLabel(kInjectableCutscenePaths[selectedCs]))) {
            for (int i = 0; i < kNumInjectableCutscenes; i++) {
                if (ImGui::Selectable(csLabel(kInjectableCutscenePaths[i]), i == selectedCs)) {
                    selectedCs = i;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", kInjectableCutscenePaths[i]);
                }
            }
            ImGui::EndCombo();
        }
        UIWidgets::PopStyleCombobox();
        ImGui::SameLine();
        ImGui::BeginDisabled(gPlayState == NULL);
        if (ImGui::Button("Inject Cutscene Pointer")) {
            // Marks it as the last watched cutscene so the CS name row names it immediately -- the state is
            // now indistinguishable from having just watched it. Nothing is played or triggered.
            CutsceneInjector_Plant(kInjectableCutscenePaths[selectedCs]);
        }
        ImGui::EndDisabled();
        if (gPlayState != NULL) {
            const bool planted = gPlayState->csCtx.segment == (void*)kInjectableCutscenePaths[selectedCs];
            ImGui::TextDisabled("csCtx.segment = %p%s", gPlayState->csCtx.segment,
                                planted ? "  (planted as last watched -- nothing plays)" : "");
        } else {
            ImGui::TextDisabled("Enter the game to inject.");
        }
    }

    ImGui::BeginGroup();
    static int selectedElement = -1;
    std::string selectedElementText = (selectedElement == -1) ? "Select a value"
                                                              : (std::string(valueTable[selectedElement].name) + " (" +
                                                                 std::string(valueTable[selectedElement].path) + ")");
    UIWidgets::PushStyleCombobox(THEME_COLOR);
    if (ImGui::BeginCombo("##valueViewerElement", selectedElementText.c_str())) {
        for (size_t i = 0; i < valueTable.size(); i++) {
            if (valueTable[i].isActive)
                continue;
            bool isSelected = (selectedElement == i);
            std::string elementText = (std::string(valueTable[i].name) + " (" + std::string(valueTable[i].path) + ")");
            if (ImGui::Selectable(elementText.c_str(), isSelected)) {
                selectedElement = i;
            }
            if (isSelected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    UIWidgets::PopStyleCombobox();
    ImGui::SameLine();
    UIWidgets::PushStyleButton(THEME_COLOR);
    if (selectedElement != -1 && ImGui::Button("+")) {
        valueTable[selectedElement].isActive = true;
        selectedElement = -1;
    }
    UIWidgets::PopStyleButton();
    ImGui::EndGroup();

    for (size_t i = 0; i < valueTable.size(); i++) {
        ValueTableElement& element = valueTable[i];
        if (!element.isActive || (gPlayState == NULL && element.requiresPlayState))
            continue;
        UIWidgets::PushStyleButton(THEME_COLOR);
        UIWidgets::PushStyleCheckbox(THEME_COLOR);
        ImGui::AlignTextToFramePadding();
        if (ImGui::Button((ICON_FA_TIMES + std::string("##") + std::string(element.name)).c_str())) {
            element.isActive = false;
            element.isPrinted = false;
        }
        UIWidgets::PopStyleCheckbox();
        UIWidgets::PopStyleButton();
        ImGui::SameLine();
        ImGui::Text("%s:", element.name);
        ImGui::SameLine();
        switch (element.type) {
            case TYPE_S8:
                ImGui::Text(element.typeFormat ? "0x%x" : "%d", *(s8*)element.valueFn());
                break;
            case TYPE_U8:
                ImGui::Text(element.typeFormat ? "0x%x" : "%u", *(u8*)element.valueFn());
                break;
            case TYPE_S16:
                ImGui::Text(element.typeFormat ? "0x%x" : "%d", *(s16*)element.valueFn());
                break;
            case TYPE_U16:
                ImGui::Text(element.typeFormat ? "0x%x" : "%u", *(u16*)element.valueFn());
                break;
            case TYPE_S32:
                ImGui::Text(element.typeFormat ? "0x%x" : "%d", *(s32*)element.valueFn());
                break;
            case TYPE_U32:
                ImGui::Text(element.typeFormat ? "0x%x" : "%u", *(u32*)element.valueFn());
                break;
            case TYPE_CHAR:
                ImGui::Text("%c", *(char*)element.valueFn());
                break;
            case TYPE_STRING:
                ImGui::Text("%s", (char*)element.valueFn());
                break;
            case TYPE_FLOAT:
                ImGui::Text(element.typeFormat ? "%4.1f" : "%f", *(float*)element.valueFn());
                break;
        }
        ImGui::SameLine();
        UIWidgets::PushStyleCheckbox(THEME_COLOR);
        if (element.type <= TYPE_U32) {
            ImGui::Checkbox(("Hex##" + std::string(element.name)).c_str(), &element.typeFormat);
            ImGui::SameLine();
        } else if (element.type == TYPE_FLOAT) {
            ImGui::Checkbox(("Trim##" + std::string(element.name)).c_str(), &element.typeFormat);
            ImGui::SameLine();
        }
        UIWidgets::PopStyleCheckbox();

        ImGui::BeginGroup();
        if (CVarGetInteger(CVAR_DEVELOPER_TOOLS("ValueViewerEnablePrinting"), 0)) {
            UIWidgets::PushStyleCheckbox(THEME_COLOR);
            ImGui::Checkbox(("Print##" + std::string(element.name)).c_str(), &element.isPrinted);
            UIWidgets::PopStyleCheckbox();
            if (element.isPrinted) {
                char* prefix = (char*)element.prefix.c_str();
                ImGui::SameLine();
                ImGui::SetNextItemWidth(80.0f);
                UIWidgets::PushStyleInput(THEME_COLOR);
                if (ImGui::InputText(("Prefix##" + std::string(element.name)).c_str(), prefix, 10)) {
                    element.prefix = prefix;
                }
                UIWidgets::PopStyleInput();
                ImGui::SameLine();
                ImGui::ColorEdit3(("##color" + std::string(element.name)).c_str(), (float*)&element.color,
                                  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                ImGui::SameLine();
                UIWidgets::PushStyleCheckbox(THEME_COLOR);
                if (ImGui::Button(("Position##" + std::string(element.name)).c_str())) {
                    ImGui::OpenPopup(("Position Picker##" + std::string(element.name)).c_str());
                }
                UIWidgets::PopStyleCheckbox();
                if (ImGui::BeginPopup(("Position Picker##" + std::string(element.name)).c_str())) {
                    ImGui::DragInt("X", (int*)&element.x, 1.0f, 0, 44);
                    ImGui::DragInt("Y", (int*)&element.y, 1.0f, 0, 29);
                    ImGui::EndPopup();
                }
            }
        }
        ImGui::EndGroup();
    }
    ImGui::EndDisabled();
}

void ValueViewerWindow::InitElement() {
}
