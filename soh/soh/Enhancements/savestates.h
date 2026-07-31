#ifndef SAVE_STATES_H
#define SAVE_STATES_H

#include <cstdint>
#include <queue>
#include <unordered_map>
#include <memory>

enum class SaveStateReturn {
    SUCCESS,
    FAIL_INVALID_SLOT,
    FAIL_WRONG_GAMESTATE,
    FAIL_BAD_REQUEST,
};

enum class RequestType {
    SAVE,
    LOAD,
};

typedef struct SaveStateRequest {
    unsigned int slot;
    RequestType type;
} SaveStateRequest;

class SaveState;

// NOT thread-safe, and deliberately so: every entry point runs on the graph thread inside one RunFrame body --
// AddRequest from Graph_StartFrame (F5/F7) or a console handler dispatched during Graph_ProcessGfxCommands, and
// ProcessSaveStateRequests right after. Anything calling in from another thread needs its own synchronization.
class SaveStateMgr {
    friend class SaveState;

  private:
    unsigned int currentSlot;
    std::unordered_map<unsigned int, std::shared_ptr<SaveState>> states;
    std::queue<SaveStateRequest> requests;

    // Find-or-create the slot's state and snapshot into it. False on failure (OOM constructing the ~7.5 MB
    // state, or the heaps aren't up); the slot entry is erased on failure so it can't be loaded half-written.
    bool SaveToSlot(unsigned int slot);

  public:
    SaveStateReturn AddRequest(const SaveStateRequest request);
    SaveStateMgr();
    ~SaveStateMgr();

    void SetCurrentSlot(unsigned int slot);
    unsigned int GetCurrentSlot(void);

    SaveStateMgr& operator=(const SaveStateMgr& rhs) = delete;
    SaveStateMgr(const SaveStateMgr& rhs) = delete;

    void ProcessSaveStateRequests(void);

    // Synchronous, notification-free capture/restore for tooling (e.g. macro frame-reverse ring + keyframes).
    // Slots are independent of the user-facing F5/F7 slots. Return false (no-op) outside gameplay, when the
    // slot is empty (load), or when the capture failed (save) -- callers must not assume the slot is usable.
    bool QuietSave(unsigned int slot);
    bool QuietLoad(unsigned int slot);
    bool HasState(unsigned int slot);
    void EraseState(unsigned int slot);
};
extern std::shared_ptr<SaveStateMgr> gSaveStateMgr;

// Convenience wrappers around the global SaveStateMgr, so callers don't need to pull in OTRGlobals.
// All no-op safely (returning false) if the manager or play state isn't available.
namespace SaveStates {
bool QuietSave(unsigned int slot);
bool QuietLoad(unsigned int slot);
bool Has(unsigned int slot);
void Erase(unsigned int slot);
} // namespace SaveStates

#endif
