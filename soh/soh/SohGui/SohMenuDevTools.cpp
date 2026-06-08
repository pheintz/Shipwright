#include "SohMenu.h"
#include "SohGui.hpp"
#include "soh/Enhancements/SaveAnywhere.h"
#include "soh/Enhancements/SaveAnywhereMacro.h"

extern "C" {
extern PlayState* gPlayState;
}

void WarpPointsWidget(WidgetInfo& info);

namespace SohGui {

extern std::shared_ptr<SohMenu> mSohMenu;
using namespace UIWidgets;

static const std::map<int32_t, const char*> logLevels = {
    { DEBUG_LOG_TRACE, "Trace" }, { DEBUG_LOG_DEBUG, "Debug" }, { DEBUG_LOG_INFO, "Info" },
    { DEBUG_LOG_WARN, "Warn" },   { DEBUG_LOG_ERROR, "Error" }, { DEBUG_LOG_CRITICAL, "Critical" },
    { DEBUG_LOG_OFF, "Off" },
};

#ifdef _DEBUG
DebugLogOption defaultLogLevel = DEBUG_LOG_TRACE;
#else
DebugLogOption defaultLogLevel = DEBUG_LOG_INFO;
#endif

static const std::map<int32_t, const char*> debugSaveFileModes = {
    { 0, "Off" },
    { 1, "Vanilla" },
    { 2, "Maxed" },
};

void SohMenu::AddMenuDevTools() {
    // Add Dev Tools Menu
    AddMenuEntry("Dev Tools", CVAR_SETTING("Menu.DevToolsSidebarSection"));

    // General
    AddSidebarEntry("Dev Tools", "General", 3);
    WidgetPath path = { "Dev Tools", "General", SECTION_COLUMN_1 };

    AddWidget(path, "Popout Menu", WIDGET_CVAR_CHECKBOX)
        .CVar("gSettings.Menu.Popout")
        .Options(CheckboxOptions().Tooltip("Changes the menu display from overlay to windowed."));
    AddWidget(path, "Debug Mode", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("DebugEnabled"))
        .Options(
            CheckboxOptions().Tooltip("Enables Debug Mode, allowing you to select maps with L + R + Z, noclip "
                                      "with L + D-pad Right, and open the debug menu with L on the pause screen."));
    AddWidget(path, "Map Select Button Combination:", WIDGET_CVAR_BTN_SELECTOR)
        .CVar("gDeveloperTools.MapSelectBtn")
        .Options(BtnSelectorOptions().DefaultValue(BTN_R | BTN_L | BTN_Z))
        .PreFunc([](WidgetInfo& info) { info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("DebugEnabled"), 0); });
    AddWidget(path, "No Clip Button Combination:", WIDGET_CVAR_BTN_SELECTOR)
        .CVar("gDeveloperTools.NoClipBtn")
        .PreFunc([](WidgetInfo& info) { info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("DebugEnabled"), 0); })
        .Options(BtnSelectorOptions().DefaultValue(BTN_L | BTN_DRIGHT));
    AddWidget(path, "OoT Registry Editor", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("RegEditEnabled"))
        .PreFunc([](WidgetInfo& info) { info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("DebugEnabled"), 0); })
        .Options(CheckboxOptions().Tooltip("Enables the registry editor."));
    AddWidget(path, "Debug Save File Mode", WIDGET_CVAR_COMBOBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("DebugSaveFileMode"))
        .PreFunc([](WidgetInfo& info) { info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("DebugEnabled"), 0); })
        .Options(ComboboxOptions()
                     .Tooltip("Changes the behavior of debug file select creation (creating a save file on slot 1 "
                              "with debug mode on):\n"
                              "- Off: The debug save file will be a normal savefile.\n"
                              "- Vanilla: The debug save file will be the debug save file from the original game.\n"
                              "- Maxed: The debug save file will be a save file with all of the items & upgrades.")
                     .ComboMap(debugSaveFileModes)
                     .DefaultIndex(1));
    AddWidget(path, "OoT Skulltula Debug", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("SkulltulaDebugEnabled"))
        .PreFunc([](WidgetInfo& info) { info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("DebugEnabled"), 0); })
        .Options(CheckboxOptions().Tooltip("Enables Skulltula Debug, when moving the cursor in the menu above various "
                                           "map icons (boss key, compass, map screen locations, etc.) will set the GS "
                                           "bits in that area.\nUSE WITH CAUTION AS IT DOES NOT UPDATE THE GS COUNT!"));
    AddWidget(path, "Resource logging", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("ResourceLogging"))
        .Options(CheckboxOptions().Tooltip("Logs some resources as XML when they're loaded in binary format."));

    AddWidget(path, "Frame Advance", WIDGET_CHECKBOX)
        .Options(CheckboxOptions().Tooltip(
            "This allows you to advance through the game one frame at a time on command. "
            "To advance a frame, hold Z and tap R on the second controller. Holding Z "
            "and R will advance a frame every half second. You can also use the buttons below."))
        .PreFunc([](WidgetInfo& info) {
            info.isHidden = mSohMenu->disabledMap.at(DISABLE_FOR_NULL_PLAY_STATE).active ||
                            mSohMenu->disabledMap.at(DISABLE_FOR_DEBUG_MODE_OFF).active;
            if (gPlayState != nullptr) {
                info.valuePointer = (bool*)&gPlayState->frameAdvCtx.enabled;
            } else {
                info.valuePointer = (bool*)nullptr;
            }
        });
    AddWidget(path, "Advance 1", WIDGET_BUTTON)
        .Options(ButtonOptions().Tooltip("Advance 1 frame.").Size(Sizes::Inline))
        .Callback([](WidgetInfo& info) { CVarSetInteger(CVAR_DEVELOPER_TOOLS("FrameAdvanceTick"), 1); })
        .PreFunc([](WidgetInfo& info) {
            info.isHidden = mSohMenu->disabledMap.at(DISABLE_FOR_FRAME_ADVANCE_OFF).active ||
                            mSohMenu->disabledMap.at(DISABLE_FOR_DEBUG_MODE_OFF).active;
        });
    AddWidget(path, "Advance (Hold)", WIDGET_BUTTON)
        .Options(ButtonOptions().Tooltip("Advance frames while the button is held.").Size(Sizes::Inline))
        .PreFunc([](WidgetInfo& info) {
            info.isHidden = mSohMenu->disabledMap.at(DISABLE_FOR_FRAME_ADVANCE_OFF).active ||
                            mSohMenu->disabledMap.at(DISABLE_FOR_DEBUG_MODE_OFF).active;
        })
        .PostFunc([](WidgetInfo& info) {
            if (ImGui::IsItemActive()) {
                CVarSetInteger(CVAR_DEVELOPER_TOOLS("FrameAdvanceTick"), 1);
            }
        })
        .SameLine(true);
    AddWidget(path, "Log Level", WIDGET_CVAR_COMBOBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("LogLevel"))
        .Options(ComboboxOptions()
                     .Tooltip("The log level determines which messages are printed to the console."
                              " This does not affect the log file output")
                     .ComboMap(logLevels)
                     .DefaultIndex(defaultLogLevel))
        .Callback([](WidgetInfo& info) {
            Ship::Context::GetInstance()->GetLogger()->set_level(
                (spdlog::level::level_enum)CVarGetInteger(CVAR_DEVELOPER_TOOLS("LogLevel"), defaultLogLevel));
        });

    path.column = SECTION_COLUMN_2;
    AddWidget(path, "Warping", WIDGET_SEPARATOR_TEXT);
    AddWidget(path, "Better Debug Warp Screen", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("BetterDebugWarpScreen"))
        .Options(CheckboxOptions()
                     .Tooltip("Optimized Debug Warp Screen, with the added ability to chose entrances and time of day.")
                     .DefaultValue(true));
    AddWidget(path, "Debug Warp Screen Translation", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("DebugWarpScreenTranslation"))
        .Options(CheckboxOptions()
                     .Tooltip("Translate the Debug Warp Screen based on the game language.")
                     .DefaultValue(true));
    AddWidget(path, "Warp Points", WIDGET_CUSTOM).CustomFunction(WarpPointsWidget).HideInSearch(true);

    // Stats
    path.sidebarName = "Stats";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Popout Stats Window", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("SohStats"))
        .RaceDisable(false)
        .WindowName("Stats##Soh")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Stats Window."));

    // Console
    path.sidebarName = "Console";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Popout Console", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("SohConsole"))
        .WindowName("Console##SoH")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Console Window."));

    // Save Editor
    path.sidebarName = "Save Editor";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Popout Save Editor", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("SaveEditor"))
        .WindowName("Save Editor")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Save Editor Window."));

    // Hook Debugger
    path.sidebarName = "Hook Debugger";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Popout Hook Debugger", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("HookDebugger"))
        .WindowName("Hook Debugger")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Hook Debugger Window."));

    // Collision Viewer
    path.sidebarName = "Collision Viewer";
    AddSidebarEntry("Dev Tools", path.sidebarName, 2);
    AddWidget(path, "Popout Collision Viewer", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("CollisionViewer"))
        .WindowName("Collision Viewer")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Collision Viewer Window."));

    // Actor Viewer
    path.sidebarName = "Actor Viewer";
    AddSidebarEntry("Dev Tools", path.sidebarName, 2);
    AddWidget(path, "Popout Actor Viewer", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("ActorViewer"))
        .WindowName("Actor Viewer")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Actor Viewer Window."));

    // Display List Viewer
    path.sidebarName = "DList Viewer";
    AddSidebarEntry("Dev Tools", path.sidebarName, 2);
    AddWidget(path, "Popout Display List Viewer", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("DisplayListViewer"))
        .WindowName("Display List Viewer")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Display List Viewer Window."));

    // Value Viewer
    path.sidebarName = "Value Viewer";
    AddSidebarEntry("Dev Tools", path.sidebarName, 2);
    AddWidget(path, "Popout Value Viewer", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("ValueViewer"))
        .WindowName("Value Viewer")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Value Viewer Window."));

    // Message Viewer
    path.sidebarName = "Message Viewer";
    AddSidebarEntry("Dev Tools", path.sidebarName, 2);
    AddWidget(path, "Popout Message Viewer", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("MessageViewer"))
        .WindowName("Message Viewer")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Message Viewer Window."));

    // Gfx Debugger
    path.sidebarName = "Gfx Debugger";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Popout Gfx Debugger", WIDGET_WINDOW_BUTTON)
        .CVar(CVAR_WINDOW("SohGfxDebugger"))
        .WindowName("GfxDebugger##SoH")
        .HideInSearch(true)
        .Options(WindowButtonOptions().Tooltip("Enables the separate Gfx Debugger Window."));

    // Save Anywhere (persistable, save-file-safe savewarp states)
    path.sidebarName = "Save Anywhere";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Save Anywhere", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            static char nameBuf[64] = "";
            static std::string selectedFile;
            static std::vector<SohSaveAnywhere::SlotInfo> slots;
            static bool needsRefresh = true;

            if (needsRefresh) {
                slots = SohSaveAnywhere::List();
                needsRefresh = false;
            }

            const bool inGame = (gPlayState != nullptr);

            ImGui::TextWrapped("Persistable save points that reload the scene and warp you to a stored spot. "
                               "Loading one enters Practice Mode and never writes your real save file.");
            ImGui::Separator();

            if (SohSaveAnywhere::IsPracticeMode()) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.7f, 0.2f, 1.0f));
                ImGui::TextWrapped("PRACTICE MODE ACTIVE - real saving is disabled. Load a real file to resume saving.");
                ImGui::PopStyleColor();
                ImGui::Separator();
            }

            // Save the current spot
            ImGui::SetNextItemWidth(220.0f);
            ImGui::InputText("##SaveAnywhereName", nameBuf, sizeof(nameBuf));
            ImGui::SameLine();
            ImGui::BeginDisabled(!inGame || nameBuf[0] == '\0');
            if (ImGui::Button("Save Current Spot")) {
                if (SohSaveAnywhere::Save(nameBuf)) {
                    nameBuf[0] = '\0';
                    needsRefresh = true;
                }
            }
            ImGui::EndDisabled();
            if (!inGame) {
                ImGui::SameLine();
                ImGui::TextDisabled("(enter the game to save)");
            }

            ImGui::Separator();
            ImGui::Text("Saved spots (%d):", (int)slots.size());
            ImGui::SameLine();
            if (ImGui::Button("Refresh")) {
                needsRefresh = true;
            }

            ImGui::BeginChild("##SaveAnywhereList", ImVec2(0.0f, 220.0f), true);
            if (slots.empty()) {
                ImGui::TextDisabled("(no saved spots yet)");
            }
            for (const auto& slot : slots) {
                std::string tag = SohSaveAnywhere::Macro_SlotHasMacro(slot.fileName) ? "   [macro]" : "";
                std::string label = slot.name + "   [scene " + std::to_string(slot.sceneNum) + "]" + tag;
                if (ImGui::Selectable(label.c_str(), selectedFile == slot.fileName)) {
                    selectedFile = slot.fileName;
                }
                // Double-click a row to load it immediately (only while in-game).
                if (inGame && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    selectedFile = slot.fileName;
                    SohSaveAnywhere::Load(slot.fileName);
                }
            }
            ImGui::EndChild();

            ImGui::BeginDisabled(selectedFile.empty() || !inGame);
            if (ImGui::Button("Load Selected")) {
                SohSaveAnywhere::Load(selectedFile);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(selectedFile.empty());
            if (ImGui::Button("Delete Selected")) {
                SohSaveAnywhere::Delete(selectedFile);
                selectedFile.clear();
                needsRefresh = true;
            }
            ImGui::EndDisabled();

            // --- Macro (record inputs from a slot, replay deterministically) ---
            ImGui::Separator();
            const SohSaveAnywhere::MacroState mstate = SohSaveAnywhere::Macro_GetState();
            if (mstate == SohSaveAnywhere::MacroState::Recording) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.3f, 0.3f, 1.0f));
                ImGui::Text("RECORDING - close this menu and play; reopen to stop.");
                ImGui::PopStyleColor();
                if (ImGui::Button("Stop & Save Macro")) {
                    SohSaveAnywhere::Macro_StopRecording();
                    needsRefresh = true;
                }
            } else if (mstate == SohSaveAnywhere::MacroState::Playing) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.3f, 1.0f, 0.3f, 1.0f));
                ImGui::Text("PLAYING MACRO...");
                ImGui::PopStyleColor();
                if (ImGui::Button("Stop")) {
                    SohSaveAnywhere::Macro_Stop();
                }
            } else {
                ImGui::Text("Macro:");
                ImGui::SameLine();
                ImGui::BeginDisabled(selectedFile.empty() || !inGame);
                if (ImGui::Button("Record Macro")) {
                    SohSaveAnywhere::Macro_StartRecording(selectedFile);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                const bool canPlay =
                    !selectedFile.empty() && inGame && SohSaveAnywhere::Macro_SlotHasMacro(selectedFile);
                ImGui::BeginDisabled(!canPlay);
                if (ImGui::Button("Play Macro")) {
                    SohSaveAnywhere::Macro_Play(selectedFile);
                }
                ImGui::EndDisabled();
            }
        })
        .HideInSearch(true);

    // Macro Editor (piano-roll timeline for a recorded macro's button inputs; stick is locked)
    path.sidebarName = "Macro Editor";
    AddSidebarEntry("Dev Tools", path.sidebarName, 1);
    AddWidget(path, "Macro Editor", WIDGET_CUSTOM)
        .CustomFunction([](WidgetInfo& info) {
            static const struct {
                uint32_t bit;
                const char* name;
            } kButtons[] = { { BTN_A, "A" },         { BTN_B, "B" },        { BTN_CUP, "C-Up" },
                             { BTN_CDOWN, "C-Down" }, { BTN_CLEFT, "C-Left" }, { BTN_CRIGHT, "C-Right" },
                             { BTN_Z, "Z" },         { BTN_R, "R" },        { BTN_L, "L" },
                             { BTN_START, "Start" }, { BTN_DUP, "D-Up" },   { BTN_DDOWN, "D-Down" },
                             { BTN_DLEFT, "D-Left" }, { BTN_DRIGHT, "D-Right" } };
            const int kNumButtons = (int)(sizeof(kButtons) / sizeof(kButtons[0]));

            static std::string editSlot;
            static SohSaveAnywhere::MacroEditView view;
            static bool loaded = false;
            static int selectedClip = -1;
            static float pxPerFrame = 8.0f;
            static int addBtnIdx = 0;
            static int stickFrame = 0;
            static bool dirty = false;
            static bool condensed = false;      // condensed view: hide button rows that have no clips
            static bool followPlayback = true;  // auto-scroll the timeline to follow the playback playhead
            static int dragMode = 0; // 1 = move (group), 2 = resize right edge (primary only)
            static float dragMouseStartX = 0.0f;
            static bool scrubbing = false; // dragging the ruler to set the current frame
            // multi-selection + group-drag snapshot. selectedClip (above) is the "primary" of selectedClips.
            static std::vector<int> selectedClips;
            static std::vector<int> dragIdx;             // clips being group-moved (dragMode == 1)
            static std::vector<uint32_t> dragS0, dragE0; // their original start/end frames
            static int dragPrimary = -1;                 // clip whose right edge is resized (dragMode == 2)
            // rubber-band box selection
            static bool boxSelecting = false;
            static bool boxIsDrag = false;          // became a real drag (vs a click)
            static ImVec2 boxAnchor = ImVec2(0, 0); // screen-space anchor of the box
            static std::vector<int> boxBaseSel;     // selection captured before an additive (Ctrl) box
            // movechain children, shown as "Chain" lanes inside the main timeline (same frame axis as buttons)
            static int selectedChild = -1;
            static int dragChild = -1;
            static float dragChildMouseX = 0.0f;
            static uint32_t dragChildOffset0 = 0;

            // --- Macro picker ---
            std::string comboLabel = editSlot.empty() ? "(select a macro)" : editSlot;
            ImGui::SetNextItemWidth(280.0f);
            if (ImGui::BeginCombo("Macro", comboLabel.c_str())) {
                for (auto& it : SohSaveAnywhere::Macro_ListAll()) {
                    if (ImGui::Selectable((it.display + "##" + it.ref).c_str(), it.ref == editSlot)) {
                        editSlot = it.ref;
                        loaded = SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                        selectedClip = -1;
                        selectedClips.clear();
                        selectedChild = -1;
                        dirty = false;
                    }
                }
                ImGui::EndCombo();
            }

            // New standalone library macro (recorded from the current position, independent of any save state)
            {
                static char newMacroName[64] = "";
                SohSaveAnywhere::MacroState mst = SohSaveAnywhere::Macro_GetState();
                if (mst == SohSaveAnywhere::MacroState::Recording) {
                    ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "RECORDING - close the menu and play.");
                    ImGui::SameLine();
                    if (ImGui::Button("Stop & Save")) {
                        SohSaveAnywhere::Macro_StopRecording();
                    }
                } else if (mst == SohSaveAnywhere::MacroState::Playing) {
                    ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "PLAYING...");
                    ImGui::SameLine();
                    if (ImGui::Button("Stop##macroplay")) {
                        SohSaveAnywhere::Macro_Stop();
                    }
                } else {
                    ImGui::SetNextItemWidth(160.0f);
                    ImGui::InputText("##newmacro", newMacroName, sizeof(newMacroName));
                    ImGui::SameLine();
                    ImGui::BeginDisabled(gPlayState == nullptr || newMacroName[0] == '\0');
                    if (ImGui::Button("New Library Macro (record here)")) {
                        SohSaveAnywhere::Macro_StartRecordingStandalone(newMacroName);
                        newMacroName[0] = '\0';
                    }
                    ImGui::EndDisabled();
                    if (gPlayState == nullptr) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("(enter the game to record)");
                    }
                }
            }

            if (!loaded || editSlot.empty()) {
                ImGui::TextDisabled("Pick a macro above to edit, or record a new library macro.");
                return;
            }

            // --- Toolbar ---
            if (ImGui::Button("Save")) {
                SohSaveAnywhere::Macro_SaveEdit(editSlot, view.clips, view.stickX, view.stickY, view.children);
                dirty = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Revert")) {
                SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                selectedClip = -1;
                selectedClips.clear();
                selectedChild = -1;
                dirty = false;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(gPlayState == nullptr);
            if (ImGui::Button("Play")) {
                SohSaveAnywhere::Macro_Play(editSlot);
            }
            ImGui::SameLine();
            // Frame stepper: pause/resume the game and advance one frame at a time (also bound to F2 / F3).
            const bool stepPaused = SohSaveAnywhere::Macro_StepIsPaused();
            if (ImGui::Button(stepPaused ? "Resume (F2)" : "Pause (F2)")) {
                SohSaveAnywhere::Macro_StepTogglePause();
            }
            ImGui::SameLine();
            if (ImGui::Button("< Step (F4)")) {
                SohSaveAnywhere::Macro_StepBack(1);
            }
            ImGui::SameLine();
            if (ImGui::Button("Step > (F3)")) {
                SohSaveAnywhere::Macro_StepForward(1);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (stepPaused) {
                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "PAUSED");
            } else if (dirty) {
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "(unsaved)");
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140.0f);
            ImGui::SliderFloat("Zoom", &pxPerFrame, 2.0f, 30.0f, "%.0f px/frame");
            ImGui::SameLine();
            ImGui::Checkbox("Condensed", &condensed);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Hide button rows that have no clips");
            }
            ImGui::SameLine();
            ImGui::Checkbox("Follow playback", &followPlayback);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("While a macro plays, scroll the timeline to keep the playhead in view");
            }

            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::BeginCombo("##addbtn", kButtons[addBtnIdx].name)) {
                for (int i = 0; i < kNumButtons; i++) {
                    if (ImGui::Selectable(kButtons[i].name, i == addBtnIdx)) {
                        addBtnIdx = i;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Add Clip")) {
                uint32_t e = view.lengthFrames < 5 ? view.lengthFrames : 5;
                view.clips.push_back({ kButtons[addBtnIdx].bit, 0, e > 0 ? e : 1 });
                selectedClip = (int)view.clips.size() - 1;
                selectedClips = { selectedClip };
                dirty = true;
            }
            ImGui::SameLine();
            // Delete every selected clip (erase high index -> low so earlier indices stay valid).
            auto deleteSelection = [&]() {
                if (selectedClips.empty()) {
                    return;
                }
                for (int ci = (int)view.clips.size() - 1; ci >= 0; ci--) {
                    bool sel = false;
                    for (int s : selectedClips) {
                        if (s == ci) {
                            sel = true;
                            break;
                        }
                    }
                    if (sel) {
                        view.clips.erase(view.clips.begin() + ci);
                    }
                }
                selectedClips.clear();
                selectedClip = -1;
                dirty = true;
            };
            ImGui::BeginDisabled(selectedClips.empty());
            std::string delLabel = selectedClips.size() > 1
                                       ? ("Delete " + std::to_string(selectedClips.size()) + " Clips")
                                       : std::string("Delete Clip");
            if (ImGui::Button(delLabel.c_str())) {
                deleteSelection();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text("%u frames", view.lengthFrames);

            // --- Timeline ---  (ruler, button rows, movechain "Chain" lanes, then the stick row)
            const float rowH = 18.0f;
            const float headerH = 20.0f;
            const float labelW = 72.0f;
            const float stickRowH = 32.0f;
            const float childRowH = 26.0f; // taller than button rows so the chain block's name label fits
            const int nChildRows = (int)view.children.size() < 1 ? 1 : (int)view.children.size(); // >=1 drop lane

            // Which button rows to display. Condensed view drops any button with no clips.
            std::vector<int> rowButtons; // indices into kButtons[], in display order
            for (int i = 0; i < kNumButtons; i++) {
                if (condensed) {
                    bool used = false;
                    for (auto& c : view.clips) {
                        if (c.button == kButtons[i].bit) {
                            used = true;
                            break;
                        }
                    }
                    if (!used) {
                        continue;
                    }
                }
                rowButtons.push_back(i);
            }
            const int nRows = (int)rowButtons.size();
            const float buttonsH = nRows * rowH;
            const float childrenH = nChildRows * childRowH;
            const float timelineH = headerH + buttonsH + childrenH + stickRowH + 8.0f;

            ImGui::BeginChild("##macroLabels", ImVec2(labelW, timelineH), false);
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2 p = ImGui::GetCursorScreenPos();
                for (int v = 0; v < nRows; v++) {
                    dl->AddText(ImVec2(p.x + 4, p.y + headerH + v * rowH + 1), IM_COL32(220, 220, 220, 255),
                                kButtons[rowButtons[v]].name);
                }
                dl->AddText(ImVec2(p.x + 4, p.y + headerH + buttonsH + 1), IM_COL32(200, 160, 240, 255), "Chain");
                dl->AddText(ImVec2(p.x + 4, p.y + headerH + buttonsH + childrenH + 8), IM_COL32(150, 220, 150, 255),
                            "Stick");
            }
            ImGui::EndChild();
            ImGui::SameLine(0, 0);

            ImGui::BeginChild("##macroCanvas", ImVec2(0, timelineH), true, ImGuiWindowFlags_HorizontalScrollbar);
            {
                uint32_t timelineMaxFrame = view.lengthFrames;
                for (auto& ch : view.children) {
                    if (ch.offset + ch.length > timelineMaxFrame) {
                        timelineMaxFrame = ch.offset + ch.length; // chain blocks may run past the parent's end
                    }
                }
                const float contentW = timelineMaxFrame * pxPerFrame + 24.0f;
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##canvasbtn", ImVec2(contentW, timelineH - 4.0f));
                const bool canvasHovered = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 mouse = ImGui::GetMousePos();
                auto frameX = [&](uint32_t f) { return p0.x + f * pxPerFrame; };
                // map a button bit -> its visible row index (or -1 if its row is hidden in condensed view)
                auto rowOfBit = [&](uint32_t bit) -> int {
                    for (int v = 0; v < nRows; v++) {
                        if (kButtons[rowButtons[v]].bit == bit) {
                            return v;
                        }
                    }
                    return -1;
                };

                const uint32_t step = pxPerFrame < 6.0f ? 20u : (pxPerFrame < 12.0f ? 10u : 5u);
                for (uint32_t f = 0; f <= view.lengthFrames; f += step) {
                    float x = frameX(f);
                    dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + timelineH - 8.0f), IM_COL32(55, 55, 55, 255));
                    char buf[16];
                    snprintf(buf, sizeof(buf), "%u", f);
                    dl->AddText(ImVec2(x + 2, p0.y), IM_COL32(140, 140, 140, 255), buf);
                }
                for (int i = 0; i <= nRows; i++) {
                    float y = p0.y + headerH + i * rowH;
                    dl->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + contentW, y), IM_COL32(45, 45, 45, 255));
                }
                // chain-lane band: brighter divider above, faint separators per lane
                const float chainTop = p0.y + headerH + buttonsH;
                dl->AddLine(ImVec2(p0.x, chainTop), ImVec2(p0.x + contentW, chainTop), IM_COL32(90, 70, 120, 255));
                for (int i = 1; i <= nChildRows; i++) {
                    float y = chainTop + i * childRowH;
                    dl->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + contentW, y), IM_COL32(45, 40, 55, 255));
                }
                // parent-length marker: where the parent macro's own frames end
                if (view.lengthFrames > 0) {
                    float px = frameX(view.lengthFrames);
                    dl->AddLine(ImVec2(px, p0.y), ImVec2(px, p0.y + timelineH - 8.0f), IM_COL32(150, 150, 70, 180));
                }

                int hoverClip = -1, hoverEdge = 0;
                for (int ci = 0; ci < (int)view.clips.size(); ci++) {
                    auto& c = view.clips[ci];
                    int row = rowOfBit(c.button);
                    if (row < 0) {
                        continue; // button hidden in condensed view
                    }
                    float x0 = frameX(c.startFrame), x1 = frameX(c.endFrame);
                    float y0 = p0.y + headerH + row * rowH + 1.0f, y1 = y0 + rowH - 2.0f;
                    bool sel = false;
                    for (int s : selectedClips) {
                        if (s == ci) {
                            sel = true;
                            break;
                        }
                    }
                    ImU32 col = (ci == selectedClip) ? IM_COL32(150, 200, 255, 245)
                                : sel               ? IM_COL32(120, 180, 255, 235)
                                                    : IM_COL32(80, 130, 200, 205);
                    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col, 2.0f);
                    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(20, 40, 80, 255), 2.0f);
                    if (canvasHovered && mouse.y >= y0 && mouse.y <= y1 && mouse.x >= x0 - 3.0f &&
                        mouse.x <= x1 + 3.0f) {
                        hoverClip = ci;
                        hoverEdge = (mouse.x >= x1 - 4.0f) ? 2 : 1;
                    }
                }

                // movechain "Chain" lanes (one block per child), aligned to the same frame axis as the buttons
                int hoverChild = -1;
                for (int i = 0; i < (int)view.children.size(); i++) {
                    auto& ch = view.children[i];
                    float x0 = frameX(ch.offset), x1 = frameX(ch.offset + (ch.length > 0 ? ch.length : 1));
                    float y0 = chainTop + i * childRowH + 2.0f, y1 = y0 + childRowH - 4.0f;
                    ImU32 col = (i == selectedChild) ? IM_COL32(200, 150, 255, 235) : IM_COL32(150, 110, 200, 205);
                    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col, 3.0f);
                    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(60, 30, 90, 255), 3.0f);
                    // label: drop the "macros/" library prefix (the lane/color already says it's a chain block)
                    const char* disp = ch.macroName.c_str();
                    if (ch.macroName.rfind("macros/", 0) == 0) {
                        disp += 7;
                    }
                    float ty = y0 + ((y1 - y0) - ImGui::GetFontSize()) * 0.5f;
                    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
                    dl->AddText(ImVec2(x0 + 4.0f, ty), IM_COL32(255, 255, 255, 255), disp);
                    dl->PopClipRect();
                    if (canvasHovered && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
                        hoverChild = i;
                    }
                }

                float sy = p0.y + headerH + buttonsH + childrenH + stickRowH * 0.5f + 4.0f;
                for (uint32_t f = 0; f + 1 < view.stickX.size(); f++) {
                    float a = sy - (view.stickY[f] / 127.0f) * (stickRowH * 0.45f);
                    float b = sy - (view.stickY[f + 1] / 127.0f) * (stickRowH * 0.45f);
                    dl->AddLine(ImVec2(frameX(f), a), ImVec2(frameX(f + 1), b), IM_COL32(120, 200, 120, 200));
                }

                // current stick-edit frame marker
                if (stickFrame >= 0 && (uint32_t)stickFrame < view.lengthFrames) {
                    float mx = frameX((uint32_t)stickFrame);
                    dl->AddLine(ImVec2(mx, p0.y), ImVec2(mx, p0.y + timelineH - 8.0f), IM_COL32(90, 220, 220, 230),
                                1.5f);
                }

                // live playback playhead: a moving red line; optionally auto-scroll the timeline to follow it
                uint32_t playFrame = 0;
                if (SohSaveAnywhere::Macro_GetPlayhead(editSlot, playFrame)) {
                    float px = frameX(playFrame);
                    dl->AddLine(ImVec2(px, p0.y), ImVec2(px, p0.y + timelineH - 8.0f), IM_COL32(255, 70, 70, 255),
                                2.0f);
                    dl->AddTriangleFilled(ImVec2(px - 5.0f, p0.y), ImVec2(px + 5.0f, p0.y), ImVec2(px, p0.y + 6.0f),
                                          IM_COL32(255, 70, 70, 255));
                    if (followPlayback) {
                        float viewW = ImGui::GetWindowWidth();
                        float target = playFrame * pxPerFrame - viewW * 0.5f; // keep the playhead centered
                        if (target < 0.0f) {
                            target = 0.0f;
                        }
                        ImGui::SetScrollX(target);
                    }
                }

                // mouse -> frame, and which button row the cursor is over (or -1)
                auto mouseFrame = [&]() -> int {
                    int f = (int)((mouse.x - p0.x) / pxPerFrame);
                    return f < 0 ? 0 : (f > (int)view.lengthFrames ? (int)view.lengthFrames : f);
                };
                int mouseRow = -1; // visible row index under the cursor (-1 if not over a button row)
                if (mouse.y >= p0.y + headerH) {
                    int ri = (int)((mouse.y - (p0.y + headerH)) / rowH);
                    if (ri >= 0 && ri < nRows) {
                        mouseRow = ri;
                    }
                }

                auto inSel = [&](int ci) {
                    for (int s : selectedClips) {
                        if (s == ci) {
                            return true;
                        }
                    }
                    return false;
                };
                const bool ctrl = ImGui::GetIO().KeyCtrl;
                const bool inRuler = mouse.y < p0.y + headerH; // top strip = scrub zone

                if (canvasHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && mouseRow >= 0 &&
                    view.lengthFrames > 0) {
                    // Double-click a button row to drop a 1-frame note (press) for that button.
                    uint32_t f = (uint32_t)mouseFrame();
                    if (f >= view.lengthFrames) {
                        f = view.lengthFrames - 1;
                    }
                    view.clips.push_back({ kButtons[rowButtons[mouseRow]].bit, f, f + 1 });
                    selectedClip = (int)view.clips.size() - 1;
                    selectedClips = { selectedClip };
                    dragMode = 0;
                    dragIdx.clear();
                    boxSelecting = false;
                    scrubbing = false;
                    dirty = true;
                } else if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    if (hoverChild >= 0) {
                        // a movechain block: select it and start dragging its offset
                        selectedChild = hoverChild;
                        dragChild = hoverChild;
                        dragChildMouseX = mouse.x;
                        dragChildOffset0 = view.children[hoverChild].offset;
                    } else if (hoverClip >= 0) {
                        if (ctrl) {
                            // Ctrl+click: toggle this clip in/out of the selection (no drag).
                            if (inSel(hoverClip)) {
                                std::vector<int> keep;
                                for (int s : selectedClips) {
                                    if (s != hoverClip) {
                                        keep.push_back(s);
                                    }
                                }
                                selectedClips.swap(keep);
                                selectedClip = selectedClips.empty() ? -1 : selectedClips.back();
                            } else {
                                selectedClips.push_back(hoverClip);
                                selectedClip = hoverClip;
                            }
                        } else {
                            // Plain click: keep an existing multi-selection (so you can drag the group),
                            // otherwise select just this clip.
                            if (!inSel(hoverClip)) {
                                selectedClips = { hoverClip };
                            }
                            selectedClip = hoverClip;
                            dragMouseStartX = mouse.x;
                            if (hoverEdge == 2) {
                                dragMode = 2; // resize right edge: primary clip only
                                dragPrimary = hoverClip;
                                selectedClips = { hoverClip };
                            } else {
                                dragMode = 1; // move: snapshot every selected clip, drag together
                                dragIdx.clear();
                                dragS0.clear();
                                dragE0.clear();
                                for (int s : selectedClips) {
                                    if (s >= 0 && s < (int)view.clips.size()) {
                                        dragIdx.push_back(s);
                                        dragS0.push_back(view.clips[s].startFrame);
                                        dragE0.push_back(view.clips[s].endFrame);
                                    }
                                }
                            }
                        }
                    } else if (inRuler && view.lengthFrames > 0) {
                        // ruler strip: scrub the current frame
                        scrubbing = true;
                        int f = mouseFrame();
                        stickFrame = (f >= (int)view.lengthFrames) ? (int)view.lengthFrames - 1 : f;
                    } else {
                        // empty grid body: start a rubber-band box (turns into a click-scrub if not dragged)
                        boxSelecting = true;
                        boxIsDrag = false;
                        boxAnchor = mouse;
                        boxBaseSel = ctrl ? selectedClips : std::vector<int>();
                    }
                }

                // ruler scrub drag
                if (scrubbing && view.lengthFrames > 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    int f = mouseFrame();
                    stickFrame = (f >= (int)view.lengthFrames) ? (int)view.lengthFrames - 1 : f;
                }

                // movechain block drag (slide its offset along the timeline)
                if (dragChild >= 0 && dragChild < (int)view.children.size() &&
                    ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    int d = (int)((mouse.x - dragChildMouseX) / pxPerFrame);
                    int no = (int)dragChildOffset0 + d;
                    view.children[dragChild].offset = (uint32_t)(no < 0 ? 0 : no);
                    dirty = true;
                }

                // group move
                if (dragMode == 1 && !dragIdx.empty() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    int d = (int)((mouse.x - dragMouseStartX) / pxPerFrame);
                    int minStart = (int)dragS0[0], maxEnd = (int)dragE0[0];
                    for (size_t k = 1; k < dragIdx.size(); k++) {
                        if ((int)dragS0[k] < minStart) {
                            minStart = (int)dragS0[k];
                        }
                        if ((int)dragE0[k] > maxEnd) {
                            maxEnd = (int)dragE0[k];
                        }
                    }
                    if (minStart + d < 0) {
                        d = -minStart; // clamp the shared delta so nothing leaves [0, length]
                    }
                    if (maxEnd + d > (int)view.lengthFrames) {
                        d = (int)view.lengthFrames - maxEnd;
                    }
                    for (size_t k = 0; k < dragIdx.size(); k++) {
                        int ci = dragIdx[k];
                        if (ci >= 0 && ci < (int)view.clips.size()) {
                            view.clips[ci].startFrame = (uint32_t)((int)dragS0[k] + d);
                            view.clips[ci].endFrame = (uint32_t)((int)dragE0[k] + d);
                        }
                    }
                    dirty = true;
                } else if (dragMode == 2 && dragPrimary >= 0 && dragPrimary < (int)view.clips.size() &&
                           ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    auto& c = view.clips[dragPrimary];
                    int ne = (int)((mouse.x - p0.x) / pxPerFrame); // snap right edge to the cursor frame
                    if (ne <= (int)c.startFrame) {
                        ne = (int)c.startFrame + 1;
                    }
                    if (ne > (int)view.lengthFrames) {
                        ne = (int)view.lengthFrames;
                    }
                    c.endFrame = (uint32_t)ne;
                    dirty = true;
                }

                // rubber-band box: live-select intersecting clips and draw the marquee
                if (boxSelecting && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    float dx = mouse.x - boxAnchor.x, dy = mouse.y - boxAnchor.y;
                    if (dx > 3.0f || dx < -3.0f || dy > 3.0f || dy < -3.0f) {
                        boxIsDrag = true;
                    }
                    if (boxIsDrag) {
                        float bx0 = boxAnchor.x < mouse.x ? boxAnchor.x : mouse.x;
                        float bx1 = boxAnchor.x < mouse.x ? mouse.x : boxAnchor.x;
                        float by0 = boxAnchor.y < mouse.y ? boxAnchor.y : mouse.y;
                        float by1 = boxAnchor.y < mouse.y ? mouse.y : boxAnchor.y;
                        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), IM_COL32(120, 180, 255, 40));
                        dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, by1), IM_COL32(150, 200, 255, 200));
                        std::vector<int> hits = boxBaseSel;
                        for (int ci = 0; ci < (int)view.clips.size(); ci++) {
                            int row = rowOfBit(view.clips[ci].button);
                            if (row < 0) {
                                continue;
                            }
                            float cx0 = frameX(view.clips[ci].startFrame), cx1 = frameX(view.clips[ci].endFrame);
                            float cy0 = p0.y + headerH + row * rowH + 1.0f, cy1 = cy0 + rowH - 2.0f;
                            bool overlap = !(bx1 < cx0 || bx0 > cx1 || by1 < cy0 || by0 > cy1);
                            bool already = false;
                            for (int s : hits) {
                                if (s == ci) {
                                    already = true;
                                    break;
                                }
                            }
                            if (overlap && !already) {
                                hits.push_back(ci);
                            }
                        }
                        selectedClips.swap(hits);
                        selectedClip = selectedClips.empty() ? -1 : selectedClips.back();
                    }
                }

                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (boxSelecting && !boxIsDrag) {
                        // click in empty grid (no drag): clear selection (unless Ctrl) and scrub there
                        if (!ctrl) {
                            selectedClips.clear();
                            selectedClip = -1;
                        }
                        if (view.lengthFrames > 0) {
                            int f = mouseFrame();
                            stickFrame = (f >= (int)view.lengthFrames) ? (int)view.lengthFrames - 1 : f;
                        }
                    }
                    dragMode = 0;
                    dragIdx.clear();
                    dragPrimary = -1;
                    dragChild = -1;
                    scrubbing = false;
                    boxSelecting = false;
                    boxIsDrag = false;
                }

                // accept a macro dragged from the Movechain library, dropped onto the timeline
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("MACROCHILD")) {
                        const char* nm = (const char*)pl->Data;
                        int frame = (int)((mouse.x - p0.x) / pxPerFrame);
                        SohSaveAnywhere::MacroChildRef r;
                        r.macroName = nm;
                        r.offset = (uint32_t)(frame < 0 ? 0 : frame);
                        r.length = SohSaveAnywhere::Macro_GetMacroLength(nm);
                        view.children.push_back(r);
                        selectedChild = (int)view.children.size() - 1;
                        dirty = true;
                    }
                    ImGui::EndDragDropTarget();
                }
            }
            ImGui::EndChild();

            // Delete key removes the whole selection (unless a text field is focused).
            if (!selectedClips.empty() && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                deleteSelection();
            }

            if (!selectedClips.empty()) {
                ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "%d note(s) selected", (int)selectedClips.size());
            }
            ImGui::TextDisabled("Drag the empty grid to box-select notes (Ctrl to add); Ctrl+click toggles one. "
                                "Drag the top ruler (or click empty grid) to scrub. "
                                "Double-click a row to drop a note. Drag a selected clip to move the group, "
                                "its right edge to resize. Delete key removes the selection. "
                                "Chain blocks (movechain) sit in their own lanes below the buttons - drag to slide them.");

            // Numeric span editor for one selected clip: set a precise button-hold range without dragging.
            if (selectedClips.size() == 1 && selectedClips[0] >= 0 && selectedClips[0] < (int)view.clips.size()) {
                auto& c = view.clips[selectedClips[0]];
                int s = (int)c.startFrame, e = (int)c.endFrame;
                ImGui::Text("Selected clip span:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(100.0f);
                if (ImGui::InputInt("Start##clip", &s)) {
                    if (s < 0) {
                        s = 0;
                    }
                    if (s >= e) {
                        s = e - 1;
                    }
                    c.startFrame = (uint32_t)s;
                    dirty = true;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(100.0f);
                if (ImGui::InputInt("End##clip", &e)) {
                    if (e <= s) {
                        e = s + 1;
                    }
                    if (e > (int)view.lengthFrames) {
                        e = (int)view.lengthFrames;
                    }
                    c.endFrame = (uint32_t)e;
                    dirty = true;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(%d frames held)", (int)c.endFrame - (int)c.startFrame);
            }

            // --- Length: extend / crop / trim ---
            if (ImGui::CollapsingHeader("Length (extend / crop / trim)")) {
                static int cropStart = 0, cropEnd = 0;
                if (cropEnd <= 0 || cropEnd > (int)view.lengthFrames) {
                    cropEnd = (int)view.lengthFrames;
                }
                if (cropStart < 0) {
                    cropStart = 0;
                }
                auto doCrop = [&](uint32_t s, uint32_t e) {
                    // Save current edits first, then crop the file, then reload the cropped result.
                    SohSaveAnywhere::Macro_SaveEdit(editSlot, view.clips, view.stickX, view.stickY, view.children);
                    if (SohSaveAnywhere::Macro_Crop(editSlot, s, e)) {
                        SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                        selectedClip = -1;
                        selectedClips.clear();
                        selectedChild = -1;
                        stickFrame = 0;
                        cropStart = 0;
                        cropEnd = (int)view.lengthFrames;
                        dirty = false;
                    }
                };

                // Extend: append neutral frames so there's room to paint long held inputs.
                static int addFrames = 30;
                ImGui::SetNextItemWidth(110.0f);
                ImGui::InputInt("Add frames", &addFrames);
                if (addFrames < 1) {
                    addFrames = 1;
                }
                ImGui::SameLine();
                if (ImGui::Button("Append to end")) {
                    SohSaveAnywhere::Macro_SaveEdit(editSlot, view.clips, view.stickX, view.stickY, view.children);
                    if (SohSaveAnywhere::Macro_Extend(editSlot, (uint32_t)addFrames)) {
                        SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                        dirty = false;
                    }
                }
                ImGui::SameLine();
                ImGui::TextDisabled("New frames are neutral; paint inputs over them.");
                ImGui::Separator();

                ImGui::Text("Current frame: %d / %u", stickFrame, view.lengthFrames);
                if (ImGui::Button("Trim before current frame") && view.lengthFrames > 0) {
                    doCrop((uint32_t)stickFrame, view.lengthFrames);
                }
                ImGui::SameLine();
                if (ImGui::Button("Trim after current frame") && view.lengthFrames > 0) {
                    doCrop(0, (uint32_t)stickFrame + 1);
                }
                ImGui::Separator();
                ImGui::SetNextItemWidth(110.0f);
                ImGui::InputInt("Start", &cropStart);
                ImGui::SameLine();
                if (ImGui::Button("= cur##cropstart")) {
                    cropStart = stickFrame;
                }
                ImGui::SetNextItemWidth(110.0f);
                ImGui::InputInt("End (exclusive)", &cropEnd);
                ImGui::SameLine();
                if (ImGui::Button("= cur##cropend")) {
                    cropEnd = stickFrame + 1;
                }
                if (ImGui::Button("Crop to range") && cropStart >= 0 && cropEnd > cropStart &&
                    cropEnd <= (int)view.lengthFrames) {
                    doCrop((uint32_t)cropStart, (uint32_t)cropEnd);
                }
                ImGui::SameLine();
                ImGui::TextDisabled("Destructive; saves immediately.");
            }

            // --- Stick editor (frame-by-frame) ---
            if (ImGui::CollapsingHeader("Stick Editor (frame-by-frame)") && view.lengthFrames > 0) {
                if (stickFrame < 0) {
                    stickFrame = 0;
                }
                if (stickFrame >= (int)view.lengthFrames) {
                    stickFrame = (int)view.lengthFrames - 1;
                }

                if (ImGui::Button("|<")) {
                    stickFrame = 0;
                }
                ImGui::SameLine();
                if (ImGui::Button("< Prev") && stickFrame > 0) {
                    stickFrame--;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(220.0f);
                ImGui::SliderInt("Frame", &stickFrame, 0, (int)view.lengthFrames - 1);
                ImGui::SameLine();
                if (ImGui::Button("Next >") && stickFrame < (int)view.lengthFrames - 1) {
                    stickFrame++;
                }
                ImGui::SameLine();
                if (ImGui::Button(">|")) {
                    stickFrame = (int)view.lengthFrames - 1;
                }

                int sx = view.stickX[stickFrame];
                int sy = view.stickY[stickFrame];

                // 2D pad (click/drag to set; mouse-wheel scrubs frames)
                const float padSize = 120.0f;
                ImVec2 padTL = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##stickpad", ImVec2(padSize, padSize));
                const bool padHover = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2 ctr = ImVec2(padTL.x + padSize * 0.5f, padTL.y + padSize * 0.5f);
                dl->AddRectFilled(padTL, ImVec2(padTL.x + padSize, padTL.y + padSize), IM_COL32(30, 30, 30, 255), 4.0f);
                dl->AddRect(padTL, ImVec2(padTL.x + padSize, padTL.y + padSize), IM_COL32(90, 90, 90, 255), 4.0f);
                dl->AddLine(ImVec2(padTL.x, ctr.y), ImVec2(padTL.x + padSize, ctr.y), IM_COL32(70, 70, 70, 255));
                dl->AddLine(ImVec2(ctr.x, padTL.y), ImVec2(ctr.x, padTL.y + padSize), IM_COL32(70, 70, 70, 255));
                if (ImGui::IsItemActive()) {
                    ImVec2 mp = ImGui::GetMousePos();
                    int nx = (int)(((mp.x - ctr.x) / (padSize * 0.5f)) * 127.0f);
                    int ny = (int)(((ctr.y - mp.y) / (padSize * 0.5f)) * 127.0f);
                    nx = nx < -128 ? -128 : (nx > 127 ? 127 : nx);
                    ny = ny < -128 ? -128 : (ny > 127 ? 127 : ny);
                    view.stickX[stickFrame] = (int8_t)nx;
                    view.stickY[stickFrame] = (int8_t)ny;
                    sx = nx;
                    sy = ny;
                    dirty = true;
                }
                ImVec2 dot = ImVec2(ctr.x + (sx / 127.0f) * (padSize * 0.5f), ctr.y - (sy / 127.0f) * (padSize * 0.5f));
                dl->AddCircleFilled(dot, 5.0f, IM_COL32(120, 220, 120, 255));
                if (padHover && ImGui::GetIO().MouseWheel != 0.0f) {
                    stickFrame -= (int)ImGui::GetIO().MouseWheel;
                    if (stickFrame < 0) {
                        stickFrame = 0;
                    }
                    if (stickFrame >= (int)view.lengthFrames) {
                        stickFrame = (int)view.lengthFrames - 1;
                    }
                }

                ImGui::SameLine();
                ImGui::BeginGroup();
                ImGui::SetNextItemWidth(170.0f);
                if (ImGui::SliderInt("X", &sx, -128, 127)) {
                    view.stickX[stickFrame] = (int8_t)sx;
                    dirty = true;
                }
                ImGui::SetNextItemWidth(170.0f);
                if (ImGui::SliderInt("Y", &sy, -128, 127)) {
                    view.stickY[stickFrame] = (int8_t)sy;
                    dirty = true;
                }
                if (ImGui::Button("Neutral (0,0)")) {
                    view.stickX[stickFrame] = 0;
                    view.stickY[stickFrame] = 0;
                    dirty = true;
                }
                ImGui::EndGroup();

                // Fill a whole range with the current X/Y, so you don't edit 100 frames one at a time.
                ImGui::Separator();
                static int fillFrom = 0, fillTo = 0;
                if (fillTo <= 0 || fillTo > (int)view.lengthFrames) {
                    fillTo = (int)view.lengthFrames;
                }
                if (fillFrom < 0) {
                    fillFrom = 0;
                }
                auto fillStick = [&](int a, int b) {
                    if (a < 0) {
                        a = 0;
                    }
                    if (b > (int)view.lengthFrames) {
                        b = (int)view.lengthFrames;
                    }
                    for (int f = a; f < b; f++) {
                        view.stickX[f] = (int8_t)sx;
                        view.stickY[f] = (int8_t)sy;
                    }
                    if (b > a) {
                        dirty = true;
                    }
                };
                ImGui::SetNextItemWidth(90.0f);
                ImGui::InputInt("From##fill", &fillFrom);
                ImGui::SameLine();
                if (ImGui::Button("= cur##fillfrom")) {
                    fillFrom = stickFrame;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(90.0f);
                ImGui::InputInt("To##fill", &fillTo);
                ImGui::SameLine();
                if (ImGui::Button("= end##fillto")) {
                    fillTo = (int)view.lengthFrames;
                }
                if (ImGui::Button("Fill range with this X/Y")) {
                    fillStick(fillFrom, fillTo);
                }
                ImGui::SameLine();
                if (ImGui::Button("Hold from current to end")) {
                    fillStick(stickFrame, (int)view.lengthFrames);
                }
                ImGui::SameLine();
                ImGui::TextDisabled("applies the X/Y above across the range");
            }

            // --- Movechain (compose reusable moves by splicing other macros in) ---
            // The chain blocks live in the main timeline's "Chain" lanes above (drag them there to line them up
            // with the buttons). This panel is just the library you drag from, plus per-block controls.
            if (ImGui::CollapsingHeader("Movechain")) {
                ImGui::TextDisabled("Drag a macro from the library onto the timeline's Chain lane to splice it in.");
                ImGui::BeginChild("##chainLibrary", ImVec2(220.0f, 150.0f), true);
                for (auto& it : SohSaveAnywhere::Macro_ListAll()) {
                    if (it.ref == editSlot) {
                        continue; // don't chain a macro into itself
                    }
                    ImGui::Selectable((it.display + "##" + it.ref).c_str());
                    if (ImGui::BeginDragDropSource()) {
                        char nameBuf[128];
                        snprintf(nameBuf, sizeof(nameBuf), "%s", it.ref.c_str());
                        ImGui::SetDragDropPayload("MACROCHILD", nameBuf, sizeof(nameBuf));
                        ImGui::Text("Add %s", it.display.c_str());
                        ImGui::EndDragDropSource();
                    }
                }
                ImGui::EndChild();
                ImGui::SameLine();

                ImGui::BeginGroup();
                if (selectedChild >= 0 && selectedChild < (int)view.children.size()) {
                    auto& ch = view.children[selectedChild];
                    ImGui::Text("Selected block: %s", ch.macroName.c_str());
                    ImGui::Text("Length %u  (spans %u - %u)", ch.length, ch.offset, ch.offset + ch.length);
                    ImGui::SetNextItemWidth(120.0f);
                    int off = (int)ch.offset;
                    if (ImGui::InputInt("Offset", &off)) {
                        ch.offset = (uint32_t)(off < 0 ? 0 : off);
                        dirty = true;
                    }
                    if (ImGui::Button("Remove block")) {
                        view.children.erase(view.children.begin() + selectedChild);
                        selectedChild = -1;
                        dirty = true;
                    }
                } else {
                    ImGui::TextDisabled("Click a Chain block in the timeline above to\nselect it, then adjust or remove it here.");
                }
                ImGui::EndGroup();
                ImGui::TextDisabled("Chain blocks replace the parent's inputs over their span. Save to apply.");
            }
        })
        .HideInSearch(true);
}

} // namespace SohGui
