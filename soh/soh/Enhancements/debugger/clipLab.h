#pragma once

// SOH [ClipLab] Experimental clip-research toolbox: terrain gap scanner, engine-truth probes,
// ghost/live clip sweeps, and player wall-resolution telemetry. See clipLab.cpp.
//
// C hooks (declared extern at their call sites, following the SaveAnywhereMacro precedent):
//  - ClipLab_PostFrame(void): graph.c end-of-frame safe point (next to ProcessSaveStateRequests).
//    Runs every host frame, even while the frame stepper is paused. Drives all ClipLab engines.
//  - ClipLab_OnEntityWallCheck(...): z_bgcheck.c telemetry tap at the end of
//    BgCheck_EntitySphVsWallImpl, guarded there by gClipLabWallTapEnabled.

#ifdef __cplusplus
#include <libultraship/libultraship.h>

class ClipLabWindow final : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void InitElement() override;
    void DrawElement() override;
    void UpdateElement() override{};
};
#endif
