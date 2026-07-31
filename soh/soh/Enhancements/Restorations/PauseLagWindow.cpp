#include <libultraship/libultraship.h>
#include "soh/Enhancements/game-interactor/GameInteractor_Hooks.h"
#include "soh/ShipInit.hpp"

extern "C" {
#include "variables.h"
extern PlayState* gPlayState;
}

#define CVAR_PAUSE_LAG_NAME CVAR_ENHANCEMENT("PauseLagWindow")
#define CVAR_PAUSE_LAG_DEFAULT 0
#define CVAR_PAUSE_LAG_VALUE CVarGetInteger(CVAR_PAUSE_LAG_NAME, CVAR_PAUSE_LAG_DEFAULT)

static u16 pauseOpenTimer = 0;

// Holds the pause-open sequence at the frozen pre-menu frame (after the letterbox has closed, before the
// pause background is captured) for extra frames. Hardware releases spend real frames here loading the
// pause menu -- and Wii VC spends a different amount than N64 -- while SoH opens instantly. Together with
// the unpause-side "Pause Buffer Input Window", this lets the full pause/unpause cycle be tuned to match a
// reference platform's timing for competitive parity. Inputs during the window do nothing, as on hardware
// (the menu isn't up yet), and the window cannot be cancelled.
void RegisterPauseLagWindow() {
    COND_VB_SHOULD(VB_KALEIDO_PAUSE_OPEN, CVAR_PAUSE_LAG_VALUE, {
        // Same counting convention as the unpause window: the state is held while timer < N, so a value of
        // N makes this step of the pause-open last N frames instead of vanilla's 1.
        pauseOpenTimer++;
        if (pauseOpenTimer < CVAR_PAUSE_LAG_VALUE) {
            *should = false;
        }
    });

    COND_HOOK(OnGameStateMainStart, CVAR_PAUSE_LAG_VALUE, []() {
        if (gPlayState == NULL) {
            return;
        }

        // Unpaused -> rewind the window for the next pause cycle
        if (gPlayState->pauseCtx.state == 0) {
            pauseOpenTimer = 0;
        }
    });
}

static RegisterShipInitFunc initFunc(RegisterPauseLagWindow, { CVAR_PAUSE_LAG_NAME });
