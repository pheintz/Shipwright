#include "frameTrace.h"

#include <libultraship/libultraship.h>
#include <libultraship/bridge.h>
#include <spdlog/spdlog.h>

#include <fstream>
#include <filesystem>

#include "soh/cvar_prefixes.h"

extern "C" {
#include <z64.h>
#include "variables.h"
#include "functions.h"
#include "macros.h"
extern PlayState* gPlayState;
}

#define CVAR_FRAME_TRACE_ENABLED CVAR_DEVELOPER_TOOLS("FrameTrace.Enabled")

namespace {

std::ofstream sFile;
uint32_t sPrevGameplayFrames = 0;
uint64_t sHostFrame = 0;
bool sHavePrev = false;

std::filesystem::path TracePath() {
    return std::filesystem::path(Ship::Context::GetPathRelativeToAppDirectory("frame_trace.csv"));
}

void Open() {
    const auto path = TracePath();
    sFile.open(path, std::ios::out | std::ios::trunc);
    if (!sFile) {
        SPDLOG_ERROR("[FrameTrace] Could not open {} for writing", path.string());
        return;
    }
    // `ticked` is the column that matters most: 1 = game logic ran this host frame, 0 = frozen (pause menu,
    // frame-stepper). Input columns still update on frozen frames, which is how an input can be consumed by a
    // frame the player never sees.
    sFile << "host,ticked,gameplayFrames,pauseState,"
             "curBtn,pressBtn,stickX,stickY,relX,relY,"
             "stickMag,stickAngle,stickDir,"
             "posX,posY,posZ,linVel,velY,shapeYaw,playerYaw,"
             "actionFunc,stateFlags1,stateFlags2,stateFlags3\n";
    sHostFrame = 0;
    sHavePrev = false;
    SPDLOG_INFO("[FrameTrace] Recording to {}", path.string());
}

void Close() {
    if (sFile.is_open()) {
        sFile.flush();
        sFile.close();
        SPDLOG_INFO("[FrameTrace] Stopped ({} host frames)", (uint64_t)sHostFrame);
    }
}

} // namespace

extern "C" void FrameTrace_PostFrame(void) {
    const bool enabled = CVarGetInteger(CVAR_FRAME_TRACE_ENABLED, 0) != 0;

    if (!enabled) {
        Close();
        return;
    }
    if (gPlayState == nullptr) {
        return; // outside gameplay there is nothing meaningful to sample
    }
    if (!sFile.is_open()) {
        Open();
        if (!sFile.is_open()) {
            return;
        }
    }

    Player* player = GET_PLAYER(gPlayState);
    if (player == nullptr) {
        return;
    }

    // state.input[0] is what the update consumed this frame: already drained from the pad accumulator and,
    // when the pause-buffer enhancement is active, already carrying its injected press bits.
    const Input* input = &gPlayState->state.input[0];

    const uint32_t frames = gPlayState->gameplayFrames;
    const int ticked = (!sHavePrev || frames != sPrevGameplayFrames) ? 1 : 0;
    sPrevGameplayFrames = frames;
    sHavePrev = true;

    const int stickDir = player->controlStickDirections[player->controlStickDataIndex];

    sFile << sHostFrame++ << ',' << ticked << ',' << frames << ',' << gPlayState->pauseCtx.state << ','
          << "0x" << std::hex << input->cur.button << ",0x" << input->press.button << std::dec << ','
          << (int)input->cur.stick_x << ',' << (int)input->cur.stick_y << ','
          << (int)input->rel.stick_x << ',' << (int)input->rel.stick_y << ','
          << Player_GetControlStickMagnitude() << ',' << Player_GetControlStickAngle() << ',' << stickDir << ','
          << player->actor.world.pos.x << ',' << player->actor.world.pos.y << ',' << player->actor.world.pos.z << ','
          << player->linearVelocity << ',' << player->actor.velocity.y << ','
          << player->actor.shape.rot.y << ',' << player->yaw << ','
          << "0x" << std::hex << (uintptr_t)player->actionFunc << ",0x" << player->stateFlags1 << ",0x"
          << player->stateFlags2 << ",0x" << player->stateFlags3 << std::dec << '\n';

    // Flushed every row: a trace is worthless if the interesting frames are still sitting in a buffer when
    // the game is closed or crashes.
    sFile.flush();
}
