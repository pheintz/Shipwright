#include "SohMenu.h"
#include "SohGui.hpp"
#include "soh/Enhancements/SaveAnywhere.h"
#include "soh/Enhancements/SaveAnywhereMacro.h"
#include "soh/util.h"   // SohUtils::GetSceneName -- spot rows name the scene instead of numbering it
#include <algorithm>       // std::transform for the case-insensitive spot search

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
    AddWidget(path, "Hide Debug Camera Overlay", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("HideDebugCamOverlay"))
        .PreFunc([](WidgetInfo& info) { info.isHidden = !CVarGetInteger(CVAR_DEVELOPER_TOOLS("DebugEnabled"), 0); })
        .Options(CheckboxOptions().Tooltip(
            "Hides the free-fly debug camera's on-screen overlay (the coordinate/setting text and the "
            "look-at crosshair markers) for a clean view while flying around. The camera still works "
            "normally; this only suppresses the drawn overlay."));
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
    AddWidget(path, "Frame Trace (CSV)", WIDGET_CVAR_CHECKBOX)
        .CVar(CVAR_DEVELOPER_TOOLS("FrameTrace.Enabled"))
        .Options(CheckboxOptions().Tooltip(
            "Logs one row per frame to frame_trace.csv (next to the game) for diffing a frame-perfect setup "
            "against a reference platform.\n\n"
            "Columns: ticked (1 = game logic ran, 0 = frozen by the pause menu or frame stepper), "
            "gameplayFrames, pause state, held/pressed buttons, raw and deadzone-adjusted stick, the derived "
            "stick magnitude/angle/direction that actually gate movement and sidehops, Link's position, "
            "velocity and yaw, the current action function, and the state flags.\n\n"
            "Frozen frames are logged too - that is where an input can be consumed by a frame the player "
            "never sees. Enabling starts a fresh file; disabling closes it."));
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
            static char newFolderBuf[64] = "";
            static char renameBuf[64] = "";
            static char noteBuf[SohSaveAnywhere::kMaxNoteLength + 1] = "";     // note for the next spot saved
            static char editNoteBuf[SohSaveAnywhere::kMaxNoteLength + 1] = ""; // note editor for the selection
            static std::string editNoteFor; // which spot editNoteBuf currently holds, so it reloads on reselect
            static std::string selectedFile;
            static std::string saveFolder;      // folder new spots are written into ("" = root)
            static std::string moveTarget;      // destination picked in the "Move to..." popup
            static std::string folderCtxTarget; // folder the delete-folder popup acts on
            static bool openFolderDeletePopup = false; // one-shot: the popup lives outside the list child
            static bool deleteFolderContents = false;
            static std::vector<SohSaveAnywhere::SlotInfo> slots;
            static std::vector<std::string> folders;
            static bool needsRefresh = true;
            static char searchBuf[64] = "";

            auto toast = [](const char* msg) {
                Ship::Context::GetInstance()->GetWindow()->GetGui()->GetGameOverlay()->TextDrawNotification(3.0f, true,
                                                                                                           "%s", msg);
            };
            // Case-insensitive substring match against the spot's name, so the search box works the way a
            // search box is expected to rather than being case-sensitive prefix matching.
            auto matchesSearch = [&](const std::string& name) {
                if (searchBuf[0] == 0) {
                    return true;
                }
                std::string hay = name, needle = searchBuf;
                std::transform(hay.begin(), hay.end(), hay.begin(), ::tolower);
                std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);
                return hay.find(needle) != std::string::npos;
            };

            auto folderExists = [&](const std::string& f) {
                for (const auto& known : folders) {
                    if (known == f) {
                        return true;
                    }
                }
                return false;
            };

            if (needsRefresh) {
                slots = SohSaveAnywhere::List();
                folders = SohSaveAnywhere::ListFolders();
                needsRefresh = false;
                // a folder deleted (or removed outside the game) must not stay the save destination
                if (!saveFolder.empty() && !folderExists(saveFolder)) {
                    saveFolder.clear();
                }
            }

            // Folder picker shared by the save row and the "Move to..." popup.
            auto folderCombo = [&](const char* label, std::string& value) {
                if (ImGui::BeginCombo(label, value.empty() ? "(root)" : value.c_str())) {
                    if (ImGui::Selectable("(root)", value.empty())) {
                        value.clear();
                    }
                    for (const auto& f : folders) {
                        if (ImGui::Selectable(f.c_str(), value == f)) {
                            value = f;
                        }
                    }
                    ImGui::EndCombo();
                }
            };

            const bool inGame = (gPlayState != nullptr);

            // One palette for the whole screen so weight reads consistently: accent marks the primary action,
            // danger marks the one that destroys data, warn marks a state worth noticing.
            const ImVec4 kAccent = ImVec4(0.20f, 0.50f, 0.46f, 1.00f);
            const ImVec4 kAccentHi = ImVec4(0.26f, 0.62f, 0.57f, 1.00f);
            const ImVec4 kDanger = ImVec4(0.52f, 0.19f, 0.17f, 1.00f);
            const ImVec4 kDangerHi = ImVec4(0.68f, 0.25f, 0.22f, 1.00f);
            const ImVec4 kWarn = ImVec4(1.00f, 0.70f, 0.20f, 1.00f);
            const ImVec4 kMuted = ImVec4(0.60f, 0.64f, 0.68f, 1.00f);
            const ImVec4 kBadge = ImVec4(0.45f, 0.62f, 0.78f, 1.00f);

            // Practice mode is a live state, not a caption, so it gets a filled bar rather than a line of text.
            if (SohSaveAnywhere::IsPracticeMode()) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.26f, 0.19f, 0.04f, 0.90f));
                ImGui::BeginChild("##SaPracticeBanner",
                                  ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() + 8.0f), false);
                ImGui::Dummy(ImVec2(6.0f, 1.0f));
                ImGui::SameLine();
                ImGui::TextColored(kWarn, "Practice Mode active");
                ImGui::SameLine();
                ImGui::TextDisabled("- real saving is off. Load a real file to resume saving.");
                ImGui::EndChild();
                ImGui::PopStyleColor();
            }

            // ---- Create ----------------------------------------------------------------------------------
            // Collapsed by default: saving is occasional, browsing is constant, so the list gets the space.
            if (ImGui::CollapsingHeader("New spot")) {
                ImGui::Indent(8.0f);

                ImGui::TextDisabled("Name");
                ImGui::SetNextItemWidth(240.0f);
                ImGui::InputTextWithHint("##SaveAnywhereName", "e.g. jjb to KD WW", nameBuf, sizeof(nameBuf));
                ImGui::SameLine();
                ImGui::TextDisabled("Folder");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(180.0f);
                folderCombo("##SaveAnywhereFolder", saveFolder);

                ImGui::TextDisabled("Note (optional) - shown on screen every time this spot is loaded");
                ImGui::InputTextMultiline("##SaveAnywhereNote", noteBuf, sizeof(noteBuf), ImVec2(-1.0f, 52.0f));

                const bool canSave = inGame && nameBuf[0] != '\0';
                ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHi);
                ImGui::BeginDisabled(!canSave);
                if (ImGui::Button("Save Current Spot", ImVec2(170.0f, 0.0f))) {
                    if (SohSaveAnywhere::Save(nameBuf, saveFolder, noteBuf)) {
                        nameBuf[0] = '\0';
                        noteBuf[0] = '\0';
                        needsRefresh = true;
                        toast("spot saved");
                    } else {
                        toast("failed to save spot");
                    }
                }
                ImGui::EndDisabled();
                ImGui::PopStyleColor(2);
                // Say why it is unavailable instead of leaving a dead button.
                if (!canSave) {
                    ImGui::SameLine();
                    ImGui::TextDisabled(!inGame ? "Enter the game to save" : "Give the spot a name first");
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                ImGui::TextDisabled("New folder");
                ImGui::SetNextItemWidth(240.0f);
                ImGui::InputTextWithHint("##SaveAnywhereNewFolder", "created inside the folder above", newFolderBuf,
                                         sizeof(newFolderBuf));
                ImGui::SameLine();
                ImGui::BeginDisabled(newFolderBuf[0] == '\0');
                if (ImGui::Button("Create Folder")) {
                    std::string full = saveFolder.empty() ? std::string(newFolderBuf) : saveFolder + "/" + newFolderBuf;
                    if (SohSaveAnywhere::CreateFolder(full)) {
                        newFolderBuf[0] = '\0';
                        needsRefresh = true;
                    } else {
                        toast("failed to create folder");
                    }
                }
                ImGui::EndDisabled();

                ImGui::Unindent(8.0f);
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
            }

            // ---- Browse ----------------------------------------------------------------------------------
            ImGui::Separator();
            ImGui::SetNextItemWidth(240.0f);
            ImGui::InputTextWithHint("##SaSearch", "Search spots...", searchBuf, sizeof(searchBuf));
            if (searchBuf[0] != '\0') {
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear")) {
                    searchBuf[0] = '\0';
                }
            }
            ImGui::SameLine();
            ImGui::TextColored(kMuted, "%d spot%s", (int)slots.size(), slots.size() == 1 ? "" : "s");
            ImGui::SameLine();
            if (ImGui::SmallButton("Refresh")) {
                needsRefresh = true;
            }

            // Folder tree: every folder on disk (even empty ones) plus the spots it holds. Folders are real
            // directories under save_anywhere/, so this mirrors what's in the file system.
            struct FolderNode {
                std::string name; // last path component, shown on the row
                std::string path; // full folder path relative to save_anywhere
                std::vector<FolderNode> children;
                std::vector<const SohSaveAnywhere::SlotInfo*> slots;
            };
            FolderNode rootNode;
            auto ensureFolder = [&](const std::string& folderPath) -> FolderNode* {
                FolderNode* cur = &rootNode;
                size_t start = 0;
                while (start < folderPath.size()) {
                    size_t slash = folderPath.find('/', start);
                    std::string comp = folderPath.substr(
                        start, slash == std::string::npos ? std::string::npos : slash - start);
                    start = (slash == std::string::npos) ? folderPath.size() : slash + 1;
                    if (comp.empty()) {
                        continue;
                    }
                    FolderNode* next = nullptr;
                    for (auto& c : cur->children) {
                        if (c.name == comp) {
                            next = &c;
                            break;
                        }
                    }
                    if (next == nullptr) {
                        FolderNode add;
                        add.name = comp;
                        add.path = cur->path.empty() ? comp : cur->path + "/" + comp;
                        cur->children.push_back(add);
                        next = &cur->children.back();
                    }
                    cur = next;
                }
                return cur;
            };
            for (const auto& f : folders) {
                ensureFolder(f);
            }
            for (const auto& s : slots) {
                ensureFolder(s.folder)->slots.push_back(&s);
            }

            // Drop a dragged spot onto a folder row to move it there ("" = back out to the root).
            auto acceptSlotDrop = [&](const std::string& destFolder) {
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("SAVEANYWHERE_SLOT")) {
                        std::string dragged((const char*)pl->Data);
                        std::string moved;
                        if (SohSaveAnywhere::MoveToFolder(dragged, destFolder, &moved)) {
                            if (selectedFile == dragged) {
                                selectedFile = moved;
                            }
                            needsRefresh = true;
                        } else {
                            toast("failed to move spot (name already used there?)");
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
            };

            auto drawSlot = [&](const SohSaveAnywhere::SlotInfo& slot) {
                if (!matchesSearch(slot.name)) {
                    return;
                }
                const bool hasMacro = SohSaveAnywhere::Macro_SlotHasMacro(slot.fileName);
                ImGui::PushID(slot.fileName.c_str());
                // The name alone is the click target; scene and badges are drawn after it so they read as
                // metadata rather than part of the name. A raw scene number told you nothing, so it is the
                // scene's actual name now.
                if (ImGui::Selectable(slot.name.c_str(), selectedFile == slot.fileName)) {
                    selectedFile = slot.fileName;
                }
                ImGui::SameLine();
                ImGui::TextColored(kMuted, "%s", SohUtils::GetSceneName(slot.sceneNum).c_str());
                if (!slot.note.empty()) {
                    ImGui::SameLine();
                    ImGui::TextColored(kBadge, "note");
                }
                if (hasMacro) {
                    ImGui::SameLine();
                    ImGui::TextColored(kBadge, "macro");
                }
                if (ImGui::BeginDragDropSource()) {
                    selectedFile = slot.fileName;
                    ImGui::SetDragDropPayload("SAVEANYWHERE_SLOT", slot.fileName.c_str(), slot.fileName.size() + 1);
                    ImGui::Text("Move \"%s\"", slot.name.c_str());
                    ImGui::EndDragDropSource();
                }
                // Double-click a row to load it immediately (only while in-game).
                if (inGame && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    selectedFile = slot.fileName;
                    if (!SohSaveAnywhere::Load(slot.fileName)) {
                        toast("failed to load spot");
                    }
                }
                ImGui::PopID();
            };

            std::function<void(FolderNode&)> drawFolders = [&](FolderNode& node) {
                for (auto& child : node.children) {
                    ImGui::PushID(child.path.c_str());
                    const bool open = ImGui::TreeNodeEx(
                        "##folder", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen, "%s  (%d)",
                        child.name.c_str(), (int)child.slots.size());
                    acceptSlotDrop(child.path);
                    if (ImGui::BeginPopupContextItem("folderCtx")) {
                        if (ImGui::MenuItem("Save new spots here")) {
                            saveFolder = child.path;
                        }
                        if (ImGui::MenuItem("Move selected spot here", nullptr, false, !selectedFile.empty())) {
                            std::string moved;
                            if (SohSaveAnywhere::MoveToFolder(selectedFile, child.path, &moved)) {
                                selectedFile = moved;
                                needsRefresh = true;
                            } else {
                                toast("failed to move spot (name already used there?)");
                            }
                        }
                        ImGui::Separator();
                        // Opened outside the child window: a modal must live at the same ID-stack level.
                        if (ImGui::MenuItem("Delete folder...")) {
                            folderCtxTarget = child.path;
                            deleteFolderContents = false;
                            openFolderDeletePopup = true;
                        }
                        ImGui::EndPopup();
                    }
                    if (open) {
                        drawFolders(child);
                        for (auto* s : child.slots) {
                            drawSlot(*s);
                        }
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
            };

            ImGui::BeginChild("##SaveAnywhereList", ImVec2(0.0f, 260.0f), true);
            if (slots.empty() && folders.empty()) {
                ImGui::TextDisabled("No saved spots yet.");
                ImGui::TextDisabled("Open \"New spot\" above, name it, and press Save Current Spot.");
            } else if (searchBuf[0] != 0) {
                int shown = 0;
                for (const auto& sl : slots) {
                    if (matchesSearch(sl.name)) {
                        shown++;
                    }
                }
                if (shown == 0) {
                    ImGui::TextDisabled("No spot matches \"%s\".", searchBuf);
                }
            }
            drawFolders(rootNode);
            if (rootNode.children.empty()) {
                // No folders in use: keep the plain flat list this screen has always shown.
                for (auto* s : rootNode.slots) {
                    drawSlot(*s);
                }
            } else {
                // With folders around, loose spots get their own row so they can be dropped back out.
                ImGui::PushID("##rootrow");
                const bool rootOpen =
                    ImGui::TreeNodeEx("##root", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen,
                                      "(no folder)  (%d)", (int)rootNode.slots.size());
                acceptSlotDrop("");
                if (rootOpen) {
                    for (auto* s : rootNode.slots) {
                        drawSlot(*s);
                    }
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::TextDisabled("Double-click to load - drag onto a folder to move - right-click a folder for options");

            // ---- Selected spot -------------------------------------------------------------------------
            // Everything below acts on one spot, so name it once here instead of repeating the filename in
            // each button's tooltip. With nothing picked the section says so rather than showing dead buttons.
            ImGui::Separator();
            if (selectedFile.empty()) {
                ImGui::TextDisabled("Select a spot above to load, edit or delete it.");
            } else {
                std::string selName = selectedFile, selFolder;
                for (const auto& sl : slots) {
                    if (sl.fileName == selectedFile) {
                        selName = sl.name;
                        selFolder = sl.folder;
                        break;
                    }
                }
                ImGui::TextColored(kAccentHi, "%s", selName.c_str());
                if (!selFolder.empty()) {
                    ImGui::SameLine();
                    ImGui::TextColored(kMuted, "in %s", selFolder.c_str());
                }
            }

            // Primary action carries the accent; everything else stays neutral so the eye lands on Load.
            ImGui::BeginDisabled(selectedFile.empty() || !inGame);
            ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccentHi);
            if (ImGui::Button("Load", ImVec2(110.0f, 0.0f))) {
                if (!SohSaveAnywhere::Load(selectedFile)) {
                    toast("failed to load spot");
                }
            }
            ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !inGame) {
                ImGui::SetTooltip("Enter the game to load a spot.");
            }
            ImGui::SameLine();
            // Re-capture in place, keeping the spot's name/folder/note -- the tweak-and-resave loop. Straight
            // through unless a macro is attached, since that macro's start state moves with the new capture.
            if (ImGui::Button("Re-capture", ImVec2(110.0f, 0.0f))) {
                if (SohSaveAnywhere::Macro_SlotHasMacro(selectedFile)) {
                    ImGui::OpenPopup("Overwrite spot with a macro?");
                } else if (SohSaveAnywhere::Overwrite(selectedFile)) {
                    needsRefresh = true;
                    toast("spot updated");
                } else {
                    toast("failed to update spot");
                }
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Save over this spot from where you're standing now.\n"
                                  "Keeps its name, folder and note.");
            }
            if (ImGui::BeginPopupModal("Overwrite spot with a macro?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("\"%s\" has a recorded macro attached.", selectedFile.c_str());
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f),
                                   "The macro replays from this spot's start state, so re-capturing it here\n"
                                   "will change what the macro does. The recording itself is kept.");
                ImGui::Separator();
                if (ImGui::Button("Overwrite", ImVec2(130, 0))) {
                    if (SohSaveAnywhere::Overwrite(selectedFile)) {
                        needsRefresh = true;
                        toast("spot updated");
                    } else {
                        toast("failed to update spot");
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            static bool alsoDeleteMacro = true;
            ImGui::BeginDisabled(selectedFile.empty());
            if (ImGui::Button("Rename...", ImVec2(110.0f, 0.0f))) {
                renameBuf[0] = '\0';
                for (const auto& s : slots) {
                    if (s.fileName == selectedFile) {
                        snprintf(renameBuf, sizeof(renameBuf), "%s", s.name.c_str());
                        break;
                    }
                }
                ImGui::OpenPopup("Rename spot");
            }
            ImGui::SameLine();
            if (ImGui::Button("Move to...", ImVec2(110.0f, 0.0f))) {
                moveTarget.clear();
                for (const auto& s : slots) {
                    if (s.fileName == selectedFile) {
                        moveTarget = s.folder; // start on the folder it's already in
                        break;
                    }
                }
                ImGui::OpenPopup("Move spot");
            }
            // Destructive action sits last and is the only red control on the screen, so it cannot be hit by
            // muscle memory aimed at the button that used to be in that position.
            ImGui::SameLine();
            ImGui::Dummy(ImVec2(16.0f, 0.0f));
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, kDanger);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kDangerHi);
            if (ImGui::Button("Delete", ImVec2(110.0f, 0.0f))) {
                alsoDeleteMacro = true;
                ImGui::OpenPopup("Delete save spot?");
            }
            ImGui::PopStyleColor(2);
            ImGui::EndDisabled();

            // Note editor for the selected spot. Reloads whenever the selection changes so it always shows what
            // is actually on disk rather than a half-typed edit for a different spot.
            if (!selectedFile.empty()) {
                if (editNoteFor != selectedFile) {
                    editNoteFor = selectedFile;
                    editNoteBuf[0] = '\0';
                    for (const auto& s : slots) {
                        if (s.fileName == selectedFile) {
                            snprintf(editNoteBuf, sizeof(editNoteBuf), "%s", s.note.c_str());
                            break;
                        }
                    }
                }
                // The spot is already named in the header above, so this only needs to say what the field is.
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
                ImGui::TextDisabled("Note - shown on screen each time this spot is loaded");
                ImGui::InputTextMultiline("##EditNote", editNoteBuf, sizeof(editNoteBuf), ImVec2(-1.0f, 60.0f));
                if (ImGui::Button("Save Note")) {
                    if (SohSaveAnywhere::SetNote(selectedFile, editNoteBuf)) {
                        needsRefresh = true;
                    } else {
                        toast("failed to save note");
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Clear Note")) {
                    editNoteBuf[0] = '\0';
                    if (SohSaveAnywhere::SetNote(selectedFile, "")) {
                        needsRefresh = true;
                    } else {
                        toast("failed to clear note");
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Preview Panel")) {
                    // Put it on screen without loading, so the panel can be styled against the real text.
                    std::string previewName = selectedFile;
                    for (const auto& s : slots) {
                        if (s.fileName == selectedFile) {
                            previewName = s.name;
                            break;
                        }
                    }
                    SohSaveAnywhere::PreviewNote(previewName, editNoteBuf);
                }
            } else {
                editNoteFor.clear();
            }

            // Appearance of the on-screen note panel. Sized for reading back on video, so the defaults are
            // bigger than typical debug UI and the panel can be pinned to a screen edge for stable framing.
            bool saveCVars = false;
            if (ImGui::CollapsingHeader("Note Panel Appearance")) {
                float fontScale = CVarGetFloat(CVAR_NOTE_PANEL("FontScale"), 1.4f);
                ImGui::SetNextItemWidth(260.0f);
                if (ImGui::SliderFloat("Font size", &fontScale, 0.75f, 4.0f, "%.2fx")) {
                    CVarSetFloat(CVAR_NOTE_PANEL("FontScale"), fontScale);
                    saveCVars = true;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(1.5x+ reads well at 1080p)");

                int anchor = CVarGetInteger(CVAR_NOTE_PANEL("Anchor"), NOTE_ANCHOR_FREE);
                ImGui::SetNextItemWidth(260.0f);
                if (ImGui::Combo("Position", &anchor, "Free (drag/dock)\0Pinned left\0Pinned right\0")) {
                    CVarSetInteger(CVAR_NOTE_PANEL("Anchor"), anchor);
                    saveCVars = true;
                }

                float width = CVarGetFloat(CVAR_NOTE_PANEL("Width"), 380.0f);
                ImGui::SetNextItemWidth(260.0f);
                if (ImGui::SliderFloat("Width", &width, 200.0f, 900.0f, "%.0f px")) {
                    CVarSetFloat(CVAR_NOTE_PANEL("Width"), width);
                    saveCVars = true;
                }

                float bgAlpha = CVarGetFloat(CVAR_NOTE_PANEL("BgAlpha"), 0.85f);
                ImGui::SetNextItemWidth(260.0f);
                if (ImGui::SliderFloat("Background opacity", &bgAlpha, 0.0f, 1.0f, "%.2f")) {
                    CVarSetFloat(CVAR_NOTE_PANEL("BgAlpha"), bgAlpha);
                    saveCVars = true;
                }

                bool spotName = CVarGetInteger(CVAR_NOTE_PANEL("SpotName"), 1) != 0;
                if (ImGui::Checkbox("Show the spot's name as a heading", &spotName)) {
                    CVarSetInteger(CVAR_NOTE_PANEL("SpotName"), spotName);
                    saveCVars = true;
                }
                bool titleBar = CVarGetInteger(CVAR_NOTE_PANEL("TitleBar"), 0) != 0;
                if (ImGui::Checkbox("Show the window title bar", &titleBar)) {
                    CVarSetInteger(CVAR_NOTE_PANEL("TitleBar"), titleBar);
                    saveCVars = true;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(off = clean on camera; hover the panel for a Close button)");
            }

            if (ImGui::CollapsingHeader("Cutscene Pointer")) {
                bool defaultCs = CVarGetInteger(CVAR_SA_DEFAULT_CUTSCENE, 1) != 0;
                if (ImGui::Checkbox("Plant a default cutscene when a spot has none", &defaultCs)) {
                    CVarSetInteger(CVAR_SA_DEFAULT_CUTSCENE, defaultCs);
                    saveCVars = true;
                }
                ImGui::TextWrapped(
                    "When idle, csCtx.segment holds whatever the last scene left at that address -- which is "
                    "exactly what a wrong warp consumes. A spot saved with no cutscene armed therefore resumes "
                    "against different garbage from run to run. Planting %s instead makes that starting "
                    "condition reproducible.",
                    SohSaveAnywhere::kDefaultCutsceneName);
                ImGui::TextDisabled("Off = leave the pointer exactly as the scene reload left it (vanilla).");
                ImGui::TextDisabled("Spots that stored their own pointer are unaffected either way.");
            }

            if (saveCVars) {
                // Persist once per frame rather than on every slider tick.
                Ship::Context::GetInstance()->GetWindow()->GetGui()->SaveConsoleVariablesNextFrame();
            }

            if (ImGui::BeginPopupModal("Move spot", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("Move \"%s\" to:", selectedFile.c_str());
                ImGui::SetNextItemWidth(280.0f);
                folderCombo("##MoveTargetFolder", moveTarget);
                ImGui::TextDisabled("Any macro attached to the spot moves with it.");
                ImGui::Separator();
                if (ImGui::Button("Move", ImVec2(120, 0))) {
                    std::string moved;
                    if (SohSaveAnywhere::MoveToFolder(selectedFile, moveTarget, &moved)) {
                        selectedFile = moved;
                        needsRefresh = true;
                    } else {
                        toast("failed to move spot (name already used there?)");
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            if (ImGui::BeginPopupModal("Rename spot", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("New name for \"%s\":", selectedFile.c_str());
                ImGui::SetNextItemWidth(280.0f);
                ImGui::InputText("##RenameSpot", renameBuf, sizeof(renameBuf));
                ImGui::TextDisabled("Renames the file too; an attached macro follows along.");
                ImGui::Separator();
                ImGui::BeginDisabled(renameBuf[0] == '\0');
                if (ImGui::Button("Rename", ImVec2(120, 0))) {
                    std::string renamed;
                    if (SohSaveAnywhere::Rename(selectedFile, renameBuf, &renamed)) {
                        selectedFile = renamed;
                        needsRefresh = true;
                    } else {
                        toast("failed to rename spot (name already used?)");
                    }
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            // Folder deletion, requested from a folder row's context menu inside the list child above.
            if (openFolderDeletePopup) {
                ImGui::OpenPopup("Delete folder?");
                openFolderDeletePopup = false; // one-shot, so dismissing with Escape doesn't reopen it
            }
            if (ImGui::BeginPopupModal("Delete folder?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                const std::string prefix = folderCtxTarget + "/";
                int spotsInside = 0, subfolders = 0;
                for (const auto& s : slots) {
                    if (s.folder == folderCtxTarget || s.folder.rfind(prefix, 0) == 0) {
                        spotsInside++;
                    }
                }
                for (const auto& f : folders) {
                    if (f.rfind(prefix, 0) == 0) {
                        subfolders++;
                    }
                }
                const bool hasContents = spotsInside > 0 || subfolders > 0;
                ImGui::Text("Delete folder \"%s\"?", folderCtxTarget.c_str());
                if (hasContents) {
                    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "It holds %d saved spot(s) and %d subfolder(s).",
                                       spotsInside, subfolders);
                    ImGui::Checkbox("Delete everything inside too (cannot be undone)", &deleteFolderContents);
                }
                ImGui::Separator();
                ImGui::BeginDisabled(hasContents && !deleteFolderContents);
                if (ImGui::Button("Delete", ImVec2(120, 0))) {
                    if (SohSaveAnywhere::DeleteFolder(folderCtxTarget, deleteFolderContents)) {
                        // the selected spot may have just been deleted along with the folder
                        if (selectedFile.rfind(prefix, 0) == 0) {
                            selectedFile.clear();
                        }
                        if (saveFolder == folderCtxTarget || saveFolder.rfind(prefix, 0) == 0) {
                            saveFolder.clear();
                        }
                        needsRefresh = true;
                    } else {
                        toast("failed to delete folder");
                    }
                    folderCtxTarget.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                    folderCtxTarget.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            if (ImGui::BeginPopupModal("Delete save spot?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                const bool hasMacro = SohSaveAnywhere::Macro_SlotHasMacro(selectedFile);
                ImGui::Text("Delete save spot \"%s\"?\nThis cannot be undone.", selectedFile.c_str());
                if (hasMacro) {
                    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f),
                                       "This spot has a recorded macro attached.\n"
                                       "Without its start state the macro can no longer be played.");
                    ImGui::Checkbox("Also delete the attached macro", &alsoDeleteMacro);
                }
                ImGui::Separator();
                if (ImGui::Button("Delete", ImVec2(120, 0))) {
                    if (hasMacro && alsoDeleteMacro) {
                        SohSaveAnywhere::Macro_Delete(selectedFile);
                    }
                    SohSaveAnywhere::Delete(selectedFile);
                    selectedFile.clear();
                    needsRefresh = true;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            // --- Macro (record inputs from a slot, replay deterministically) ---
            // Recording and playback both act on the selected spot, so this belongs to the selection rather
            // than floating at the bottom of the screen. An active recording is a live state and gets a filled
            // bar, the same treatment Practice Mode gets at the top.
            ImGui::Separator();
            const SohSaveAnywhere::MacroState mstate = SohSaveAnywhere::Macro_GetState();
            if (mstate == SohSaveAnywhere::MacroState::Recording) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.30f, 0.08f, 0.08f, 0.90f));
                ImGui::BeginChild("##SaRecBanner", ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() + 8.0f), false);
                ImGui::Dummy(ImVec2(6.0f, 1.0f));
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.42f, 1.0f), "Recording");
                ImGui::SameLine();
                ImGui::TextDisabled("- close the menu and play, then reopen to stop.");
                ImGui::EndChild();
                ImGui::PopStyleColor();
                if (ImGui::Button("Stop & Save", ImVec2(130.0f, 0.0f))) {
                    SohSaveAnywhere::Macro_StopRecording();
                    needsRefresh = true;
                }
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Button, kDanger);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kDangerHi);
                if (ImGui::Button("Discard", ImVec2(110.0f, 0.0f))) {
                    SohSaveAnywhere::Macro_AbortRecording();
                }
                ImGui::PopStyleColor(2);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Throw this take away and keep whatever macro the spot already had.");
                }
            } else if (mstate == SohSaveAnywhere::MacroState::Playing) {
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "Playing macro...");
                ImGui::SameLine();
                if (ImGui::Button("Stop", ImVec2(110.0f, 0.0f))) {
                    SohSaveAnywhere::Macro_Stop();
                }
            } else {
                ImGui::TextDisabled("Macro");
                ImGui::BeginDisabled(selectedFile.empty() || !inGame);
                if (ImGui::Button("Record", ImVec2(110.0f, 0.0f))) {
                    SohSaveAnywhere::Macro_StartRecording(selectedFile);
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("Savewarps to the selected spot (deterministic seed), then records your "
                                      "inputs until stopped.\nOverwriting re-records keep any chain blocks.");
                }
                ImGui::SameLine();
                const bool hasMacroForSel =
                    !selectedFile.empty() && SohSaveAnywhere::Macro_SlotHasMacro(selectedFile);
                const bool canPlay = hasMacroForSel && inGame;
                ImGui::BeginDisabled(!canPlay);
                if (ImGui::Button("Play", ImVec2(110.0f, 0.0f))) {
                    SohSaveAnywhere::Macro_Play(selectedFile);
                }
                ImGui::EndDisabled();
                // Say which of the two reasons it is unavailable rather than just greying out.
                if (!hasMacroForSel) {
                    ImGui::SameLine();
                    ImGui::TextDisabled(selectedFile.empty() ? "Select a spot first"
                                                             : "This spot has no macro recorded");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("Savewarps to the selected spot's start state, then replays the recording "
                                      "frame-for-frame.");
                }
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
            // stick-frame range selection: the box can also grab a span of the Stick lane to shift in time
            static int stickSelBegin = -1, stickSelEnd = -1;     // [begin, end) selected stick frames; -1 = none
            static bool dragHasStick = false;                    // the active group-drag also shifts the stick span
            static std::vector<int8_t> dragStickX0, dragStickY0; // pre-drag stick arrays (shift recomputed each frame)
            static int dragStickB0 = 0, dragStickE0 = 0;         // pre-drag selected span

            // Undo: snapshots of the editable state, pushed once per edit gesture (a held drag = one step).
            // Ctrl+Z pops. Cleared whenever the editor (re)loads from disk, since frame counts may change.
            struct EditSnapshot {
                std::vector<SohSaveAnywhere::EditClip> clips;
                std::vector<SohSaveAnywhere::MacroChildRef> children;
                std::vector<int8_t> stickX, stickY;
                bool wasDirty;
            };
            static std::vector<EditSnapshot> undoStack;
            static bool gestureUndoPushed = false;
            auto pushUndo = [&]() {
                undoStack.push_back({ view.clips, view.children, view.stickX, view.stickY, dirty });
                if (undoStack.size() > 50) {
                    undoStack.erase(undoStack.begin());
                }
            };
            // Call immediately before mutating `view`: pushes one undo step per gesture, so a 30-tick drag or
            // a held InputInt arrow lands as a single Ctrl+Z.
            auto editGuard = [&]() {
                if (!gestureUndoPushed) {
                    pushUndo();
                    gestureUndoPushed = true;
                }
            };
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive()) {
                gestureUndoPushed = false; // gesture over -> the next edit starts a new undo step
            }

            // Load a macro into the editor, resetting selection/undo (the one place switching goes through).
            auto openMacroInEditor = [&](const std::string& ref) {
                editSlot = ref;
                loaded = SohSaveAnywhere::Macro_LoadForEdit(editSlot, view);
                selectedClip = -1;
                selectedClips.clear();
                selectedChild = -1;
                stickSelBegin = stickSelEnd = -1;
                dirty = false;
                undoStack.clear();
            };
            auto saveEdits = [&]() -> bool {
                if (SohSaveAnywhere::Macro_SaveEdit(editSlot, view.clips, view.stickX, view.stickY,
                                                    view.children)) {
                    dirty = false;
                    return true;
                }
                Ship::Context::GetInstance()->GetWindow()->GetGui()->GetGameOverlay()->TextDrawNotification(
                    3.0f, true, "macro: failed to write the file");
                return false;
            };

            // Detect a recording finishing (whichever Stop button ended it, incl. the Save Anywhere page's)
            // that WROTE the macro open in the editor -> reload the view so stale clips can't be re-saved
            // over the fresh take. An aborted take bumps no write counter and leaves the editor untouched.
            static bool wasRecording = false;
            static std::string recTarget;
            static uint32_t recWriteCounter0 = 0;
            {
                const auto mst = SohSaveAnywhere::Macro_GetState();
                if (mst == SohSaveAnywhere::MacroState::Recording) {
                    if (!wasRecording) {
                        wasRecording = true;
                        recWriteCounter0 = SohSaveAnywhere::Macro_GetWriteCounter();
                    }
                    recTarget = SohSaveAnywhere::Macro_GetRecordingTarget();
                } else if (wasRecording) {
                    wasRecording = false;
                    if (!editSlot.empty() && recTarget == editSlot &&
                        SohSaveAnywhere::Macro_GetWriteCounter() != recWriteCounter0) {
                        openMacroInEditor(editSlot);
                    }
                    recTarget.clear();
                }
            }

            // --- Macro picker ---
            static std::string pendingSwitchRef; // macro picked while unsaved edits exist (confirm first)
            std::string comboLabel = editSlot.empty() ? "(select a macro)" : editSlot;
            float comboW = ImGui::GetContentRegionAvail().x - 230.0f; // leave room for Delete / Re-record
            ImGui::SetNextItemWidth(comboW < 260.0f ? 260.0f : comboW);
            if (ImGui::BeginCombo("Macro", comboLabel.c_str())) {
                for (auto& it : SohSaveAnywhere::Macro_ListAll()) {
                    if (ImGui::Selectable((it.display + "##" + it.ref).c_str(), it.ref == editSlot)) {
                        if (loaded && dirty && it.ref != editSlot) {
                            pendingSwitchRef = it.ref; // confirmed via the "Unsaved edits" modal below
                        } else if (it.ref != editSlot || !loaded) {
                            openMacroInEditor(it.ref);
                        }
                    }
                }
                ImGui::EndCombo();
            }
            // (opened out here -- OpenPopup inside the combo would target the combo's popup ID scope)
            if (!pendingSwitchRef.empty() && !ImGui::IsPopupOpen("Unsaved edits")) {
                ImGui::OpenPopup("Unsaved edits");
            }
            if (ImGui::BeginPopupModal("Unsaved edits", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("\"%s\" has unsaved edits.\nSwitch to \"%s\"?", editSlot.c_str(),
                            pendingSwitchRef.c_str());
                ImGui::Separator();
                if (ImGui::Button("Save & Switch", ImVec2(130, 0))) {
                    if (saveEdits()) {
                        openMacroInEditor(pendingSwitchRef);
                    }
                    pendingSwitchRef.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Discard Edits", ImVec2(130, 0))) {
                    openMacroInEditor(pendingSwitchRef);
                    pendingSwitchRef.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(100, 0))) {
                    pendingSwitchRef.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            // Also locked while recording/playing: deleting mid-recording would be undone by the take's own
            // Stop & Save rewriting the file.
            static std::vector<std::string> deleteRefParents; // chains referencing the macro, for the popup
            ImGui::BeginDisabled(editSlot.empty() || SohSaveAnywhere::Macro_GetState() != SohSaveAnywhere::MacroState::Idle);
            if (ImGui::Button("Delete##macro")) {
                deleteRefParents = SohSaveAnywhere::Macro_FindParentsOf(editSlot);
                ImGui::OpenPopup("Delete macro?");
            }
            ImGui::EndDisabled();
            // Re-record: overwrite the selected LIBRARY macro with a fresh take from the current position.
            // (Only for macros/ library macros; the recording overwrites the file on "Stop & Save".)
            if (editSlot.rfind("macros/", 0) == 0 &&
                SohSaveAnywhere::Macro_GetState() == SohSaveAnywhere::MacroState::Idle) {
                ImGui::SameLine();
                ImGui::BeginDisabled(gPlayState == nullptr);
                if (ImGui::Button("Re-record##macro")) {
                    SohSaveAnywhere::Macro_StartRecordingStandalone(editSlot.substr(7)); // strip "macros/"
                }
                ImGui::EndDisabled();
                // AllowWhenDisabled: default IsItemHovered() returns false for disabled items, and the hint
                // only matters while the button IS disabled.
                if (gPlayState == nullptr && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("Enter the game to re-record");
                }
            }
            if (ImGui::BeginPopupModal("Delete macro?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
                ImGui::Text("Delete macro \"%s\"?\nThis removes the recording file and cannot be undone.",
                            editSlot.c_str());
                if (!deleteRefParents.empty()) {
                    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f),
                                       "Warning: spliced in as a chain child by %d macro(s):",
                                       (int)deleteRefParents.size());
                    for (const auto& parent : deleteRefParents) {
                        ImGui::BulletText("%s", parent.c_str());
                    }
                    ImGui::TextDisabled("Those chains will silently skip the missing child at playback.");
                }
                ImGui::Separator();
                if (ImGui::Button("Delete", ImVec2(120, 0))) {
                    SohSaveAnywhere::Macro_Delete(editSlot);
                    editSlot.clear();
                    loaded = false;
                    selectedClip = -1;
                    selectedClips.clear();
                    selectedChild = -1;
                    dirty = false;
                    undoStack.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            // New standalone library macro (recorded from the current position, independent of any save state)
            {
                static char newMacroName[64] = "";
                SohSaveAnywhere::MacroState mst = SohSaveAnywhere::Macro_GetState();
                if (mst == SohSaveAnywhere::MacroState::Recording) {
                    ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f),
                                       "RECORDING - close the menu and play; reopen to stop.");
                    ImGui::SameLine();
                    if (ImGui::Button("Stop & Save")) {
                        // The recording-finished detector above reloads the editor next frame, but only when
                        // the take actually wrote the macro that's open -- unsaved edits to others survive.
                        SohSaveAnywhere::Macro_StopRecording();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Abort##rec")) {
                        SohSaveAnywhere::Macro_AbortRecording(); // discard the take, keep the original file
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

            // While a take is being recorded the editor's view is stale and its actions are destructive
            // (Play would discard the take; Save would write stale frames) -- lock it until the take ends.
            if (SohSaveAnywhere::Macro_GetState() == SohSaveAnywhere::MacroState::Recording) {
                ImGui::TextDisabled("Editor locked while recording -- finish the take with Stop & Save, "
                                    "or discard it with Abort.");
                return;
            }

            // --- Toolbar ---
            if (ImGui::Button("Save")) {
                saveEdits();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Write the edits to the macro file (Ctrl+S)");
            }
            ImGui::SameLine();
            if (ImGui::Button("Revert")) {
                openMacroInEditor(editSlot);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Reload from disk, discarding unsaved edits");
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(gPlayState == nullptr);
            if (ImGui::Button("Play")) {
                SohSaveAnywhere::Macro_Play(editSlot);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip(editSlot.rfind("macros/", 0) == 0
                                      ? "Library macro: plays from your current position."
                                      : "Slot macro: savewarps to the slot's start state (recorded seed), "
                                        "then plays.");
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
                ImGui::SameLine();
            }
            if (dirty) { // shown alongside PAUSED: frame-stepping is exactly when edits pile up
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "(unsaved)");
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140.0f);
            ImGui::SliderFloat("Zoom", &pxPerFrame, 2.0f, 30.0f, "%.0f px/frame");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Ctrl+mouse wheel on the timeline zooms at the cursor");
            }
            ImGui::SameLine();
            if (ImGui::Button("Fit")) {
                uint32_t maxF = view.lengthFrames;
                for (auto& ch : view.children) {
                    if (ch.offset + ch.length > maxF) {
                        maxF = ch.offset + ch.length;
                    }
                }
                float avail = ImGui::GetWindowWidth() - 130.0f; // minus the label column + chrome
                float fit = maxF > 0 ? avail / (float)maxF : 30.0f;
                pxPerFrame = fit < 2.0f ? 2.0f : (fit > 30.0f ? 30.0f : fit);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Zoom so the whole macro fits the window");
            }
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
                // Drop the clip at the scrub position (not frame 0) so it lands where you're working.
                uint32_t f0 = 0;
                if (view.lengthFrames > 0 && stickFrame > 0) {
                    f0 = (uint32_t)stickFrame >= view.lengthFrames ? view.lengthFrames - 1 : (uint32_t)stickFrame;
                }
                uint32_t e = f0 + 5 > view.lengthFrames ? view.lengthFrames : f0 + 5;
                editGuard();
                view.clips.push_back({ kButtons[addBtnIdx].bit, f0, e > f0 ? e : f0 + 1 });
                selectedClip = (int)view.clips.size() - 1;
                selectedClips = { selectedClip };
                dirty = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Add a clip of this button at the scrub position "
                                  "(double-clicking a row drops a 1-frame clip)");
            }
            ImGui::SameLine();
            // Delete every selected clip (erase high index -> low so earlier indices stay valid).
            auto deleteSelection = [&]() {
                const bool hasStickSel = stickSelBegin >= 0 && stickSelEnd > stickSelBegin;
                if (selectedClips.empty() && !hasStickSel) {
                    return;
                }
                editGuard();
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
                // a selected stick span is cleared to neutral (0,0) rather than removing frames
                if (hasStickSel) {
                    for (int f = stickSelBegin; f < stickSelEnd && f < (int)view.stickX.size(); f++) {
                        if (f >= 0) {
                            view.stickX[f] = 0;
                            view.stickY[f] = 0;
                        }
                    }
                    stickSelBegin = stickSelEnd = -1;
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
            ImGui::Text("%u frames | scrub: %d", view.lengthFrames, stickFrame);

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
                // Stick lane vertical band (used for box-selecting / grabbing a span of stick frames)
                const float stickTop = p0.y + headerH + buttonsH + childrenH;
                const float stickBot = stickTop + stickRowH;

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
                    const bool missing = (ch.length == 0); // child file gone -> playback silently skips it
                    float x0 = frameX(ch.offset), x1 = frameX(ch.offset + (ch.length > 0 ? ch.length : 1));
                    if (missing && x1 < x0 + 14.0f) {
                        x1 = x0 + 14.0f; // keep a visible, clickable red stub instead of a 1-frame sliver
                    }
                    float y0 = chainTop + i * childRowH + 2.0f, y1 = y0 + childRowH - 4.0f;
                    ImU32 col = missing
                                    ? (i == selectedChild ? IM_COL32(255, 110, 110, 235) : IM_COL32(190, 70, 70, 205))
                                    : (i == selectedChild ? IM_COL32(200, 150, 255, 235)
                                                          : IM_COL32(150, 110, 200, 205));
                    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col, 3.0f);
                    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(60, 30, 90, 255), 3.0f);
                    // label: drop the "macros/" library prefix (the lane/color already says it's a chain block)
                    const char* disp = ch.macroName.c_str();
                    if (ch.macroName.rfind("macros/", 0) == 0) {
                        disp += 7;
                    }
                    std::string labelText = missing ? std::string(disp) + " (missing)" : std::string(disp);
                    float ty = y0 + ((y1 - y0) - ImGui::GetFontSize()) * 0.5f;
                    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
                    dl->AddText(ImVec2(x0 + 4.0f, ty), IM_COL32(255, 255, 255, 255), labelText.c_str());
                    dl->PopClipRect();
                    if (canvasHovered && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1) {
                        hoverChild = i;
                    }
                }
                // hover details + right-click options for chain blocks (their labels clip on short blocks)
                if (hoverChild >= 0 && dragChild < 0 && dragMode == 0 && !boxSelecting) {
                    auto& hc = view.children[hoverChild];
                    ImGui::SetTooltip("%s\noffset %u, length %u%s\n(right-click for options)",
                                      hc.macroName.c_str(), hc.offset, hc.length,
                                      hc.length == 0 ? " -- file missing, splice will be skipped!" : "");
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                        selectedChild = hoverChild;
                        ImGui::OpenPopup("chainBlockCtx");
                    }
                }
                if (ImGui::BeginPopup("chainBlockCtx")) {
                    if (selectedChild >= 0 && selectedChild < (int)view.children.size()) {
                        auto& cc = view.children[selectedChild];
                        ImGui::Text("%s", cc.macroName.c_str());
                        ImGui::SetNextItemWidth(110.0f);
                        int ctxOff = (int)cc.offset;
                        if (ImGui::InputInt("Offset##chainctx", &ctxOff)) {
                            editGuard();
                            cc.offset = (uint32_t)(ctxOff < 0 ? 0 : ctxOff);
                            dirty = true;
                        }
                        if (ImGui::MenuItem("Remove block")) {
                            editGuard();
                            view.children.erase(view.children.begin() + selectedChild);
                            selectedChild = -1;
                            dirty = true;
                        }
                    } else {
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }

                float sy = p0.y + headerH + buttonsH + childrenH + stickRowH * 0.5f + 4.0f;
                // X (orange) under Y (green): angle inputs live on X, so it needs to be visible too.
                for (uint32_t f = 0; f + 1 < view.stickX.size(); f++) {
                    float a = sy - (view.stickX[f] / 127.0f) * (stickRowH * 0.45f);
                    float b = sy - (view.stickX[f + 1] / 127.0f) * (stickRowH * 0.45f);
                    dl->AddLine(ImVec2(frameX(f), a), ImVec2(frameX(f + 1), b), IM_COL32(230, 170, 70, 200));
                }
                for (uint32_t f = 0; f + 1 < view.stickX.size(); f++) {
                    float a = sy - (view.stickY[f] / 127.0f) * (stickRowH * 0.45f);
                    float b = sy - (view.stickY[f + 1] / 127.0f) * (stickRowH * 0.45f);
                    dl->AddLine(ImVec2(frameX(f), a), ImVec2(frameX(f + 1), b), IM_COL32(120, 200, 120, 200));
                }

                // selected stick span: a highlight over the Stick lane (drag it to shift those frames in time)
                if (stickSelBegin >= 0 && stickSelEnd > stickSelBegin) {
                    float hx0 = frameX((uint32_t)stickSelBegin), hx1 = frameX((uint32_t)stickSelEnd);
                    dl->AddRectFilled(ImVec2(hx0, stickTop), ImVec2(hx1, stickBot), IM_COL32(120, 180, 255, 45));
                    dl->AddRect(ImVec2(hx0, stickTop), ImVec2(hx1, stickBot), IM_COL32(150, 200, 255, 180));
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
                // cursor over the Stick lane, inside a selected span -> grabbing it starts a time-shift drag
                const int mouseF = mouseFrame();
                const bool overStickSel = stickSelBegin >= 0 && stickSelEnd > stickSelBegin &&
                                          mouse.y >= stickTop && mouse.y <= stickBot && mouseF >= stickSelBegin &&
                                          mouseF < stickSelEnd;
                if (canvasHovered && inRuler && hoverChild < 0) {
                    ImGui::SetTooltip("frame %d", mouseFrame()); // numeric echo while aiming a scrub
                }

                if (canvasHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && mouseRow >= 0 &&
                    view.lengthFrames > 0) {
                    // Double-click a button row to drop a 1-frame note (press) for that button.
                    uint32_t f = (uint32_t)mouseFrame();
                    if (f >= view.lengthFrames) {
                        f = view.lengthFrames - 1;
                    }
                    editGuard();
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
                                // a selected stick span rides along with the clip group
                                dragHasStick = stickSelBegin >= 0 && stickSelEnd > stickSelBegin;
                                if (dragHasStick) {
                                    dragStickX0 = view.stickX;
                                    dragStickY0 = view.stickY;
                                    dragStickB0 = stickSelBegin;
                                    dragStickE0 = stickSelEnd;
                                }
                            }
                        }
                    } else if (overStickSel) {
                        // grab the selected stick span to slide it in time (carries any selected clips along)
                        dragMode = 1;
                        dragMouseStartX = mouse.x;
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
                        dragHasStick = true;
                        dragStickX0 = view.stickX;
                        dragStickY0 = view.stickY;
                        dragStickB0 = stickSelBegin;
                        dragStickE0 = stickSelEnd;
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
                    editGuard();
                    view.children[dragChild].offset = (uint32_t)(no < 0 ? 0 : no);
                    dirty = true;
                }

                // group move (clips and/or a selected stick span, shifted together)
                if (dragMode == 1 && (!dragIdx.empty() || dragHasStick) &&
                    ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    int d = (int)((mouse.x - dragMouseStartX) / pxPerFrame);
                    // combined extent of everything being moved, so the shared delta keeps it in [0, length]
                    bool haveExtent = false;
                    int minStart = 0, maxEnd = 0;
                    auto extend = [&](int s, int e) {
                        if (!haveExtent) {
                            minStart = s;
                            maxEnd = e;
                            haveExtent = true;
                        } else {
                            if (s < minStart) {
                                minStart = s;
                            }
                            if (e > maxEnd) {
                                maxEnd = e;
                            }
                        }
                    };
                    for (size_t k = 0; k < dragIdx.size(); k++) {
                        extend((int)dragS0[k], (int)dragE0[k]);
                    }
                    if (dragHasStick) {
                        extend(dragStickB0, dragStickE0);
                    }
                    if (haveExtent) {
                        if (minStart + d < 0) {
                            d = -minStart;
                        }
                        if (maxEnd + d > (int)view.lengthFrames) {
                            d = (int)view.lengthFrames - maxEnd;
                        }
                        editGuard();
                        for (size_t k = 0; k < dragIdx.size(); k++) {
                            int ci = dragIdx[k];
                            if (ci >= 0 && ci < (int)view.clips.size()) {
                                view.clips[ci].startFrame = (uint32_t)((int)dragS0[k] + d);
                                view.clips[ci].endFrame = (uint32_t)((int)dragE0[k] + d);
                            }
                        }
                        if (dragHasStick) {
                            // recompute from the pre-drag arrays each frame so the shift never compounds: the
                            // source span moves to [b+d, e+d), vacated source frames go neutral (cut/paste).
                            view.stickX = dragStickX0;
                            view.stickY = dragStickY0;
                            for (int f = dragStickB0; f < dragStickE0 && f < (int)view.stickX.size(); f++) {
                                if (f >= 0) {
                                    view.stickX[f] = 0;
                                    view.stickY[f] = 0;
                                }
                            }
                            for (int f = dragStickB0; f < dragStickE0; f++) {
                                int df = f + d;
                                if (df >= 0 && df < (int)view.stickX.size() && f >= 0 &&
                                    f < (int)dragStickX0.size()) {
                                    view.stickX[df] = dragStickX0[f];
                                    view.stickY[df] = dragStickY0[f];
                                }
                            }
                            stickSelBegin = dragStickB0 + d; // keep the highlight on the moved span
                            stickSelEnd = dragStickE0 + d;
                        }
                        dirty = true;
                    }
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
                    editGuard();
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
                        // also grab the Stick lane span when the marquee covers it
                        if (view.lengthFrames > 0 && !(by1 < stickTop || by0 > stickBot)) {
                            int sf0 = (int)((bx0 - p0.x) / pxPerFrame);
                            int sf1 = (int)((bx1 - p0.x) / pxPerFrame) + 1;
                            if (sf0 < 0) {
                                sf0 = 0;
                            }
                            if (sf1 > (int)view.lengthFrames) {
                                sf1 = (int)view.lengthFrames;
                            }
                            stickSelBegin = (sf1 > sf0) ? sf0 : -1;
                            stickSelEnd = (sf1 > sf0) ? sf1 : -1;
                        } else {
                            stickSelBegin = stickSelEnd = -1;
                        }
                    }
                }

                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (boxSelecting && !boxIsDrag) {
                        // click in empty grid (no drag): clear selection (unless Ctrl) and scrub there
                        if (!ctrl) {
                            selectedClips.clear();
                            selectedClip = -1;
                            stickSelBegin = stickSelEnd = -1;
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
                    dragHasStick = false;
                    dragStickX0.clear();
                    dragStickY0.clear();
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
                        editGuard();
                        view.children.push_back(r);
                        selectedChild = (int)view.children.size() - 1;
                        dirty = true;
                    }
                    ImGui::EndDragDropTarget();
                }

                // Ctrl+wheel: zoom anchored at the cursor (the frame under the mouse stays put). Applied at the
                // end of the pass so this frame draws consistently; the new zoom takes effect next frame.
                if (canvasHovered && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f) {
                    const float frameUnderMouse = (mouse.x - p0.x) / pxPerFrame;
                    const float oldPx = pxPerFrame;
                    pxPerFrame *= ImGui::GetIO().MouseWheel > 0.0f ? 1.2f : (1.0f / 1.2f);
                    pxPerFrame = pxPerFrame < 2.0f ? 2.0f : (pxPerFrame > 30.0f ? 30.0f : pxPerFrame);
                    if (pxPerFrame != oldPx) {
                        ImGui::SetScrollX(ImGui::GetScrollX() + frameUnderMouse * (pxPerFrame - oldPx));
                    }
                }
            }
            ImGui::EndChild();

            // Delete key removes the whole selection (clips erased, stick span cleared to neutral).
            if ((!selectedClips.empty() || (stickSelBegin >= 0 && stickSelEnd > stickSelBegin)) &&
                !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                deleteSelection();
            }

            // Arrow keys nudge the selection (clips, or else the selected chain block); Shift = 10 frames.
            if (!ImGui::IsAnyItemActive() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                int nudge = 0;
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
                    nudge = -1;
                } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
                    nudge = 1;
                }
                if (nudge != 0 && ImGui::GetIO().KeyShift) {
                    nudge *= 10;
                }
                const bool hasStickSel = stickSelBegin >= 0 && stickSelEnd > stickSelBegin;
                if (nudge != 0 && (!selectedClips.empty() || hasStickSel)) {
                    int minStart = (int)view.lengthFrames, maxEnd = 0; // clamp the shared delta like group-drag
                    for (int s : selectedClips) {
                        if (s >= 0 && s < (int)view.clips.size()) {
                            minStart = (int)view.clips[s].startFrame < minStart ? (int)view.clips[s].startFrame
                                                                                : minStart;
                            maxEnd = (int)view.clips[s].endFrame > maxEnd ? (int)view.clips[s].endFrame : maxEnd;
                        }
                    }
                    if (hasStickSel) {
                        minStart = stickSelBegin < minStart ? stickSelBegin : minStart;
                        maxEnd = stickSelEnd > maxEnd ? stickSelEnd : maxEnd;
                    }
                    if (minStart + nudge < 0) {
                        nudge = -minStart;
                    }
                    if (maxEnd + nudge > (int)view.lengthFrames) {
                        nudge = (int)view.lengthFrames - maxEnd;
                    }
                    if (nudge != 0) {
                        editGuard();
                        for (int s : selectedClips) {
                            if (s >= 0 && s < (int)view.clips.size()) {
                                view.clips[s].startFrame = (uint32_t)((int)view.clips[s].startFrame + nudge);
                                view.clips[s].endFrame = (uint32_t)((int)view.clips[s].endFrame + nudge);
                            }
                        }
                        if (hasStickSel) {
                            // cut/paste the stick span by `nudge`, leaving the vacated source neutral
                            std::vector<int8_t> sx0 = view.stickX, sy0 = view.stickY;
                            for (int f = stickSelBegin; f < stickSelEnd && f < (int)view.stickX.size(); f++) {
                                if (f >= 0) {
                                    view.stickX[f] = 0;
                                    view.stickY[f] = 0;
                                }
                            }
                            for (int f = stickSelBegin; f < stickSelEnd; f++) {
                                int df = f + nudge;
                                if (df >= 0 && df < (int)view.stickX.size() && f >= 0 && f < (int)sx0.size()) {
                                    view.stickX[df] = sx0[f];
                                    view.stickY[df] = sy0[f];
                                }
                            }
                            stickSelBegin += nudge;
                            stickSelEnd += nudge;
                        }
                        dirty = true;
                    }
                } else if (nudge != 0 && selectedChild >= 0 && selectedChild < (int)view.children.size()) {
                    int no = (int)view.children[selectedChild].offset + nudge;
                    editGuard();
                    view.children[selectedChild].offset = (uint32_t)(no < 0 ? 0 : no);
                    dirty = true;
                }

                // Ctrl+S saves; Ctrl+Z undoes the last edit gesture.
                if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
                    saveEdits();
                }
                if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false) && !undoStack.empty()) {
                    EditSnapshot& snap = undoStack.back();
                    view.clips = std::move(snap.clips);
                    view.children = std::move(snap.children);
                    view.stickX = std::move(snap.stickX);
                    view.stickY = std::move(snap.stickY);
                    dirty = snap.wasDirty;
                    undoStack.pop_back();
                    selectedClip = -1; // indices may no longer exist in the restored state
                    selectedClips.clear();
                    selectedChild = -1;
                    stickSelBegin = stickSelEnd = -1;
                    gestureUndoPushed = false;
                }
            }

            if (!selectedClips.empty() || (stickSelBegin >= 0 && stickSelEnd > stickSelBegin)) {
                std::string sel;
                if (!selectedClips.empty()) {
                    sel = std::to_string((int)selectedClips.size()) + " clip(s)";
                }
                if (stickSelBegin >= 0 && stickSelEnd > stickSelBegin) {
                    if (!sel.empty()) {
                        sel += " + ";
                    }
                    sel += "stick " + std::to_string(stickSelBegin) + "-" + std::to_string(stickSelEnd) + " (" +
                           std::to_string(stickSelEnd - stickSelBegin) + "f)";
                }
                ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "%s selected", sel.c_str());
            }
            ImGui::TextDisabled("(?) Timeline controls");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip(
                    "Click a clip to select it; Ctrl+click toggles; drag the empty grid to box-select (Ctrl adds).\n"
                    "Drag a selected clip to move the group; drag its right edge to resize.\n"
                    "Double-click a button row to drop a 1-frame clip.\n"
                    "Box-select over the Stick lane to grab a span of stick frames; drag the highlighted span (or a\n"
                    "selected clip) to shift it in time -- vacated stick frames go neutral. Delete clears the span.\n"
                    "Left/Right arrows nudge the selection 1 frame (Shift = 10); Delete removes it; Ctrl+Z undoes.\n"
                    "Drag the top ruler (or click empty grid) to scrub; Ctrl+wheel zooms at the cursor.\n"
                    "Chain blocks sit in the lanes below the buttons: drag to slide, right-click for options.\n"
                    "Stick lane: green = Y, orange = X. Ctrl+S saves.");
            }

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
                    editGuard();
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
                    editGuard();
                    c.endFrame = (uint32_t)e;
                    dirty = true;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(%d frames held)", (int)c.endFrame - (int)c.startFrame);
            }

            // --- Length: extend / crop / trim ---
            if (ImGui::CollapsingHeader("Length (extend / crop / trim)")) {
                ImGui::TextDisabled("These write the file immediately -- and first COMMIT any unsaved edits.");
                static int cropStart = 0, cropEnd = 0;
                if (cropEnd <= 0 || cropEnd > (int)view.lengthFrames) {
                    cropEnd = (int)view.lengthFrames;
                }
                if (cropStart < 0) {
                    cropStart = 0;
                }
                auto doCrop = [&](uint32_t s, uint32_t e) {
                    // Save current edits first, then crop the file, then reload the cropped result.
                    if (!saveEdits()) {
                        return; // don't crop a file we couldn't commit the pending edits to
                    }
                    if (SohSaveAnywhere::Macro_Crop(editSlot, s, e)) {
                        openMacroInEditor(editSlot);
                        stickFrame = 0;
                        cropStart = 0;
                        cropEnd = (int)view.lengthFrames;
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
                    if (saveEdits() && SohSaveAnywhere::Macro_Extend(editSlot, (uint32_t)addFrames)) {
                        openMacroInEditor(editSlot);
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
                    editGuard();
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
                    editGuard();
                    view.stickX[stickFrame] = (int8_t)sx;
                    dirty = true;
                }
                ImGui::SetNextItemWidth(170.0f);
                if (ImGui::SliderInt("Y", &sy, -128, 127)) {
                    editGuard();
                    view.stickY[stickFrame] = (int8_t)sy;
                    dirty = true;
                }
                if (ImGui::Button("Neutral (0,0)")) {
                    editGuard();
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
                    if (b <= a) {
                        return;
                    }
                    editGuard();
                    for (int f = a; f < b; f++) {
                        view.stickX[f] = (int8_t)sx;
                        view.stickY[f] = (int8_t)sy;
                    }
                    dirty = true;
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
                        editGuard();
                        ch.offset = (uint32_t)(off < 0 ? 0 : off);
                        dirty = true;
                    }
                    if (ImGui::Button("Remove block")) {
                        editGuard();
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
