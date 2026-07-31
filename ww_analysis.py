# Wrong-warp destination analysis for Ship of Harkinian
# Replicates: Play_SpawnScene(play, gEntranceTable[entranceIndex + sceneSetupIndex].scene, ...)
# where sceneSetupIndex = 4 + (cutsceneIndex & 0xF) when cutsceneIndex >= 0xFFF0  (z_play.c:463-495)
import re, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8")

TABLE = r"soh/include/tables/entrance_table.h"

entries = []          # (index, name, scene, spawn, group_id)
name_to_idx = {}
group_id = -1
prev_was_entry = False
pat = re.compile(r"/\*\s*0x([0-9A-Fa-f]+)\s*\*/\s*DEFINE_ENTRANCE\((\w+),\s*(\w+),\s*(\d+)")

with open(TABLE, encoding="utf-8") as f:
    for line in f:
        m = pat.search(line)
        if m:
            if not prev_was_entry:
                group_id += 1
            idx = int(m.group(1), 16)
            assert idx == len(entries), f"non-sequential index 0x{idx:X} at entry {len(entries)}"
            entries.append((idx, m.group(2), m.group(3), int(m.group(4)), group_id))
            name_to_idx[m.group(2)] = idx
            prev_was_entry = True
        elif line.strip() == "":
            prev_was_entry = False

N = len(entries)
print(f"parsed {N} (0x{N:X}) entrances, {group_id+1} groups")

def scene_pretty(s): return s.replace("SCENE_", "")
def ent(i):
    if i >= N or i < 0:
        return None
    return entries[i]

def fmt_dest(base_name, off):
    b = name_to_idx[base_name]
    d = ent(b + off)
    if d is None:
        return f"0x{b:03X} {base_name} +{off} -> 0x{b+off:03X} **OUT OF TABLE** (N64: garbage / SoH: OOB read)"
    return (f"0x{b:03X} {base_name} +{off} -> 0x{d[0]:03X} {d[1]}  [{scene_pretty(d[2])} spawn {d[3]}]")

out = []
def emit(s=""):
    out.append(s)
    print(s)

OFFS = {0xFFF0: 4, 0xFFF1: 5, 0xFFF2: 6, 0xFFF3: 7, 0xFFF7: 11}

emit("## 1. Sanity check: intended blue-warp cutscene destinations (no wrong warp)")
for label, base, cs in [
    ("Deku Tree BW   (0xFFF1)", "ENTR_KOKIRI_FOREST_0", 0xFFF1),
    ("Dodongo BW     (0xFFF1)", "ENTR_DEATH_MOUNTAIN_TRAIL_BOTTOM_EXIT", 0xFFF1),
    ("Jabu BW        (0xFFF0)", "ENTR_ZORAS_FOUNTAIN_JABU_JABU_BLUE_WARP", 0xFFF0),
    ("Fire BW        (0xFFF3)", "ENTR_KAKARIKO_VILLAGE_FRONT_GATE", 0xFFF3),
]:
    emit(f"  {label}: {fmt_dest(base, OFFS[cs])}")

emit()
emit("## 2. Death warp (kaleido game-over boss-room remap, z_kaleido_scope_PAL.c:4725)")
for label, base, off in [
    ("Deku death  +5", "ENTR_DEKU_TREE_ENTRANCE", 5),
    ("DC death    +5", "ENTR_DODONGOS_CAVERN_ENTRANCE", 5),
    ("Jabu death  +4", "ENTR_JABU_JABU_ENTRANCE", 4),
    ("Fire death  +7", "ENTR_FIRE_TEMPLE_ENTRANCE", 7),
]:
    emit(f"  {label}: {fmt_dest(base, off)}")

emit()
emit("## 3. Last-entrance mechanisms while standing in the boss room")
emit("   (invalid trade item timer / Wallmaster / drowning -> Play_LoadToLastEntrance keeps gSaveContext.entranceIndex)")
for label, base, off in [
    ("Deku boss room +5", "ENTR_DEKU_TREE_BOSS_ENTRANCE", 5),
    ("DC boss room   +5", "ENTR_DODONGOS_CAVERN_BOSS_ENTRANCE", 5),
    ("Jabu boss room +4", "ENTR_JABU_JABU_BOSS_ENTRANCE", 4),
    ("Fire boss room +7", "ENTR_FIRE_TEMPLE_BOSS_ENTRANCE", 7),
]:
    emit(f"  {label}: {fmt_dest(base, off)}")

emit()
emit("## 4. Spoiling-item trade timer (z_parameter.c:5124 spoilingItemEntrances)")
for base in ["ENTR_LOST_WOODS_2", "ENTR_ZORAS_DOMAIN_3"]:
    for off, src in [(5, "Deku/DC 0xFFF1"), (4, "Jabu 0xFFF0"), (7, "Fire 0xFFF3")]:
        emit(f"  [{src}] {fmt_dest(base, off)}")

emit()
emit("## 5. Boss-room door exits (identify dungeon re-entry groups and their +off results)")
emit("   Searching dungeon-scene groups other than group-start 'entrance' for known doc results...")
for scene, offs in [("SCENE_DEKU_TREE", (5,)), ("SCENE_DODONGOS_CAVERN", (5,)),
                    ("SCENE_JABU_JABU", (4,)), ("SCENE_FIRE_TEMPLE", (7,))]:
    starts = [e for e in entries if e[2] == scene and (e[0] == 0 or entries[e[0]-1][4] != e[4])]
    for s in starts:
        for off in offs:
            d = ent(s[0] + off)
            dtxt = f"0x{d[0]:03X} {d[1]} [{scene_pretty(d[2])} spawn {d[3]}]" if d else "OOB"
            emit(f"  {scene_pretty(scene)} group@0x{s[0]:03X} {s[1]} +{off} -> {dtxt}")

emit()
emit("## 6. UNDOCUMENTED TRIGGER CANDIDATES (actors that set nextCutsceneIndex 0xFFFx)")
emit("   If death/respawn interleaves their transition, base = last-used entrance of the scene you are in.")
newtrig = [
    ("Malon Epona's Song (En_Ma1, 0xFFF1->+5)", "SCENE_LON_LON_RANCH", 5),
    ("Ingo race win      (En_In,  0xFFF0->+4)", "SCENE_LON_LON_RANCH", 4),
    ("Adult Malon talk   (En_Ma3, 0xFFF0->+4)", "SCENE_LON_LON_RANCH", 4),
    ("HBA archery start  (En_Ge1, 0xFFF0->+4)", "SCENE_GERUDOS_FORTRESS", 4),
    ("Zelda flees bridge (Hanebasi, 0xFFF1->+5)", "SCENE_HYRULE_FIELD", 5),
    ("Nabooru captured / Silver Gauntlets (player, 0xFFF1->+5)", "SCENE_DESERT_COLOSSUS", 5),
    ("Zelda courtyard vision (En_Zl4, 0xFFF7->+11)", "SCENE_CASTLE_COURTYARD_ZELDA", 11),
    ("Ganon defeated     (Boss_Ganon2, 0xFFF2->+6)", "SCENE_GANON_BOSS", 6),
]
for label, scene, off in newtrig:
    emit(f"  --- {label}; die in {scene_pretty(scene)} -> respawn entrance +{off}:")
    starts = [e for e in entries if e[2] == scene and (e[0] == 0 or entries[e[0]-1][4] != e[4])]
    for s in starts:
        d = ent(s[0] + off)
        dtxt = f"0x{d[0]:03X} {d[1]} [{scene_pretty(d[2])} spawn {d[3]}]" if d else "OOB"
        cross = "" if (d and d[2] == scene) else "   <-- CROSS-SCENE"
        emit(f"      0x{s[0]:03X} {s[1]} +{off} -> {dtxt}{cross}")

emit()
emit("## 7. FULL FW-STYLE SWEEP: every group-start entrance, offsets +4/+5/+7")
emit("   (Farore's Wind can carry any previously-visited entrance as base; flag notable destinations)")
INTERESTING = {
    "SCENE_GANONS_TOWER_COLLAPSE_INTERIOR", "SCENE_GANONS_TOWER_COLLAPSE_EXTERIOR",
    "SCENE_INSIDE_GANONS_CASTLE_COLLAPSE", "SCENE_GANON_BOSS", "SCENE_GANONDORF_BOSS",
    "SCENE_GANONS_TOWER", "SCENE_CHAMBER_OF_THE_SAGES", "SCENE_CUTSCENE_MAP",
    "SCENE_DEKU_TREE_BOSS", "SCENE_DODONGOS_CAVERN_BOSS", "SCENE_JABU_JABU_BOSS",
    "SCENE_FOREST_TEMPLE_BOSS", "SCENE_FIRE_TEMPLE_BOSS", "SCENE_WATER_TEMPLE_BOSS",
    "SCENE_SPIRIT_TEMPLE_BOSS", "SCENE_SHADOW_TEMPLE_BOSS",
    "SCENE_SASATEST", "SCENE_SYOTES", "SCENE_SYOTES2", "SCENE_TEST01", "SCENE_TESTROOM",
    "SCENE_DEPTH_TEST", "SCENE_SUTARU", "SCENE_HAIRAL_NIWA2", "SCENE_HYRULE_GARDEN_GAME_2",
    "SCENE_UNUSED_6E", "SCENE_TEMPLE_OF_TIME",
}
rows = []
for e in entries:
    if not (e[0] == 0 or entries[e[0]-1][4] != e[4]):
        continue  # group starts only (valid base entrance values)
    for off, src in [(4, "0xFFF0(Jabu)"), (5, "0xFFF1(Deku/DC)"), (7, "0xFFF3(Fire)")]:
        d = ent(e[0] + off)
        if d is None:
            rows.append((e, off, src, None))
        elif d[2] in INTERESTING and d[2] != e[2]:
            rows.append((e, off, src, d))
emit(f"   {len(rows)} notable cross-scene results; full list written to wrong_warp_analysis.md")
for e, off, src, d in rows:
    dtxt = f"0x{d[0]:03X} {d[1]} [{scene_pretty(d[2])} spawn {d[3]}]" if d else "OUT OF TABLE"
    emit(f"   [{src}] 0x{e[0]:03X} {e[1]} ({scene_pretty(e[2])}) +{off} -> {dtxt}")

# full dump for the md file
full = ["# Full FW-base wrong warp sweep (all group-start entrances x +4/+5/+7)",
        "", "base_idx | base_name | base_scene | offset | cs_source | dest_idx | dest_name | dest_scene | dest_spawn",
        "---|---|---|---|---|---|---|---|---"]
for e in entries:
    if not (e[0] == 0 or entries[e[0]-1][4] != e[4]):
        continue
    for off, src in [(4, "0xFFF0"), (5, "0xFFF1"), (7, "0xFFF3")]:
        d = ent(e[0] + off)
        if d:
            full.append(f"0x{e[0]:03X} | {e[1]} | {scene_pretty(e[2])} | +{off} | {src} | 0x{d[0]:03X} | {d[1]} | {scene_pretty(d[2])} | {d[3]}")
        else:
            full.append(f"0x{e[0]:03X} | {e[1]} | {scene_pretty(e[2])} | +{off} | {src} | OOB | - | - | -")

with open("wrong_warp_analysis.md", "w", encoding="utf-8") as f:
    f.write("\n".join(["# Wrong warp analysis (computed from soh/include/tables/entrance_table.h)", ""]
                      + out + ["", ""] + full) + "\n")
print("\nwrote wrong_warp_analysis.md")
