#pragma once

#ifdef __cplusplus

#include <libultraship/libultraship.h>

typedef enum {
    TYPE_S8,
    TYPE_U8,
    TYPE_S16,
    TYPE_U16,
    TYPE_S32,
    TYPE_U32,
    TYPE_CHAR,
    TYPE_STRING,
    TYPE_FLOAT,
} ValueType;

typedef void* (*ValueFn)();

typedef struct {
    const char* name;
    const char* path;
    std::string prefix;
    ValueType type;
    bool requiresPlayState;
    ValueFn valueFn;
    ImVec4 color;
    bool isActive;
    bool isPrinted;
    bool typeFormat;
    uint32_t x;
    uint32_t y;
} ValueTableElement;

// Cutscene pointer injector (Value Viewer -> "Cutscene Pointer Injection"), shared so a planted pointer can be
// stored and replayed elsewhere -- Save Anywhere uses these to persist a plant across sessions.
//
// A plant is identified by POINTER IDENTITY against the injector's own string literals; csCtx.segment is never
// dereferenced, because when the cutscene system is idle it deliberately holds recycled garbage (wrong warps
// depend on that) and reading through it could fault.

// The OTR path currently planted in csCtx.segment, or NULL if the pointer isn't one of ours.
const char* CutsceneInjector_GetPlantedPath();
// Re-plant a path previously returned by the above. False if it isn't a known path or there's no play state.
bool CutsceneInjector_PlantPath(const char* path);

class ValueViewerWindow final : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void InitElement() override;
    void DrawElement() override;
    void UpdateElement() override{};
};

#endif
