# Save-state system: state of play

Audit date: 2026-08-21, branch `savestates-9.2.3`. Run `python tools/savestate_audit/audit.py` from the repo
root to regenerate the numbers below.

## The goal

Emulator-style save states: restoring a slot should reproduce the scene exactly, with no drift in anything the
player can observe or that a trick depends on.

## The bug class

An emulator snapshots the whole address space, so completeness is automatic. This system snapshots two heaps
(`gSystemHeap` 4 MB, `gAudioHeap` 0x380000) and then hand-enumerates individual globals that live outside
them, in the executable's data segment.

Everything at file scope in the decomp is such a global. A heap `memcpy` cannot reach it, so a restored actor
runs against present-tense values. Every save-state crash traced so far is an instance:

| symptom | out-of-heap state that caused it |
| --- | --- |
| Bongo Bongo null deref in `BossSst_UpdateHead` | `sHead` / `sHands[]` cross-actor pointers |
| Barinade crash in `Play_ClearCamera` | `sCsCamera` sub-camera id |
| `numLoaded` hits the 255 assert | ActorDB per-overlay instance counters |
| heap corruption after several loads | `gSystemArena.head` / `.start` allocator roots |
| doors stuck open, flags surviving a reload | scene flags flushed on teardown |
| audio breaking on scene load | `gAudioSpecId`, seq command ring, reverb globals |

## Where coverage actually stands

```
439 names captured
398 runtime-written file-scope variables still uncaptured
      code      275
      overlays   86
      other      37
```

**~52%.** That is *after* a pass that added 200 overlay statics in one go. The enumeration is not converging:
each sweep finds hundreds more, and every newly captured global needs a `static` removed, an `extern`, a
struct field, and two mirrored assignment lines kept in sync by hand forever.

The 398 are not exotic. They include Morpha's RNG seeds (`sBossGanonSeed1..3` in `z_boss_mo.c`), five of the
six `sKankyoIsSpawned` flags, and En_Ko's `sHead` — all skipped only because the name collides with another
overlay's, which a single `extern` cannot disambiguate.

## The measured alternative

Total `.data` + `.bss` across all 687 decomp translation units: **655,415 bytes (0.63 MB)**. That is every
global and static in the decomp, captured or not. A slot currently costs ~7.5 MB, so complete coverage is a
**+8% size increase** — and it deletes the allowlist, the `static` removals, the extern list and the mirrored
save/load functions.

MSVC can place them contiguously with no per-variable annotation. Verified on this toolchain:

```c
#pragma data_seg(".gamedat")
#pragma bss_seg(".gamebss")
```

applied as a forced include (`/FI`) to the decomp source list only. A test TU put initialised data *and*
`static` data in `.gamedat`, uninitialised in `.gamebss`, and left `const` in `.rdata` — const is immutable
and correctly excluded. The linker merges same-named sections across objects, so the final image holds two
contiguous ranges containing exactly the decomp globals. Locate them at runtime by walking the PE section
headers from `GetModuleHandle(NULL)`, then snapshot and restore the ranges wholesale.

This inverts the design from an **allowlist** (default = missed, silently wrong) to a **denylist** (default =
captured, correct for game state). That inversion is the point; it is what every reference emulator does.

### What still needs hand-holding

A small denylist of host-owned state that must *not* be rolled back — it would be captured before the bulk
restore and written back after:

- the padmgr input accumulator (rolling it back re-delivers or eats inputs)
- anything holding a pointer into C++-owned memory that is not snapshotted (`ResourceManager` resources,
  graphics buffers)
- host/OS handles and thread state

This list is short and, unlike the allowlist, failing to extend it produces a visible symptom rather than
silent drift.

### Risk note

Restoring pointers into resource-cache memory is already how the current design works (they ride inside the
heap copy), so a section snapshot does not introduce that hazard — it widens an existing one. Cross-scene
loads remain the sharp edge either way, which is why they warn and are blockable.

## SaveAnywhere is a different thing

SaveAnywhere is a save file plus a **real scene reload**: actors regenerate from the scene tables and scene
init re-runs. It can never be state-exact by construction, and should not be measured against the same bar.
Its actor block patches the difference by reconciling captured actors against what the reloaded scene spawned.

The rule there, learned from a Jabu crash: an actor may be **moved** freely, but may only be **spawned** if it
is not a constituent part of something still alive. `Actor_Spawn` leaves `parent == NULL`, and actors created
via `Actor_SpawnAsChild` dereference that parent unconditionally (`BossVa_AttachToBody` does it on its first
update). The discriminator is whether the record's parent resolved to *another captured record*: a Barinade
zapper's parent is alive and captured (skip — the body respawns it), whereas a blue warp's parent boss is dead
and absent (spawn — nothing else will bring it back). Note the blue warp is itself an `Actor_SpawnAsChild` in
most boss rooms, so "never spawn a child" would be wrong.

## Audit checks

`audit.py` runs three, and exits nonzero on the first two so it can gate a build:

- **symmetry** — every `SaveStateInfo` field must be both saved and loaded. Save and Load are two mirrored
  hand-written functions; this found `sEnFrPointers` and `sSpawnNum` saved but never restored.
- **types** — every `extern "C"` must match the real definition. A mismatch copies the wrong number of bytes.
  Ten known-safe mismatches are recorded in `TYPE_OK` with reasons, so new ones stand out.
- **coverage** — the 398 above.

### The sizing trap

`// size = 0x18` comments in the decomp are **N64** sizes. Pointers are 8 bytes on x64, so any struct holding
them is larger than the comment claims. Trusting one on `sSoundRequests` copied half an array of
pointer-bearing structs, left mixed stale pointers, and crashed; that capture was reverted. Only capture types
whose size the compiler computes: primitives, arrays of primitives, and pointers declared `void*`. The one
struct stand-in still present (`D_8016E320`) is safe only because the struct is two `u8` fields — size-exact
and pointer-free.
