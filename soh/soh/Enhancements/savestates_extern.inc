extern "C" MtxF* sMatrixStack;
extern "C" MtxF* sCurrentMatrix;
extern "C" LightsBuffer sLightsBuffer;
extern "C" s16 sWarpTimerTarget;
extern "C" MapMarkData** sLoadedMarkDataTable;

// SOH [SaveStates] Heap-root globals.
// These BSS pointers/allocator state index into the per-scene PlayState allocation, which is
// freed and re-malloc'd on every scene transition (see graph.c RunFrame). The heap blobs are
// restored to a fixed base address, so capturing these roots keeps every pointer internally
// consistent after a load — even one taken in a different scene.
extern "C" GameState* gGameState;
extern "C" EffectSsInfo sEffectSsInfo;
extern "C" void* sKaleidoAreaPtr;
extern "C" KaleidoMgrOverlay* gKaleidoMgrCurOvl;
extern "C" u8 gBossMarkState;
extern "C" Arena sZeldaArena;

// Defined in code_800FD970.c — exposes the otherwise file-static RNG state so it can be snapshot.
extern "C" u32 Rand_GetSeed(void);

//Camera static data
extern "C" int32_t sInitRegs;
extern "C" int32_t gDbgCamEnabled;
extern "C" int32_t sDbgModeIdx;
extern "C" int16_t sNextUID;
extern "C" int32_t sCameraInterfaceFlags;
extern "C" int32_t sCameraInterfaceAlpha;
extern "C" int32_t sCameraShrinkWindowVal;
extern "C" int32_t D_8011D3AC;
extern "C" int32_t sDemo5PrevAction12Frame;
extern "C" int32_t sDemo5PrevSfxFrame;
extern "C" int32_t D_8011D3F0;
extern "C" OnePointCsFull D_8011D6AC[];
extern "C" OnePointCsFull D_8011D724[];
extern "C" OnePointCsFull D_8011D79C[];
extern "C" OnePointCsFull D_8011D83C[];
extern "C" OnePointCsFull D_8011D88C[];
extern "C" OnePointCsFull D_8011D8DC[];
extern "C" OnePointCsFull D_8011D954[];
extern "C" OnePointCsFull D_8011D9F4[]; 
extern "C" int16_t depthPhase;
extern "C" int16_t screenPlanePhase;
extern "C" int32_t sOOBTimer;
extern "C" f32 D_8015CE50;
extern "C" f32 D_8015CE54;
extern "C" CamColChk D_8015CE58;

//Gameover
extern "C" uint16_t gGameOverTimer;

// z_play.c scene-transition wipe + vis globals (file scope, outside the heap). Without these a load
// during -- or of -- a mid-wipe frame leaves gTrnsnUnkState desynced from the restored PlayState: a stuck
// flag == 3 makes Play_Draw skip the world draw entirely (black/unloaded-looking room) until the next real
// scene load. sTrnsnUnk's internal buffers are system-arena allocations inside the snapshotted heap, so
// restoring the struct + flag together is coherent in both directions.
extern "C" TransitionUnk sTrnsnUnk;
extern "C" s32 gTrnsnUnkState;
extern "C" VisMono gPlayVisMono;
extern "C" Color_RGBA8_u32 gVisMonoColor;
extern "C" s16 sTransitionFillTimer;

//One Point Demo
extern "C" uint32_t sPrevFrameCs1100;
extern "C" CutsceneCameraPoint D_8012013C[14];
extern "C" CutsceneCameraPoint D_8012021C[14];
extern "C" CutsceneCameraPoint D_801204D4[14];
extern "C" CutsceneCameraPoint D_801205B4[14];
extern "C" OnePointCsFull D_801208EC[3];
extern "C" OnePointCsFull D_80120964[2];
extern "C" OnePointCsFull D_801209B4[4];
extern "C" OnePointCsFull D_80120ACC[5];
extern "C" OnePointCsFull D_80120B94[11];
extern "C" OnePointCsFull D_80120D4C[7];
extern "C" OnePointCsFull D_80120FA4[6];
extern "C" OnePointCsFull D_80121184[2];
extern "C" OnePointCsFull D_801211D4[2];
extern "C" OnePointCsFull D_8012133C[3];
extern "C" OnePointCsFull D_801213B4[5];
extern "C" OnePointCsFull D_8012151C[2];
extern "C" OnePointCsFull D_8012156C[2];
extern "C" OnePointCsFull D_801215BC[1];
extern "C" OnePointCsFull D_80121C24[7];
extern "C" OnePointCsFull D_80121D3C[3];
extern "C" OnePointCsFull D_80121F1C[4];
extern "C" OnePointCsFull D_80121FBC[4];
extern "C" OnePointCsFull D_801220D4[5];
extern "C" OnePointCsFull D_80122714[4];
extern "C" OnePointCsFull D_80122CB4[2];
extern "C" OnePointCsFull D_80122D04[2];
extern "C" OnePointCsFull D_80122E44[2][7];
extern "C" OnePointCsFull D_8012313C[3];
extern "C" OnePointCsFull D_801231B4[4];
extern "C" OnePointCsFull D_80123254[2];
extern "C" OnePointCsFull D_801232A4[1];
extern "C" OnePointCsFull D_80123894[3];
extern "C" OnePointCsFull D_8012390C[2];
extern "C" OnePointCsFull D_8012395C[3];
extern "C" OnePointCsFull D_801239D4[3];

// z_bg_ddan_kd
extern "C" Vec3f sBgDdanKdVelocity;
extern "C" Vec3f sBgDdanKdAccel;

// z_bg_dodoago
extern "C" s16 sBgDodoagoFirstExplosiveFlag;
extern "C" u8 sBgDodoagoDisableBombCatcher;
extern "C" s32 sBgDodoagoTimer;

// z_bg_haka_trap
extern "C" uint32_t D_80880F30;
extern "C" uint32_t D_80881014;

// z_bg_hidan_rock
extern "C" float D_8088BFC0;

// z_bg_menkuri_eye
extern "C" int32_t D_8089C1A0;

// z_bg_mori_hineri
extern "C" int16_t sBgMoriHineriNextCamIdx;

// z_bg_po_event
extern "C" uint8_t sBgPoEventBlocksAtRest;
extern "C" uint8_t sBgPoEventPuzzleState;
extern "C" float sBgPoEventblockPushDist;

// z_bg_relay_objects
extern "C" uint32_t D_808A9508;

// z_bg_spot18_basket
extern "C" int16_t D_808B85D0;

// z_boss_ganon
extern "C" uint32_t sBossGanonSeed1;
extern "C" uint32_t sBossGanonSeed2;
extern "C" uint32_t sBossGanonSeed3;
extern "C" void* sBossGanonGanondorf;
extern "C" void* sBossGanonZelda;
extern "C" void* sBossGanonCape;
extern "C" GanondorfEffect sBossGanonEffectBuf[200];

// z_boss_ganon2
extern "C" Vec3f D_8090EB20;
extern "C" int8_t D_80910638;
extern "C" void* sBossGanon2Zelda;
extern "C" void* D_8090EB30;
extern "C" int32_t sBossGanon2Seed1;
extern "C" int32_t sBossGanon2Seed2;
extern "C" int32_t sBossGanon2Seed3;
extern "C" Vec3f D_809105D8[4];
extern "C" Vec3f D_80910608[4];
extern "C" BossGanon2Effect sBossGanon2Particles[100];

// z_boss_tw
extern "C" uint8_t sTwInitalized;
extern "C" BossTwEffect sTwEffects[150];

// z_demo_6k
extern "C" Vec3f sDemo6kVelocity;

// z_demo_du
extern "C" int32_t D_8096CE94;

// z_demo_kekkai
extern "C" Vec3f demoKekkaiVel;

// z_en_bw
extern "C" int32_t sSlugGroup;

// z_en_clear_tag
extern "C" uint8_t sClearTagIsEffectsInitialized;
extern "C" EnClearTagEffect sClearTagEffects[CLEAR_TAG_EFFECT_MAX_COUNT];

// z_en_fr
extern "C" EnFrPointers sEnFrPointers;

// z_en_goma
extern "C" uint8_t sSpawnNum;

// z_en_in
extern "C" int32_t D_80A7B998;

// z_en_insect
extern "C" float D_80A7DEB0;
extern "C" int16_t D_80A7DEB4;
extern "C" int16_t D_80A7DEB8;

// z_en_ishi
extern "C" int16_t sRockRotSpeedX;
extern "C" int16_t sRockRotSpeedY;

// z_en_niw
extern "C" int16_t D_80AB85E0;
extern "C" uint8_t sLowerRiverSpawned;
extern "C" uint8_t sUpperRiverSpawned;

// z_en_po_field
extern "C" int32_t sEnPoFieldNumSpawned;
extern "C" Vec3s sEnPoFieldSpawnPositions[10];
extern "C" u8 sEnPoFieldSpawnSwitchFlags[10];

// z_en_takara_man
extern "C" uint8_t sTakaraIsInitialized;

// z_en_xc
extern "C" int32_t D_80B41D90;
extern "C" int32_t sEnXcFlameSpawned;
extern "C" int32_t D_80B41DA8;
extern "C" int32_t D_80B41DAC;

// z_en_zf
extern "C" int16_t D_80B4A1B0;
extern "C" int16_t D_80B4A1B4;

extern "C" int32_t D_80B5A468;
extern "C" int32_t D_80B5A494;
extern "C" int32_t D_80B5A4BC;

extern "C" uint8_t sKankyoIsSpawned;
extern "C" int16_t sTrailingFairies;

extern "C" uint16_t gTimeIncrement;

extern "C" s16 sPlayerInitialPosX;
extern "C" s16 sPlayerInitialPosZ;
extern "C" s16 sPlayerInitialDirection;

// z_en_heishi1
extern "C" s32 sHeishi1PlayerIsCaught;

// code_800EC960
// Related to ocarina
extern "C" u8 sOcarinaInpEnabled;
extern "C" s8 D_80130F10;
extern "C" u8 sCurOcarinaBtnVal;
extern "C" u8 sPrevOcarinaNoteVal;
extern "C" u8 sCurOcarinaBtnIdx;
extern "C" u8 sLearnSongLastBtn;
extern "C" f32 D_80130F24;
extern "C" f32 D_80130F28;
extern "C" s8 D_80130F2C;
extern "C" s8 D_80130F30;
extern "C" s8 D_80130F34;
extern "C" u8 sPlaybackState;
extern "C" u32 D_80130F3C;
extern "C" u32 sNotePlaybackTimer;
extern "C" u16 sPlaybackNotePos;
extern "C" u16 sStaffPlaybackPos;

//IDK what this is but it looks important 
extern "C" u32 sCurOcarinaBtnPress;
extern "C" u32 D_8016BA10;
extern "C" u32 sPrevOcarinaBtnPress;
extern "C" s32 D_8016BA18;
extern "C" s32 D_8016BA1C;
extern "C" u8 sCurOcarinaSong[8];
extern "C" u8 sOcarinaSongAppendPos;
extern "C" u8 sOcarinaHasStartedSong;
extern "C" u8 sOcarinaSongNoteStartIdx;
extern "C" u8 sOcarinaSongCnt;
extern "C" u16 sOcarinaAvailSongs;
extern "C" u8 sStaffPlayingPos;
extern "C" u16 sLearnSongPos[0x10];
extern "C" u16 D_8016BA50[0x10];
extern "C" u16 D_8016BA70[0x10];
extern "C" u8 sLearnSongExpectedNote[0x10];
extern "C" OcarinaNote D_8016BAA0;
extern "C" u8 sAudioHasMalonBgm;
extern "C" f32 sAudioMalonBgmDist;
extern "C" u8 sDisplayedNoteValue;



// z_message_PAL
extern "C" s16 sOcarinaNoteBufPos;
extern "C" s16 sOcarinaNoteBufLen;
extern "C" u8 sOcarinaNoteBuf[12];

extern "C" u8 D_8014B2F4;
extern "C" u8 sTextboxSkipped;
extern "C" u16 sNextTextId;
extern "C" s16 sLastPlayedSong;
extern "C" s16 sHasSunsSong;
extern "C" s16 sMessageHasSetSfx;
extern "C" u16 sOcarinaSongBitFlags;

// Audio globals that live in the executable's data segment -- not inside gAudioHeap and not inside
// gAudioContext, so the heap copies in SaveState::Save miss them entirely. Same class as the transition-actor
// ids and the ActorDB instance counters.
//
// D_8016E320 is declared here as raw bytes: its element type (Struct_8016E320, two u8s) is a file-local
// typedef in code_800F9280.c with no header, and the snapshot only ever memcpy's it. 4*5*2 == sizeof the real
// array; if that struct ever grows, this needs to grow with it.
extern "C" u8 gAudioSpecId;
extern "C" u8 gSfxChannelLayout;
extern "C" u32 sAudioSeqCmds[0x100];
extern "C" u8 sSeqCmdWrPos;
extern "C" u8 sSeqCmdRdPos;
extern "C" u8 sNumSeqRequests[4];
extern "C" u8 D_8016E320[4][5][2];
extern "C" u8 D_80133408;
extern "C" u8 D_8013340C;
extern "C" u8 D_80133410[4];
extern "C" u8 D_80133418;
extern "C" s8 sSpecReverb;
extern "C" s8 sAudioEnvReverb;
extern "C" s8 sAudioCodeReverb;
extern "C" u8 sPrevSeqMode;
extern "C" u16 sPrevMainBgmSeqId;
extern "C" s8 sAudioCutsceneFlag;

// Engine globals in the data segment that change during gameplay and were likewise uncaptured. Found by
// diffing every non-static mutable global in soh/src/code against this list.
//
// NOTE: sSoundRequests (the SFX request queue) is deliberately NOT here. Its element type is a file-local
// typedef whose "size = 0x18" comment describes the N64 layout -- it holds four pointers, which are 8 bytes
// on x64, so any hardcoded size is wrong here and a partial copy leaves half-stale pointers into actor
// memory for the audio code to dereference. Capturing it needs the real type, not a byte array.
// Camera shake. An active quake at capture time otherwise keeps shaking (or stops) independently of the
// restored state -- and it moves the camera, so it perturbs anything measured against on-screen geometry.
extern "C" QuakeRequest sQuakeRequest[4];
extern "C" s16 sQuakeRequestCount;
extern "C" s16 D_80126250;

// Letterbox. Worth capturing beyond the visuals: the pause-open path is gated on
// ShrinkWindow_GetCurrentVal() == 0, so a stale value changes whether pausing is even permitted.
extern "C" s32 sShrinkWindowVal;
extern "C" s32 sShrinkWindowCurrentVal;
extern "C" s32 D_8012CED0;

// Weather / environment file-scope state (envCtx itself lives in the play state and is covered by the heap).
extern "C" u8 gWeatherMode;
extern "C" u8 gSkyboxBlendingEnabled;
extern "C" s16 sLightningFlashAlpha;
extern "C" u8 sGameOverLightsIntensity;

// Cross-actor pointers held in actor overlays. These live in the executable's data segment, so a heap restore
// brings the actor back while the pointers its update func depends on stay as they are -- which is how a
// save-state load crashed in BossSst_UpdateHead, dereferencing sHands[] with no null check
// (Actor_WorldToActorCoords, access violation).
//
// Declared void* to match how the already-captured Ganon pointers above are handled: the snapshot only copies
// them, and it avoids pulling actor headers in here. Safe in a way a byte array is not -- every object pointer
// has the same size and representation, so there is no layout assumption to get wrong.
//
// `static` was removed from each of these declarations in its overlay (linkage change only, no logic touched),
// the same treatment sBossGanonGanondorf and friends already had.
extern "C" void* sHead;      // Boss_Sst (Bongo Bongo) head
extern "C" void* sHands[2];  // Boss_Sst hands
extern "C" void* sFloor;     // Boss_Sst floor
extern "C" void* sKotakePtr;
extern "C" void* sKoumePtr;
extern "C" void* sTwinrovaPtr;
extern "C" void* sGanondorfCape;      // En_Viewer
extern "C" void* sFishingMain;
extern "C" void* sFishingHookedFish;
extern "C" void* lakeControlFloorSwitch; // Bg_Spot06_Objects (Lake Hylia water switch)

// The system arena's allocator bookkeeping. Its 4MB of contents ride along in sysHeapCopy, but head/start are
// the roots of the free list and live out here -- so a restore was putting back the heap's bytes while leaving
// the allocator pointing wherever the present had moved it. sZeldaArena already gets this treatment (see
// SaveHeapRoots); the system arena, which is where PlayState itself is allocated, did not.
extern "C" Arena gSystemArena;


// ---------------------------------------------------------------------------------------------------------
// Bulk overlay statics.
//
// Same class of bug as the pointers above, just the long tail of it: an actor overlay's file-scope variable
// lives in the executable's data segment, not in gSystemHeap, so a snapshot restores the actor's instance
// while its overlay-wide state stays wherever the present left it. Symptoms range from cosmetic (an RNG
// stream desyncing) to fatal (a stale sub-camera id handed to Play_ClearCamera, which is the Barinade crash).
//
// These were found by scanning every overlay for file-scope variables that are *written* at runtime (a
// declaration that is only ever read is const in practice and cannot drift), then filtering to the ones not
// already captured. Names that appear in more than one overlay are excluded -- they cannot be resolved
// unambiguously through a single `extern`, and the collisions left (sRandSeed0/1/2, sTimer, sUnused) are all
// re-initialised on actor init anyway.
//
// Every entry here is a primitive scalar or a pointer declared void*. Nothing is a struct and nothing is a
// byte blob, so the compiler computes every size -- there is no `// size = 0x18` comment to be misled by, and
// no way for an x64 layout to disagree with an N64 one. Pointers use void* for the same reason the Ganon
// pointers above do: all object pointers share a representation, so copying one has no layout assumption.
//
// `static` was removed from each declaration in its overlay. That is a linkage change only -- no logic, no
// initialiser, no control flow was touched.
// ---------------------------------------------------------------------------------------------------------
// z_bg_haka_gate.c
extern "C" s16 sSkullOfTruthRotY;
extern "C" f32 sStatueDistToPlayer;
extern "C" s16 sStatueRotY;

// z_bg_haka_tubo.c
extern "C" s32 sPotsDestroyed;

// z_bg_mizu_movebg.c
extern "C" u8 D_8089EE40;

// z_bg_mori_hashira4.c
extern "C" s16 sUnkTimer;

// z_bg_mori_rakkatenjo.c
extern "C" s16 sCamSetting;

// z_bg_spot00_hanebasi.c
extern "C" f32 sTorchFlameScale;

// z_bg_spot06_objects.c
extern "C" u8 actionCounter;
extern "C" s8 waterMovement;
extern "C" u8 switchPressed;
extern "C" u8 prevSwitchState;

// z_bg_spot15_rrbox.c
extern "C" s16 D_808B4590;

// z_bg_spot16_bombstone.c
extern "C" void* sPlayerBomb;

// z_boss_dodongo.c
extern "C" void* sLavaFloorModifiedTexRaw;
extern "C" void* sLavaWavyTexRaw;
extern "C" u8 hasRegisteredBlendedHook;

// z_boss_ganon2.c
extern "C" u8 hasFoundMasterSword;

// z_boss_ganon2_data.c

// z_boss_mo.c
extern "C" void* sMorphaCore;
extern "C" void* sMorphaTent1;
extern "C" void* sMorphaTent2;

// z_boss_sst.c
extern "C" s16 sCutsceneCamera;
extern "C" u32 sBodyStatic;

// z_boss_tw.c
extern "C" s8 sEnvType;
extern "C" u8 sGroundBlastType;
extern "C" u8 sShieldFireCharge;
extern "C" u8 sShieldIceCharge;
extern "C" f32 D_8094C854;
extern "C" f32 D_8094C858;
extern "C" u8 sTwinrovaBlastType;
extern "C" u8 sFixedBlastType;
extern "C" u8 sFixedBlatSeq;
extern "C" u8 sFreezeState;
extern "C" s16 sShieldHitYaw;
extern "C" u8 sBeamDivertTimer;
extern "C" u8 D_8094C86F;
extern "C" u8 D_8094C870;
extern "C" s16 D_8094C872;
extern "C" s16 D_8094C874;
extern "C" s16 D_8094C876;
extern "C" u8 D_8094C878;
extern "C" s16 D_8094C87A;
extern "C" s16 D_8094C87C;
extern "C" u8 D_8094C87E;

// z_boss_va.c
extern "C" u8 sKillBari;
extern "C" s16 sCsCamera;
extern "C" u8 sBodyState;
extern "C" u8 sFightPhase;
extern "C" s8 sCsState;
extern "C" s16 sDoorState;
extern "C" u8 sPhase3StopMoving;
extern "C" u16 sPhase2Timer;
extern "C" s8 sPhase4HP;

// z_demo_kankyo.c
extern "C" s16 D_8098CF80;
extern "C" s16 sRainScale;
extern "C" s16 D_8098CF84;

// z_door_warp1.c
extern "C" s16 sRutoWarpSubCamId;

// z_en_butte.c
extern "C" f32 sTransformationEffectScale;
extern "C" s16 sTransformationEffectAlpha;

// z_en_crow.c
extern "C" u32 sDeathCount;

// z_en_diving_game.c
extern "C" u8 sHasSpawned;

// z_en_eg.c
extern "C" s32 voided;

// z_en_fish.c
extern "C" void* D_80A17010;
extern "C" f32 D_80A17014;
extern "C" f32 D_80A17018;

// z_en_g_switch.c
extern "C" s16 sCollectedCount;

// z_en_heishi3.c
extern "C" s16 sPlayerCaught;

// z_en_hintnuts.c
extern "C" s16 sPuzzleCounter;

// z_en_in.c

// z_en_kusa.c
extern "C" s16 rotSpeedXtarget;
extern "C" s16 rotSpeedX;
extern "C" s16 rotSpeedYtarget;
extern "C" s16 rotSpeedY;

// z_en_mag.c
extern "C" s16 sDelayTimer;

// z_en_nb.c
extern "C" s32 D_80AB4318;

// z_en_po_relay.c
extern "C" s32 D_80AD8D24;

// z_en_po_sisters.c
extern "C" s32 D_80ADD784;

// z_en_poh.c
extern "C" s16 D_80AE1A50;

// z_en_rl.c
extern "C" s32 D_80AE81AC;

// z_en_ru1.c
extern "C" u32 D_80AF1938;

// z_en_skj.c
extern "C" s32 D_80B01EA0;

// z_en_torch2.c
extern "C" f32 sStickTilt;
extern "C" s16 sStickAngle;
extern "C" f32 sSwordJumpHeight;
extern "C" s32 sHoldShieldTimer;
extern "C" u8 sZTargetFlag;
extern "C" u8 sDeathFlag;
extern "C" u8 sSwordJumpState;
extern "C" u8 sJumpslashTimer;
extern "C" u8 sJumpslashFlag;
extern "C" u8 sActionState;
extern "C" u8 sSwordJumpTimer;
extern "C" u8 sCounterState;
extern "C" u8 sDodgeRollState;
extern "C" u8 sStaggerCount;
extern "C" u8 sStaggerTimer;
extern "C" s8 sLastSwordAnim;
extern "C" u8 sAlpha;

// z_en_viewer.c
extern "C" u8 sHorseSfxPlayed;

// z_en_wood02.c
extern "C" f32 sSpawnCos;
extern "C" f32 sSpawnSin;

// z_en_zf.c
extern "C" s32 D_80B4AB30;

// z_fishing.c
extern "C" u8 sStormStrengthTarget;
extern "C" u8 sSinkingLureLocation;
extern "C" f32 sFishOnHandLength;
extern "C" u8 sIsRodVisible;
extern "C" u16 sFishLengthToWeigh;
extern "C" u8 sFishingCaughtTextDelay;
extern "C" s32 sFishingTimePlayed;
extern "C" s16 sOwnerTheftTimer;
extern "C" u8 sOwnerHair;
extern "C" u8 sIsOwnersHatHooked;
extern "C" u8 sIsOwnersHatSunk;
extern "C" s16 sRodCastState;
extern "C" u8 D_80B7A6A4;
extern "C" f32 D_80B7A6B0;
extern "C" f32 D_80B7A6B4;
extern "C" s16 sStickAdjXPrev;
extern "C" s16 sStickAdjYPrev;
extern "C" u8 sFishingPlayerCinematicState;
extern "C" u8 sFishingCinematicTimer;
extern "C" u8 sSinkingLureFound;
extern "C" f32 sFishGroupVar;
extern "C" u8 sReelLock;
extern "C" u8 sLinkAge;
extern "C" u8 sFishingFoggy;
extern "C" u8 sStormChanceTimer;
extern "C" f32 sFishingRecordLength;
extern "C" u8 sFishOnHandIsLoach;
extern "C" u8 sFishGameNumber;
extern "C" u8 sLureCaughtWith;
extern "C" s16 sFishFightTime;
extern "C" u8 sPondOwnerTextIdIndex;
extern "C" u16 sFishesCaught;
extern "C" u16 sFishingCaughtTextId;
extern "C" s8 sLureCameraZoomLevel;
extern "C" u8 sLureMoveDelay;
extern "C" s16 sRumbleDelay;
extern "C" s16 sFishingMusicDelay;
extern "C" s16 sFishingPlayingState;
extern "C" s16 sLureTimer;
extern "C" s16 D_80B7E0B0;
extern "C" s16 D_80B7E0B2;
extern "C" s16 sRodCastTimer;
extern "C" u8 sLureEquipped;
extern "C" f32 sLure1Rotate;
extern "C" f32 sLurePosZOffset;
extern "C" f32 sLureRotXTarget;
extern "C" f32 sLureRotXStep;
extern "C" s8 D_80B7E114;
extern "C" s16 sRodPullback;
extern "C" u8 D_80B7E118;
extern "C" f32 sRodReelingSpeed;
extern "C" u8 sWiggleAttraction;
extern "C" s16 sLureBitTimer;
extern "C" u8 sLineHooked;
extern "C" f32 sLureWiggleRotYTarget;
extern "C" f32 sLureWigglePosY;
extern "C" f32 sLureWiggleSign;
extern "C" f32 sRodLineSpooled;
extern "C" f32 D_80B7E148;
extern "C" f32 sFishingLineScale;
extern "C" s16 D_80B7E150;
extern "C" f32 sReelLinePosStep;
extern "C" u8 sRodHitTimer;
extern "C" s16 sSinkingLureSegmentIndex;
extern "C" s16 sSubCamId;
extern "C" f32 sCatchCamX;
extern "C" f32 sSubCamVelFactor;
extern "C" f32 D_80B7FED0;
extern "C" f32 sSinkingLureHeldY;
extern "C" f32 sFishGroupAngle1;
extern "C" f32 sFishGroupAngle2;
extern "C" f32 sFishGroupAngle3;

// z_mir_ray.c
extern "C" u8 D_80B8E670;

// z_obj_bean.c
extern "C" void* D_80B90E30;

// z_obj_syokudai.c
extern "C" s32 sLitTorchCount;

// z_obj_tsubo.c
extern "C" s16 D_80BA1B50;
extern "C" s16 D_80BA1B54;
extern "C" s16 D_80BA1B58;
extern "C" s16 D_80BA1B5C;

// z_player.c
extern "C" s32 D_80858AA0;
extern "C" s32 sSavedCurrentMask;
extern "C" void* sControlInput;
extern "C" s16 sControlStickWorldYaw;
extern "C" s32 sUpperBodyIsBusy;
extern "C" s32 sFloorType;
extern "C" f32 sWaterSpeedFactor;
extern "C" f32 sInvWaterSpeedFactor;
extern "C" u32 sTouchedWallFlags;
extern "C" u32 sConveyorSpeed;
extern "C" s16 sIsFloorConveyor;
extern "C" s16 sConveyorYaw;
extern "C" f32 sYDistToFloor;
extern "C" s32 sPrevFloorProperty;
extern "C" s32 sShapeYawToTouchedWall;
extern "C" s32 sWorldYawToTouchedWall;
extern "C" s16 sFloorShapePitch;
extern "C" s32 sUseHeldItem;
extern "C" s32 sHeldItemButtonIsHeldDown;

// The light list's out-of-heap ends. sLightsBuffer (the node pool) is snapshotted and lightCtx.listHead rides
// inside PlayState, so the list itself restores -- but these six globals hold the pool from the outside and do
// not. A LightNode* left pointing at whatever the present-tense code allocated makes the next
// LightContext_RemoveLight (z_kankyo.c:2205, and the Farore's Wind pointer light) unlink the wrong slot, which
// leaves a node whose `info` is garbage. Lights_BindAll then walks it and derefs info->type: an access
// violation in Play_Draw roughly half a second after a load, on no particular frame.
//
// The FW pointer light is live for anyone with fw.set, and the game-over pair is created on every death, so
// both paths are hot in normal play. LightInfo is { u8 type; LightParams params; } -- pointer-free and
// compiler-sized, so it copies by value safely; the nodes are void* like every other cross-object pointer here.
extern "C" LightInfo D_8015BC00;        // Farore's Wind pointer light info
extern "C" void* D_8015BC10;            // ...and its node
extern "C" s32 D_8015BC14;
extern "C" f32 D_8015BC18;
extern "C" void* sNGameOverLightNode;
extern "C" LightInfo sNGameOverLightInfo;
extern "C" void* sSGameOverLightNode;
extern "C" LightInfo sSGameOverLightInfo;

// Handle into a pool the snapshot restores, held from outside it -- the same shape as the light nodes above.
// sQuakeRequest[]/sQuakeRequestCount are captured, but the index naming the entry is not, so a restore leaves
// z_demo.c's Quake_RemoveFromIdx(sQuakeIndex) cancelling whatever slot the present-tense code happened to take.
extern "C" s16 sQuakeIndex;
