#include "SohMenu.h"
#include "SohGui.hpp"
#include "soh/Enhancements/controls/ControllerMemory.h"

extern "C" {
extern PlayState* gPlayState;
}

// SOH [ClipLab] Experimental menu tab: in-development research tooling. Entries here are expected
// to be rough, verbose, and subject to change; graduate them to Dev Tools once they stabilize.

namespace SohGui {

extern std::shared_ptr<SohMenu> mSohMenu;
using namespace UIWidgets;

void SohMenu::AddMenuExperimental() {
    AddMenuEntry("Experimental", CVAR_SETTING("Menu.ExperimentalSidebarSection"));

    AddSidebarEntry("Experimental", "Clip Lab", 1);
    WidgetPath path = { "Experimental", "Clip Lab", SECTION_COLUMN_1 };

    AddWidget(path,
              "Clip Lab is a wall-clip research toolbox: it scans the loaded scene's collision for gaps "
              "(open edges, cracks, T-junction seams, entity-ignored polys), fuzzes walls with the game's "
              "own line tests, sweeps clip attempts across yaw/speed/position grids (headless ghost or "
              "savestate-driven live trials on the real Link), and captures per-frame wall-resolution "
              "telemetry with an auto-pause on near-clips.",
              WIDGET_TEXT);

    AddWidget(path, "Enable Clip Lab", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"))
        .Options(CheckboxOptions().Tooltip(
            "Master switch for the Clip Lab engines (scans, probes, sweeps, telemetry). The window "
            "below configures everything; nothing runs while this is off."));

    AddWidget(path, "Popout Clip Lab", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("ClipLab"))
        .WindowName("Clip Lab")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Opens the Clip Lab window."));

    AddWidget(path, "In-World Overlay", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("ClipLab.OverlayEnabled"))
        .Options(CheckboxOptions().DefaultValue(true).Tooltip(
            "Draws Clip Lab's findings in the world: gap edges/cracks, probe leaks, sweep "
            "trajectories, the marked wall, goal box, and telemetry arrows. Per-element toggles "
            "live in the window's Overlay tab."))
        .PreFunc([](WidgetInfo& info) {
            info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), 0);
        });

    AddWidget(path, "Workflow", WIDGET_SEPARATOR_TEXT).PreFunc([](WidgetInfo& info) {
        info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), 0);
    });
    AddWidget(path,
              "Typical flow: (1) Gap Atlas scan to find candidate spots, (2) teleport to one and mark "
              "the wall, (3) ghost-sweep a wide yaw/speed grid, (4) live-sweep only the cells the ghost "
              "passed, (5) replay a clipping cell and frame-step it with Telemetry capture on.",
              WIDGET_TEXT)
        .PreFunc([](WidgetInfo& info) {
            info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), 0);
        });

    // Controller Memory: remembers which pads were actually used and auto-unchecks the rest of
    // port 1's pads next session (the input editor's checkboxes are otherwise in-memory only).
    AddSidebarEntry("Experimental", "Controller Memory", 1);
    WidgetPath cmPath = { "Experimental", "Controller Memory", SECTION_COLUMN_1 };

    AddWidget(cmPath, "Remember last used controllers", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_SETTING("ControllerMemory.Enabled"))
        .Options(CheckboxOptions().DefaultValue(true).Tooltip(
            "Tracks which gamepads actually produce input (by device name) and, on the next "
            "session, automatically unchecks every port-1 pad that saw no use last time - so a "
            "plugged-in wheel or spare pad can't drift Link again. Pads you re-check in the "
            "input editor stay enabled for the session, and using a pad always re-earns its "
            "checkbox for next time. Identical models share a name and are treated as one pad."));

    // Ground Clip Finder (float32 plane-distance precision clips)
    AddSidebarEntry("Experimental", "Ground Clip Finder", 1);
    WidgetPath gcPath = { "Experimental", "Ground Clip Finder", SECTION_COLUMN_1 };
    AddWidget(gcPath,
              "Highlights floor/slope positions where OoT's float32 plane-distance test rounds negative on the "
              "surface -- the precision flaw behind ground/height clips. Computed with the engine's own "
              "arithmetic, so the map is exact for this build (the flaw is live on PC; patched on Switch/WiiU).",
              WIDGET_TEXT);
    AddWidget(gcPath, "Enable Ground Clip Finder", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("GroundClip.Enabled"))
        .Options(CheckboxOptions().Tooltip("Master switch for the scan + in-world heatmap."));
    AddWidget(gcPath, "Popout Ground Clip Finder", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("GroundClip"))
        .WindowName("Ground Clip Finder")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Opens the Ground Clip Finder window."));

    AddWidget(cmPath, "Controller Memory Status", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            std::string lastUsed = ControllerMemory::GetLastUsed();
            std::string lastSession = ControllerMemory::GetLastSessionList();
            std::string thisSession = ControllerMemory::GetThisSessionList();
            ImGui::Text("Last used pad: %s", lastUsed.empty() ? "(none yet)" : lastUsed.c_str());
            ImGui::Text("Used last session: %s", lastSession.empty() ? "(none recorded)" : lastSession.c_str());
            ImGui::Text("Used this session: %s", thisSession.empty() ? "(none yet)" : thisSession.c_str());
            if (ImGui::Button("Forget remembered controllers")) {
                ControllerMemory::Forget();
            }
            UIWidgets::Tooltip("Clears the stored memory. Current checkbox states in the input editor are\n"
                               "left alone; nothing gets auto-unchecked until new usage is recorded.");
        })
        .HideInSearch(true);
}

} // namespace SohGui
