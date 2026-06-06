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
            static int dragClip = -1;
            static int dragMode = 0; // 1 = move, 2 = resize right edge
            static float dragMouseStartX = 0.0f;
            static uint32_t dragStart0 = 0, dragEnd0 = 0;

            // --- Macro picker ---
            std::string comboLabel = editSlot.empty() ? "(select a macro)" : editSlot;
            ImGui::SetNextItemWidth(280.0f);
            if (ImGui::BeginCombo("Macro", comboLabel.c_str())) {
                for (auto& s : SohSaveAnywhere::List()) {
                    if (!SohSaveAnywhere::Macro_SlotHasMacro(s.fileName)) {
                        continue;
                    }
                    if (ImGui::Selectable((s.name + "  [" + s.fileName + "]").c_str(), s.fileName == editSlot)) {
                        editSlot = s.fileName;
                        loaded = SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                        selectedClip = -1;
                        dirty = false;
                    }
                }
                ImGui::EndCombo();
            }

            if (!loaded || editSlot.empty()) {
                ImGui::TextDisabled("Record a macro (Save Anywhere tab), then pick it here to edit its buttons.");
                return;
            }

            // --- Toolbar ---
            if (ImGui::Button("Save")) {
                SohSaveAnywhere::Macro_SaveEdit(editSlot, view.clips, view.stickX, view.stickY);
                dirty = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Revert")) {
                SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                selectedClip = -1;
                dirty = false;
            }
            ImGui::SameLine();
            if (dirty) {
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "(unsaved)");
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140.0f);
            ImGui::SliderFloat("Zoom", &pxPerFrame, 2.0f, 30.0f, "%.0f px/frame");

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
                dirty = true;
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(selectedClip < 0);
            if (ImGui::Button("Delete Clip")) {
                if (selectedClip >= 0 && selectedClip < (int)view.clips.size()) {
                    view.clips.erase(view.clips.begin() + selectedClip);
                    selectedClip = -1;
                    dirty = true;
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text("%u frames", view.lengthFrames);

            // --- Timeline ---
            const float rowH = 18.0f;
            const float headerH = 20.0f;
            const float labelW = 72.0f;
            const float stickRowH = 32.0f;
            const float timelineH = headerH + kNumButtons * rowH + stickRowH + 8.0f;

            ImGui::BeginChild("##macroLabels", ImVec2(labelW, timelineH), false);
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2 p = ImGui::GetCursorScreenPos();
                for (int i = 0; i < kNumButtons; i++) {
                    dl->AddText(ImVec2(p.x + 4, p.y + headerH + i * rowH + 1), IM_COL32(220, 220, 220, 255),
                                kButtons[i].name);
                }
                dl->AddText(ImVec2(p.x + 4, p.y + headerH + kNumButtons * rowH + 8), IM_COL32(150, 220, 150, 255),
                            "Stick");
            }
            ImGui::EndChild();
            ImGui::SameLine(0, 0);

            ImGui::BeginChild("##macroCanvas", ImVec2(0, timelineH), true, ImGuiWindowFlags_HorizontalScrollbar);
            {
                const float contentW = view.lengthFrames * pxPerFrame + 24.0f;
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##canvasbtn", ImVec2(contentW, timelineH - 4.0f));
                const bool canvasHovered = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const ImVec2 mouse = ImGui::GetMousePos();
                auto frameX = [&](uint32_t f) { return p0.x + f * pxPerFrame; };
                auto bitRow = [&](uint32_t bit) -> int {
                    for (int i = 0; i < kNumButtons; i++) {
                        if (kButtons[i].bit == bit) {
                            return i;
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
                for (int i = 0; i <= kNumButtons; i++) {
                    float y = p0.y + headerH + i * rowH;
                    dl->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + contentW, y), IM_COL32(45, 45, 45, 255));
                }

                int hoverClip = -1, hoverEdge = 0;
                for (int ci = 0; ci < (int)view.clips.size(); ci++) {
                    auto& c = view.clips[ci];
                    int row = bitRow(c.button);
                    if (row < 0) {
                        continue;
                    }
                    float x0 = frameX(c.startFrame), x1 = frameX(c.endFrame);
                    float y0 = p0.y + headerH + row * rowH + 1.0f, y1 = y0 + rowH - 2.0f;
                    ImU32 col = (ci == selectedClip) ? IM_COL32(120, 180, 255, 235) : IM_COL32(80, 130, 200, 205);
                    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col, 2.0f);
                    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(20, 40, 80, 255), 2.0f);
                    if (canvasHovered && mouse.y >= y0 && mouse.y <= y1 && mouse.x >= x0 - 3.0f &&
                        mouse.x <= x1 + 3.0f) {
                        hoverClip = ci;
                        hoverEdge = (mouse.x >= x1 - 4.0f) ? 2 : 1;
                    }
                }

                float sy = p0.y + headerH + kNumButtons * rowH + stickRowH * 0.5f + 4.0f;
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

                if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    selectedClip = hoverClip;
                    if (hoverClip >= 0) {
                        dragClip = hoverClip;
                        dragMode = (hoverEdge == 2) ? 2 : 1;
                        dragMouseStartX = mouse.x;
                        dragStart0 = view.clips[hoverClip].startFrame;
                        dragEnd0 = view.clips[hoverClip].endFrame;
                    }
                }
                if (dragClip >= 0 && dragClip < (int)view.clips.size() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    int d = (int)((mouse.x - dragMouseStartX) / pxPerFrame);
                    auto& c = view.clips[dragClip];
                    if (dragMode == 1) {
                        int ns = (int)dragStart0 + d, ne = (int)dragEnd0 + d;
                        if (ns < 0) {
                            ne -= ns;
                            ns = 0;
                        }
                        if (ne > (int)view.lengthFrames) {
                            ns -= (ne - (int)view.lengthFrames);
                            ne = (int)view.lengthFrames;
                            if (ns < 0) {
                                ns = 0;
                            }
                        }
                        c.startFrame = (uint32_t)ns;
                        c.endFrame = (uint32_t)ne;
                    } else {
                        int ne = (int)dragEnd0 + d;
                        if (ne <= (int)c.startFrame) {
                            ne = (int)c.startFrame + 1;
                        }
                        if (ne > (int)view.lengthFrames) {
                            ne = (int)view.lengthFrames;
                        }
                        c.endFrame = (uint32_t)ne;
                    }
                    dirty = true;
                }
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    dragClip = -1;
                    dragMode = 0;
                }
            }
            ImGui::EndChild();

            ImGui::TextDisabled("Click a clip to select; drag to move, drag the right edge to resize.");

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
            }
        })
        .HideInSearch(true);
}

} // namespace SohGui
