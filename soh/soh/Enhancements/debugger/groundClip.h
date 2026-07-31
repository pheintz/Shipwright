#pragma once

// SOH [GroundClipFinder] Highlights floor/slope positions where OoT's float32 plane-distance test
// rounds negative on the surface -- the precision flaw behind ground/height clips. See groundClip.cpp.

#ifdef __cplusplus
#include <libultraship/libultraship.h>

class GroundClipWindow final : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void InitElement() override;
    void DrawElement() override;
    void UpdateElement() override{};
};

extern "C" {
#endif

// Called from graph.c at the end-of-frame safe point. Drives the budgeted scene scan.
void GroundClip_PostFrame(void);

#ifdef __cplusplus
}
#endif
