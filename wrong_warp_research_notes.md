# OoT Wrong Warp Research Notes (SoH codebase)

Curated findings from code-level investigation, June 2026. Companion files:
- `ww_analysis.py` — regenerates the full entrance-math sweep from `soh/include/tables/entrance_table.h`
- `wrong_warp_analysis.md` — generated output: all mechanism destinations + full 127-row FW-class sweep

All line numbers refer to the `savestates-9.2.3` branch.

---

## 1. Engine model

A wrong warp = a pending cutscene index surviving while something else rewrites the base entrance.

- **Resolution math** (`z_play.c:441-495`): `Play_Init` copies `nextCutsceneIndex` → `cutsceneIndex` and resets the former to `0xFFEF`. If `cutsceneIndex >= 0xFFF0`, `sceneSetupIndex = 4 + (cutsceneIndex & 0xF)`, and the game spawns `gEntranceTable[entranceIndex + sceneSetupIndex]`. **No bounds check** — index past 0x613 reads adjacent memory (N64: garbage; SoH: OOB C-array read, different behavior).
- **Pending-index lifetime**: only two writers reset `nextCutsceneIndex`: consumption at `z_play.c:443` and file-select load (`z_file_choose.c:2553`). Nothing in SoH sanitizes it mid-game. It survives death, game over, respawns, and savestates.
- **Crash rule** (`z_scene.c:427-446`): alt-header entry NULL → falls through to default (child-day) header. Alt-header *list shorter than the requested layer* → garbage pointer → crash. Scene headers live in OTR data, not source — per-destination crash behavior must be tested, not derived.
- **Conditional redirects** (`z_demo.c:2212-2261`, `Cutscene_HandleConditionalTriggers`): run at `Play_Init` *before* layer resolution, gated `respawnFlag <= 0 && cutsceneIndex < 0xFFF0` — skipped during a wrong-warp load itself, but can redirect subsequent loads (Requiem at Colossus outside-temple, Nocturne at Kak gate, Ganon-boss-scene collapse redirect, LACS at ToT).
- **Cutscene pointer**: `play->csCtx.segment` deliberately never sanitized in SoH (see comment `valueViewer.cpp:57`). Determines *what plays* when the destination layer expects a cutscene.

## 2. Validated baseline (proves the model + table)

Every documented warp reproduces exactly from the entrance table:

| Documented warp | Computed | |
|---|---|---|
| Deku death warp | `ENTR_DEKU_TREE_ENTRANCE` 0x000 +5 → 0x005 Dodongo's Cavern | ✓ |
| DC death warp | 0x004 +5 → 0x009 GTG | ✓ |
| Fire death warp | 0x165 +7 → 0x16C Forest Temple | ✓ |
| Ganondoor (Deku boss door) | `ENTR_DEKU_TREE_BOSS_DOOR` 0x252 +5 → 0x257 Tower Collapse Interior spawn 3 | ✓ |
| DC boss door | 0x0C5 +5 → 0x0CA Know-It-All Bros | ✓ |
| Fire boss door | 0x175 +7 → 0x17C Tower Collapse Interior spawn 0 | ✓ |
| Deku invalid-trade | boss-room entrance 0x40F +5 → 0x414 Shadow Temple boss (Bongo) | ✓ |
| DC invalid-trade | 0x40B +5 → 0x410 Deku boss (Gohma) | ✓ |
| Fire invalid-trade | 0x305 +7 → 0x30C Lake Hylia | ✓ |

**New rows missing from community tables** (computed, untested):
- **Jabu boss door** 0x407 +4 → 0x40B **King Dodongo's boss room** (Jabu's warp sets `0xFFF0` *every* visit, `z_door_warp1.c:647-655`)
- **Jabu boss-room last-entrance** (invalid trade / Wallmaster / drown) 0x301 +4 → 0x305 **Volvagia's boss room**
- Jabu death warp 0x028 +4 → 0x02C = Jabu's own layer-4 (self-warp; explains why it was never documented)

## 3. Trigger inventory — every `nextCutsceneIndex = 0xFFFx` setter

The four blue warps (`z_door_warp1.c:525-850`): Deku `0xFFF1`(+5), DC `0xFFF1`(+5), Jabu `0xFFF0`(+4, unconditional), Fire `0xFFF3`(+7). Adult medallion warps set 0 → no warp potential.

**Undocumented setters** (all set entrance + index + transition on one frame):

| Trigger | Sets | Transition (window) | Player lock | Scene time |
|---|---|---|---|---|
| Silver Gauntlets / Nabooru capture, `z_player.c:14215-14223` (VB_PLAY_NABOORU_CAPTURED_CS) | Colossus east exit + `0xFFF1` | SANDSTORM_END (~44 f, longest of the class) | `Player_TryCsAction(NULL, 8)` | moving |
| **Malon Epona's Song, `z_en_ma1.c:409-420`** | `ENTR_LON_LON_RANCH_ENTRANCE` 0x157 + `0xFFF1` | circle wipe TCS_FAST (~10-15 f) | **NONE — player left in ocarina action** | verify (likely frozen) |
| Ingo race win, `z_en_in.c:429-444` (index 2) | LLR 0x157 + `0xFFF0` | caller-passed | cs action via race flow | verify |
| Adult Malon, `z_en_ma3.c:114-127` | LLR 0x157 + `0xFFF0` | circle fast | none visible (textbox-driven) | verify |
| HBA archery start, `z_en_ge1.c:590-623` | GF east exit 0x129 + `0xFFF0` | circle fast | `SetCsActionWithHaltedActors(1)` / freezeTimer on horse | moving |
| Zelda flees drawbridge, `z_bg_spot00_hanebasi.c:215-232` (walk-in zone: 3 stones, child, `!Play_InCsMode`) | HF past-bridge 0x0CD + `0xFFF1` | FADE_BLACK_FAST (~7 f) | `SetCsActionWithHaltedActors(8)` | moving |
| Zelda courtyard vision, `z_en_zl4.c:779-787` | `ENTR_CUTSCENE_MAP_0` + **`0xFFF7`** (+11!) | FADE_WHITE (~20 f) | scripted talk state | frozen |
| Ganon defeated, `z_boss_ganon2.c:1861` | + `0xFFF2` (+6) | — | scripted | — |
| SoH-only: BossRush.cpp:500 (`0xFFF2`), rando hook_handlers.cpp:518 (`0xFFF1`), :2635 (`0xFFF2`) | — | — | — | — |

Cutscene terminator destinations (`z_demo.c:586+`) are the full list of scripted `cutsceneIndex = 0xFFFx` loads — the donor pool for cutscene-pointer manipulation.

## 4. The gate architecture (core finding)

**Why blue warps are the only documented triggers:** their variable-set is timer-driven (`z_door_warp1.c:525`), giving a long **pre-trigger window** (rise ~100 f, transition still OFF, no pending index) in which the player can legally enter a parallel state (ocarina out, pause open, timer mid-expiry, boss door, taking damage). Textbox/zone triggers fuse trigger + player-lock + transition into one frame, then these gates seal the post-trigger window:

| Interrupt | Gate | Where |
|---|---|---|
| Damage/death | hit processing returns if `csAction != 0` | `z_player.c:4853-4856` |
| Ocarina/items | `csAction != 0` forces `Player_Action_CsAction` | `z_player.c:12117-12124` |
| Pause/FW | needs transition OFF **and `cutsceneIndex/nextCutsceneIndex < 0xFFF0`** (pending index itself locks pause!) | `z_kaleido_setup.c:15-17` |
| Void out | needs `transitionTrigger == OFF` | `z_player.c:5229` |
| Scene exits | needs `csAction == 0` + no transition | `z_player.c:5125-5126` |
| Trade timer countdown | frozen while `msgMode != NONE`, transition pending, or `Play_InCsMode` | `z_parameter.c:5951-5956` |

**The ungated writers** (run regardless of csAction/pause/transition):
1. **Trade-timer expiry block** `z_parameter.c:5910-5948`: fires when `subTimerState == SUBTIMER_STATE_RESPAWN && Message_GetState == TEXT_STATE_EVENT`, no input needed. Spoiling item → `nextEntranceIndex = spoilingItemEntrances[]` (`ENTR_LOST_WOODS_2`, `ENTR_ZORAS_DOMAIN_3`×2, :5124). Invalid item → entrance untouched. Expiry itself (`z_parameter.c:6215-6225`) starts textbox 0x71B0 + seizes player with csAction 8.
2. **Sun's Song handler** `z_parameter.c:6851+`: outer gate is *only* `sunsSongState != SUNSSONG_INACTIVE`. In **time-frozen scenes** (`envCtx.timeIncrement == 0`, room not type-1, `restrictions.sunsSong != 3`): writes `play->nextEntranceIndex = gSaveContext.entranceIndex` + `respawnFlag = -2` + `transitionTrigger = START` (:6899-6907). In time-moving scenes: speed-time only, no write. `SUNSSONG_START` is set ungated by the Oceff_Spot effect actor on death (`z_oceff_spot.c:84-92`).
3. **Message system generally**: `Message_Update` runs through transitions (only pause/game-over divert, `z_play.c:1275-1283`). Warp-song entrance write, however, is consumed in the player's *ocarina action* (`z_player.c:14332-14348`, `ocarinaMode == OCARINA_MODE_02` → respawn[RETURN] + Demo_Kankyo/`Environment_WarpSongLeave`) — requires the ocarina action to be active.

**Respawn-class entrance writers** (all preserve the pending index): kaleido game-over boss-room remap (`z_kaleido_scope_PAL.c:4720-4751` — boss rooms → dungeon entrances, then `Play_TriggerRespawn`); `Play_LoadToLastEntrance` (`z_play.c:2143` — game-over continue, Wallmaster `z_en_wallmas.c:504`, drowning `z_player.c:4750`, Bg_Relay_Objects, En_Eg; Ganon-collapse and HF special cases); void-out (`z_play.c:2134`, respawn[DOWN]); FW return (`z_player.c:15254-15263`, respawnFlag 3, skips conditional triggers); Sun's Song block above.

## 5. Transition windows

`transFadeDuration` set at `z_play.c:871-881`, consumed at `R_UPDATE_RATE` (3) per frame:

| Type | Window | Used by |
|---|---|---|
| FADE_WHITE_SLOW (150) | ~50 f | blue warps |
| SANDSTORM_END (alpha ramp ±9/f, snap <9; commit at `envA == 255`, `z_play.c:1082` + `z_kankyo.c:2370-2385`) | ~44 f | Nabooru trigger |
| FADE_BLACK/WHITE (60), FILL (hard 20) | ~20 f | most |
| FAST fades (20) / circle TCS_FAST | ~7-15 f | Malon, drawbridge, etc. |

**Important**: the transition state machine in `Play_Update` (`z_play.c:739/816`) ticks **unconditionally** — not gated by pause, game over, or msgMode. The load commits with whatever `play->nextEntranceIndex` holds at commit time. The sandstorm ramp uniquely advances in a *draw* function (`Environment_DrawSandstorm`) — only on rendered frames.

## 6. Open question #1 — the death race

Can a death beat an already-started transition (death → game-over prompt → Continue's entrance overwrite landing before the commit)? Unresolved:
- Nothing in z_player/z_game_over cancels a transition.
- Empirical (this session): editing health to 0 post-trigger did **nothing** — raw `gSaveContext.health = 0` bypasses the damage pipeline, and in csAction the death check never runs. The sandstorm committed vanilla (`Cutscene_HandleConditionalTriggers - entranceIndex: 0x123 cutsceneIndex: 0xfff1` in log = normal Nabooru load).
- Documented blue-warp death warps prove death wins *somewhere* in the pipeline against the 50 f slow fade — the freeze mechanism is not yet located in code.
- **Decisive experiment**: savestate on a blue warp after its variables set, frame-advance a real (damage-pipeline) death, watch transition mode/`nextEntranceIndex`/game-over state per frame. Whatever rule emerges applies to all post-trigger windows.

## 7. Song Storage — TESTED, DISCARDED (June 2026)

The classic console trick (ocarina dive over void, play song, void before the textbox) **could not be reproduced in SoH by manual testing. Do not build routes on stored-song discharge.** The code-side interrupt point looked intact (cleanup at `z_message_PAL.c:3651`/`:3762` is skippable by a void), but the storage latch evidently lives in audio/message internals that SoH's reimplemented audio layer does not preserve. If this ever matters again, the open sub-questions were: where the latch lives on console (msgCtx is wiped per play by `Message_Init`, so it must be audio-side globals or message statics) and whether SoH could/should restore it for vanilla-faithfulness — but as of now the trick is dead here.

Surviving facts (independent of storage, still true in code):
- The Sun's Song handler chain is ungated (§4): `SUNSSONG_START` is set by the Oceff_Spot actor **with a delay** after the song (`z_oceff_spot.c:87`), consumed by `z_parameter.c:6899` with no transition/csAction gate. The only delivery into a warp window is direct ocarina access — i.e., blue-warp-class *pre-trigger* windows via Ocarina Items — which is consistent with already-documented Sun's Song wrong-warp tech. No new reach without storage.
- Warp-song entrance writes need the player ocarina action (`z_player.c:14332`); same conclusion.

## 8. Malon's Epona's Song trigger — deep dive

### Flow anatomy (`z_en_ma1.c`)
1. Pre-state: child, ranch, `EVENTCHKINF_INVITED_TO_SING_WITH_CHILD_MALON`. (Note: Malon also offers the **Weird Egg GetItem** in her castle flow, `:344-351` — a GetItem textbox in the same actor, possible storage vehicle in other experiments.)
2. `func_80AA0F44:376-388` — player approaches with ocarina (`PLAYER_STATE2_ATTEMPT_PLAY_FOR_ACTOR`) → textbox **0x2061** → `func_80AA106C`
3. `func_80AA106C:391-399` — talk advances → `OCARINA_ACTION_TEACH_EPONA` (Malon demonstrates)
4. `func_80AA10EC:401-407` — `TEXT_STATE_SONG_DEMO_DONE` → `OCARINA_ACTION_PLAYBACK_EPONA` (player plays it back)
5. `func_80AA1150:409-420` — first frame `ocarinaMode == OCARINA_MODE_03`: **`nextEntranceIndex = 0x157` + `nextCutsceneIndex = 0xFFF1` + circle-wipe transition. No `Player_SetCsAction`. Malon → `EnMa1_DoNothing`.**

### Why it's unique
It is the **only known 0xFFFx trigger that never seizes the player**. At trigger time Link is in the ocarina (play-for-actor) action; z_player has **no handler for `OCARINA_MODE_03`** (verified — zero references), and Malon never advances the mode, so Link stays parked in the ocarina action for the entire ~10-15 frame wipe. Consequences:
- `csAction == 0` → the damage gate (`z_player.c:4853`) does **not** apply. Link should be hittable during the fade (consistent with ocarina-interrupt-by-damage behavior elsewhere).
- No control: ocarina action without a mode handler = no inputs processed. Pause/void/exits remain transition-gated anyway.

### Interrupt analysis
- **Damage→death**: only vanilla damage source in child-day LLR is an angered cucco swarm (needs verification that swarm attacks persist through the teach). Even if a lethal hit lands in the wipe, the ~10-15 f window vs the death sequence makes the §6 race maximally unfavorable — death after commit arrives dead at LLR layer 5 (its own curious state, but no warp). **Blocked on the death race.**
- ~~Stored Sun's Song delivery~~ — dead with song storage (§7). And there is no in-window song route: the `OCARINA_ACTION_PLAYBACK_EPONA` flow only recognizes the target song, so Sun's Song cannot be played mid-teach.
- **Trade timer**: adult-only slot; child context requires RBA-class setup. Even then: timer must expire pre-textbox (countdown gates, §4), which warps you immediately — same dead end as other textbox triggers.
- **SoH lab**: console `entrance` command or savestate-restored `entranceIndex` during the wipe → any base. Use to characterize destinations below regardless of vanilla viability.

### Destination menu (base = last-used LLR entrance, +5, dest loads layer 5)
| How you entered LLR | Base | Destination |
|---|---|---|
| Main gate (HF) | 0x157 | 0x15C LLR layer 5 — the trigger's own normal dest (no-op) |
| Exit Talon's house | 0x378 | 0x37D **Goron Shop** |
| Exit stables | 0x42F | 0x434 **Mido's House** |
| Exit cucco tower | 0x5D4 | 0x5D9 **Ice Cavern spawn 1** |
| LLR_1 (0x2AE, Ingo-era?) | — | 0x2B3 **Shadow Temple spawn 1** (+4 variant hits 0x2B2 `ENTR_SHADOW_TEMPLE_BOSS_DOOR`) |
| LLR_7 (0x4CE) | — | 0x4D3 Lost Woods spawn 5 |
| LLR_9 (0x55C) | — | 0x561 Lake Hylia spawn 7 (underwater-shortcut area) |

Practical child-era bases are the four building/gate entrances; **tower-exit → Ice Cavern** is the headline. Whether each dest crashes (layer-5 header existence) or what cutscene the stale pointer plays: test with `cs_capture`/`cs_plant`/`cs_index` + Clear Cutscene Pointer.

Adjacent rows from the same family: Ingo win / adult Malon (`0xFFF0`, +4): tower-exit+4 → `ENTR_ICE_CAVERN_1`, stables+4 → Mido's, LLR_9+4 → `ENTR_LAKE_HYLIA_UNDERWATER_SHORTCUT`. Same lab applies; Ingo's window has the racing/horse state on top.

Rando note: `hook_handlers.cpp:518` sets `0xFFF1` for the rando equivalent; the vanilla trigger has no VB gate, so it fires in SoH vanilla unchanged.

## 9. Other computed destination menus (see wrong_warp_analysis.md for all 127 rows)

- Gerudo Fortress (+4, HBA trigger): GF_3 → **Hyrule Castle rainbow-bridge spawn**; GF_8 → Temple of Time spawn 2; GF_17 → Market; GF_18 → Grottos 13.
- Hyrule Field (+5, drawbridge trigger): HF_13 → Castle courtyard (guards, night); HF_14 → Great Fairy (Magic); HF_15 → DMT spawn 5; HF_17 → Grottos 1; rocky-path → Kakariko 1.
- Desert Colossus (+5, Nabooru trigger): Great-Fairy-exit → **Graveyard spawn 8**; Colossus_6 → HF spawn 6; Spirit-blue-warp base 0x610 → **out of table**.
- Courtyard (+11, Zl4 0xFFF7): courtyard_0 → **King Dodongo's boss room**.
- FW-class standouts: Kak_13 +4 → **Ganon fight**; GTG entrance +4/5/7 → **Phantom Ganon**; Wasteland east +any → Tower Collapse Interior; ToT_2 +4 → Chamber of Sages spawn 1; Water Temple entrance +any → deleted scene `UNUSED_6E` (crash).

## 10. Crash from testing (resolved)

Assert `ucode < ucode_max` (`libultraship/src/fast/interpreter.cpp:4163`, via `gfx_step:4201`) = interpreter walked a display list into freed/zeroed memory and hit a fake `G_LOAD_UCODE`. Happened on frame 1 of the Colossus layer-5 load in a session that was adult + health-0 + savestate-derived; **vanilla reload of the same layer works**. The `gLinkAdultKokiriTunicSkel` log spam is benign (custom-model probe, `Skeleton.cpp:144`). If it recurs: hit Retry under VS for the native callstack; the submitter above `gfx_set_ucode_handler` names the culprit.

## 11. Experiment ladder (priority order)

~~Song storage items removed — tested and discarded (§7).~~

1. **Death race calibration** (§6) — now the single live vanilla question; it unblocks or kills every post-trigger window. Blue warp + real damage-pipeline death, frame-advanced; watch transition mode / `nextEntranceIndex` / game-over state per frame.
2. **Malon lab** (§8): savestate-driven entrance swaps (or console `entrance`) during the wipe to characterize the Ice Cavern / Goron Shop / Mido's House layer-5 landings; cucco-swarm damage feasibility in the wipe if the death race comes back winnable.
3. **Jabu rows** (§2): boss door → King Dodongo's room; Barinade-room last-entrance mechanisms (Wallmaster/drown/invalid-trade) → Volvagia.
4. Characterize Nabooru window damage immunity precisely (which damage classes, if any, pierce csAction 8 — explosions AC vs AT, floor damage, etc.).

## 12. Tooling

- Console: `cs_capture` / `cs_plant` / `cs_index FFFx` / `entrance` (debugconsole.cpp); recipe comment at :1670.
- Value viewer: cutscene pointer display + injection (valueViewer.cpp:239+); `Clear Cutscene Pointer` button → `GameInteractor::RawAction::ClearCutscenePointer`.
- Savestates branch: frame advance during macro playback; savestates preserve `nextCutsceneIndex`/`entranceIndex` (SaveManager.cpp:2623).
- `python ww_analysis.py` regenerates all tables after entrance-table edits.
- Warning: "Skip Story Cutscenes" / entrance rando kill blue-warp triggers at the source (`SkipBlueWarp.cpp` makes `VB_PLAY_BLUE_WARP_CS` return false → cutscene 0). Test with vanilla settings.
