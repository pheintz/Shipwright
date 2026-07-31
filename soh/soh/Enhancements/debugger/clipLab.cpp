#include "clipLab.h"
#include "soh/SohGui/UIWidgets.hpp"
#include "soh/SohGui/SohGui.hpp"
#include "soh/Enhancements/game-interactor/GameInteractor.h"
#include "soh/Enhancements/savestates.h"
#include "soh/Enhancements/SaveAnywhereMacro.h"

#include <vector>
#include <deque>
#include <unordered_map>
#include <string>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <algorithm>

extern "C" {
#include <z64.h>
#include "variables.h"
#include "functions.h"
#include "macros.h"
#include "soh/cvar_prefixes.h"
extern PlayState* gPlayState;
}

// SOH [ClipLab]
//
// A multi-pronged wall-clip research toolbox:
//   1. Gap Atlas  - exact topological scan of the loaded collision mesh (open edges, cracks,
//                   T-junctions, entity-ignored "flag gap" polys, degenerate polys).
//   2. Probe      - engine-truth raycast fuzzing through wall polys with the game's own entity
//                   line test (catches lookup-grid misses and flag gaps the way Link sees them).
//   3. Ghost Sweep- headless trajectory sweep over (yaw x speed x offset) calling
//                   BgCheck_EntitySphVsWall3 directly; thousands of trials per second.
//   4. Live Sweep - full-fidelity trials: savestate reload + forced pose/speed on the real Link,
//                   run K frames, evaluate. Driven from the graph.c end-of-frame safe point.
//   5. Telemetry  - per-frame capture of the player's wall resolution (intended vs resolved
//                   displacement, hit poly, penetration margin) via a small z_bgcheck.c tap.
//
// All engines are serviced from ClipLab_PostFrame (called in graph.c right after
// ProcessSaveStateRequests / SaveAnywhereMacro_PostFrame), which is the established safe point
// for synchronous savestate work and runs every host frame even while the frame stepper is paused.

extern "C" s32 gClipLabWallTapEnabled = 0;

namespace ClipLab {

// ============================================================================================
// Small math / mesh helpers
// ============================================================================================

static Vec3f VecAdd(const Vec3f& a, const Vec3f& b) {
    return { a.x + b.x, a.y + b.y, a.z + b.z };
}
static Vec3f VecSub(const Vec3f& a, const Vec3f& b) {
    return { a.x - b.x, a.y - b.y, a.z - b.z };
}
static Vec3f VecScale(const Vec3f& a, f32 s) {
    return { a.x * s, a.y * s, a.z * s };
}
static f32 VecDot(const Vec3f& a, const Vec3f& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static Vec3f VecCross(const Vec3f& a, const Vec3f& b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static f32 VecLen(const Vec3f& a) {
    return sqrtf(VecDot(a, a));
}
static Vec3f VecNorm(const Vec3f& a) {
    f32 len = VecLen(a);
    if (len < 0.0001f) {
        return { 0.0f, 1.0f, 0.0f };
    }
    return VecScale(a, 1.0f / len);
}
static f32 DistXYZ(const Vec3f& a, const Vec3f& b) {
    return VecLen(VecSub(a, b));
}
static Vec3f Vec3sToF(const Vec3s& v) {
    return { (f32)v.x, (f32)v.y, (f32)v.z };
}

static f32 PointSegDist(const Vec3f& p, const Vec3f& a, const Vec3f& b) {
    Vec3f ab = VecSub(b, a);
    f32 len2 = VecDot(ab, ab);
    if (len2 < 0.0001f) {
        return DistXYZ(p, a);
    }
    f32 t = std::clamp(VecDot(VecSub(p, a), ab) / len2, 0.0f, 1.0f);
    return DistXYZ(p, VecAdd(a, VecScale(ab, t)));
}

// 2D distance from a point (on or near the poly plane) to the triangle, projected along the
// normal's dominant axis -- 0 when inside. This is the exact bound the engine itself uses for
// poly membership, unlike an AABB which balloons on diagonal walls and lets paths that merely
// brush AROUND a corner count as crossings.
static f32 TriDist2D(const Vec3f& p, const Vec3f v[3], const Vec3f& n) {
    int drop = (fabsf(n.x) >= fabsf(n.y) && fabsf(n.x) >= fabsf(n.z)) ? 0
               : (fabsf(n.y) >= fabsf(n.z))                           ? 1
                                                                      : 2;
    auto proj = [drop](const Vec3f& w, f32& u, f32& t) {
        switch (drop) {
            case 0:
                u = w.y;
                t = w.z;
                break;
            case 1:
                u = w.x;
                t = w.z;
                break;
            default:
                u = w.x;
                t = w.y;
                break;
        }
    };
    f32 pu, pv, au, av, bu, bv, cu, cv;
    proj(p, pu, pv);
    proj(v[0], au, av);
    proj(v[1], bu, bv);
    proj(v[2], cu, cv);

    f32 e0 = (bu - au) * (pv - av) - (bv - av) * (pu - au);
    f32 e1 = (cu - bu) * (pv - bv) - (cv - bv) * (pu - bu);
    f32 e2 = (au - cu) * (pv - cv) - (av - cv) * (pu - cu);
    if ((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0)) {
        return 0.0f; // inside
    }
    auto segDist2 = [](f32 px, f32 py, f32 ax, f32 ay, f32 bx, f32 by) {
        f32 abx = bx - ax, aby = by - ay;
        f32 len2 = abx * abx + aby * aby;
        f32 t = (len2 < 0.0001f) ? 0.0f : std::clamp(((px - ax) * abx + (py - ay) * aby) / len2, 0.0f, 1.0f);
        f32 dx = px - (ax + abx * t), dy = py - (ay + aby * t);
        return dx * dx + dy * dy;
    };
    f32 d2 = std::min({ segDist2(pu, pv, au, av, bu, bv), segDist2(pu, pv, bu, bv, cu, cv),
                        segDist2(pu, pv, cu, cv, au, av) });
    return sqrtf(d2);
}

// Per-frame displacement of an actor moving at `speed`: Actor_UpdatePos applies
// velocity * (R_UPDATE_RATE * 0.5f), i.e. * 1.5 at the normal 20Hz game rate.
static constexpr f32 kSpeedToDisp = 1.5f;

// Canonical 48-bit key for an s16 vertex position, so duplicated vertices (same coords under
// different indices, common across mesh sections) merge during edge-map construction.
static uint64_t VtxKey(const Vec3s& v) {
    return ((uint64_t)(uint16_t)v.x << 32) | ((uint64_t)(uint16_t)v.y << 16) | (uint64_t)(uint16_t)v.z;
}
static Vec3s KeyToVtx(uint64_t key) {
    Vec3s v;
    v.x = (s16)(uint16_t)(key >> 32);
    v.y = (s16)(uint16_t)(key >> 16);
    v.z = (s16)(uint16_t)key;
    return v;
}

struct PairHash {
    size_t operator()(const std::pair<uint64_t, uint64_t>& p) const {
        uint64_t h = p.first * 0x9E3779B97F4A7C15ull;
        h ^= (p.second + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2));
        return (size_t)h;
    }
};

// A poly reference that works for both the scene mesh and the (already world-space transformed)
// dyna pools. bgId == BGCHECK_SCENE means scene.
struct PolyRef {
    s32 polyId;
    s32 bgId;
};

static CollisionPoly* RefPoly(const PolyRef& ref) {
    CollisionContext* colCtx = &gPlayState->colCtx;
    if (ref.bgId == BGCHECK_SCENE) {
        return &colCtx->colHeader->polyList[ref.polyId];
    }
    return &colCtx->dyna.polyList[ref.polyId];
}

static void RefVerts(const PolyRef& ref, Vec3s out[3]) {
    CollisionContext* colCtx = &gPlayState->colCtx;
    CollisionPoly* poly = RefPoly(ref);
    Vec3s* vtxList = (ref.bgId == BGCHECK_SCENE) ? colCtx->colHeader->vtxList : colCtx->dyna.vtxList;
    out[0] = vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)];
    out[1] = vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)];
    out[2] = vtxList[COLPOLY_VTX_INDEX(poly->vIC)];
}

// Wall classification matching the engine's floor test in BgCheck_EntitySphVsWallImpl (ny > 0.5
// is treated as floor there; ceilings mirror it).
static bool PolyIsWall(const CollisionPoly* poly) {
    f32 ny = COLPOLY_GET_NORMAL(poly->normal.y);
    return fabsf(ny) <= 0.5f;
}

// Entity-ignore xpFlag: COLPOLY_VIA_FLAG_TEST(vIA, COLPOLY_IGNORE_ENTITY(=2)) == vIA & 0x4000.
static bool PolyIgnoresEntities(const CollisionPoly* poly) {
    return (poly->flags_vIA & 0x4000) != 0;
}

// ============================================================================================
// Shared targets: marked wall plane, goal box, base pose
// ============================================================================================

struct MarkedPlane {
    bool valid = false;
    Vec3f n = { 0, 0, 0 };
    f32 dist = 0.0f; // plane: n . p + dist = 0 (CollisionPoly convention)
    Vec3f v[3] = {};
    Vec3f center = { 0, 0, 0 };
    s32 bgId = BGCHECK_SCENE;
    s32 polyId = -1;
};

// A single target point with a pass radius. Success tests the SEGMENT travelled this frame
// against the point (PointSegDist), so fast trials can't step over it between frames.
struct GoalPoint {
    bool valid = false;
    Vec3f pos = { 0, 0, 0 };
    f32 radius = 12.0f;
};

// The gap geometry itself (open edge, crack line, T-junction edge). Seam-targeted sweeps aim
// every trial at sampled points ALONG this segment instead of pushing the marked wall's normal --
// threading the gap is what actually clips, so the sweep axes become position-along-seam and
// angle of incidence. A degenerate (zero-length) seam, e.g. from a probe leak, samples vertically.
struct MarkedSeam {
    bool valid = false;
    Vec3f a = { 0, 0, 0 };
    Vec3f b = { 0, 0, 0 };
};

static MarkedPlane sMark;
static GoalPoint sGoal;
static MarkedSeam sSeam;
static bool sBasePoseValid = false;
static Vec3f sBasePos = { 0, 0, 0 };
static uint16_t sBaseYaw = 0;

static f32 PlaneSignedDist(const MarkedPlane& m, const Vec3f& p) {
    return VecDot(m.n, p) + m.dist;
}

// Crossing-point location for the segment prev->cur against the marked plane; returns false when
// no sign flip. The point is then bounds-tested by ClipCrossed (exact triangle / seam distance),
// which is what separates a genuine through-the-collision crossing from a path that merely
// brushed AROUND the poly's corner in open space.
static bool PlaneCrossingPoint(const MarkedPlane& m, const Vec3f& prev, const Vec3f& cur, Vec3f& outPt) {
    if (!m.valid) {
        return false;
    }
    f32 s0 = PlaneSignedDist(m, prev);
    f32 s1 = PlaneSignedDist(m, cur);
    if ((s0 > 0.0f) == (s1 > 0.0f)) {
        return false;
    }
    f32 denom = s0 - s1;
    f32 t = (fabsf(denom) < 0.000001f) ? 0.5f : s0 / denom;
    outPt = VecAdd(prev, VecScale(VecSub(cur, prev), t));
    return true;
}

static bool GoalReached(const GoalPoint& g, const Vec3f& prev, const Vec3f& cur) {
    if (!g.valid) {
        return false;
    }
    return PointSegDist(g.pos, prev, cur) <= g.radius;
}

static void MarkFromPoly(const PolyRef& ref) {
    CollisionPoly* poly = RefPoly(ref);
    Vec3s verts[3];
    RefVerts(ref, verts);
    sMark.valid = true;
    sMark.n.x = COLPOLY_GET_NORMAL(poly->normal.x);
    sMark.n.y = COLPOLY_GET_NORMAL(poly->normal.y);
    sMark.n.z = COLPOLY_GET_NORMAL(poly->normal.z);
    sMark.dist = (f32)poly->dist;
    for (int i = 0; i < 3; i++) {
        sMark.v[i] = Vec3sToF(verts[i]);
    }
    sMark.center = VecScale(VecAdd(VecAdd(sMark.v[0], sMark.v[1]), sMark.v[2]), 1.0f / 3.0f);
    sMark.bgId = ref.bgId;
    sMark.polyId = ref.polyId;
}

// ============================================================================================
// Predicate config (shared by Ghost and Live sweeps)
// ============================================================================================

struct PredicateConfig {
    bool usePlane = true;
    f32 polyMargin = 6.0f; // 2D distance beyond the marked TRIANGLE that still counts (seam widths)
    bool nearSeam = true;  // alternatively accept crossings within seamMargin of the marked seam
    f32 seamMargin = 8.0f;
    bool useGoal = false;
    bool useTransition = true; // live only: play->transitionTrigger fired
    bool useRoomChange = true; // live only
};

static PredicateConfig sPred;

// ============================================================================================
// Sweep grid (shared by Ghost and Live)
// ============================================================================================

struct SweepConfig {
    uint16_t yawCenter = 0;
    int yawRangeHalf = 0x400; // +- in s16 angle units
    int yawStep = 0x40;
    f32 speedMin = -30.0f;
    f32 speedMax = -6.0f;
    f32 speedStep = 1.5f;
    f32 offMin = -16.0f;
    f32 offMax = 16.0f;
    f32 offStep = 4.0f;
    f32 backOff = 0.0f; // yaw-grid mode: runway behind the base pose; seam mode: approach distance
    int frames = 12;
    bool radiusFromLink = true;
    f32 radius = 14.0f;
    f32 checkHeight = 26.0f;
    int yMode = 0; // 0 = lock Y, 1 = snap to floor, 2 = gravity
    f32 gravity = -1.0f;
    f32 terminalVel = -20.0f;
    int aimMode = 0;           // 0 = yaw grid around base pose, 1 = aim at the marked seam
    Vec3f seamA = { 0, 0, 0 }; // seam snapshot taken at sweep start (so re-marking mid-sweep is safe)
    Vec3f seamB = { 0, 0, 0 };
    // Seam mode incidence center: false = the base pose's line to each aim point (manual sweeps),
    // true = the marked wall's inward normal (orchestrated hunts: geometry-derived, so where Link
    // happens to stand doesn't bias the angle fan).
    bool aimFromNormal = false;
    uint16_t aimNormalYaw = 0;     // inward-normal travel yaw, snapshotted at sweep start
    bool aimNormalExplicit = false; // true = aimNormalYaw was preset (seam tests); don't derive from the mark
    // Grounded sweeps: start every trial at the BASE pose's height (Link's ground height) instead
    // of the seam sample's height -- Link can't start an approach mid-air.
    bool startAtBaseY = false;

    int YawCount() const {
        return 2 * (yawRangeHalf / std::max(1, yawStep)) + 1;
    }
    int SpeedCount() const {
        if (speedStep <= 0.0001f || speedMax < speedMin) {
            return 1;
        }
        return (int)floorf((speedMax - speedMin) / speedStep + 0.0001f) + 1;
    }
    int OffCount() const {
        if (offStep <= 0.0001f || offMax < offMin) {
            return 1;
        }
        return (int)floorf((offMax - offMin) / offStep + 0.0001f) + 1;
    }
    s16 YawAt(int i) const {
        int n = yawRangeHalf / std::max(1, yawStep);
        return (s16)(uint16_t)(yawCenter + (i - n) * yawStep);
    }
    f32 SpeedAt(int j) const {
        return speedMin + j * speedStep;
    }
    f32 OffAt(int k) const {
        return offMin + k * offStep;
    }
    // Start position for an offset: base nudged sideways (perpendicular to the center yaw) and
    // backwards along the center yaw for runway.
    Vec3f StartAt(const Vec3f& base, int k) const {
        s16 c = (s16)yawCenter;
        Vec3f fwd = { Math_SinS(c), 0.0f, Math_CosS(c) };
        Vec3f perp = { Math_SinS((s16)(c + 0x4000)), 0.0f, Math_CosS((s16)(c + 0x4000)) };
        Vec3f p = VecAdd(base, VecScale(perp, OffAt(k)));
        return VecSub(p, VecScale(fwd, backOff));
    }

    // Start position, facing, and travel direction for one trial cell. The yaw axes always
    // describe the TRAVEL direction (toward the target); the forced facing is derived from the
    // tech's speed sign, because backward techs (superslide family, megaflip: negative
    // linearVelocity) move opposite to where Link faces. dir(facing) * speed then always
    // displaces along travel -- trials never move away from the target point.
    // Yaw-grid mode: fixed travel yaw per column, start offset laterally around the base pose.
    // Seam mode: aim at the point OffAt(k) along the seam from its midpoint, approach from the
    // base pose's side, with the yaw axis as incidence deviation; backOff is approach distance,
    // and the aim point's own Y is used (vertical seams sample heights).
    void TrialPose(const Vec3f& base, int i, int j, int k, Vec3f& outStart, s16& outFacingYaw,
                   s16& outTravelYaw) const {
        if (aimMode == 0) {
            outTravelYaw = YawAt(i);
            outStart = StartAt(base, k);
        } else {
            Vec3f dir = VecSub(seamB, seamA);
            f32 len = VecLen(dir);
            Vec3f mid = VecScale(VecAdd(seamA, seamB), 0.5f);
            dir = (len < 1.0f) ? Vec3f{ 0.0f, 1.0f, 0.0f } : VecScale(dir, 1.0f / len);
            Vec3f aim = VecAdd(mid, VecScale(dir, OffAt(k)));
            Vec3f basePos = base; // Math_Vec3f_Yaw wants mutable pointers
            int n = yawRangeHalf / std::max(1, yawStep);
            s16 delta = (s16)((i - n) * yawStep);
            s16 center = aimFromNormal ? (s16)aimNormalYaw : Math_Vec3f_Yaw(&basePos, &aim);
            outTravelYaw = (s16)(center + delta);
            f32 dist = std::max(backOff, 10.0f);
            outStart = { aim.x - Math_SinS(outTravelYaw) * dist, startAtBaseY ? base.y : aim.y,
                         aim.z - Math_CosS(outTravelYaw) * dist };
        }
        outFacingYaw = (SpeedAt(j) < 0.0f) ? (s16)(outTravelYaw + 0x8000) : outTravelYaw;
    }
};

enum TrialOutcome : uint8_t {
    OUTCOME_UNTESTED = 0,
    OUTCOME_FAIL = 1,
    OUTCOME_SUCCESS = 2,
};

struct SweepResults {
    int yawCount = 0;
    int speedCount = 0;
    int offCount = 0;
    std::vector<uint8_t> outcome;
    std::vector<Vec3f> endPos;
    std::vector<uint16_t> framesUsed;

    void Reset(const SweepConfig& cfg) {
        yawCount = cfg.YawCount();
        speedCount = cfg.SpeedCount();
        offCount = cfg.OffCount();
        size_t n = (size_t)yawCount * speedCount * offCount;
        outcome.assign(n, OUTCOME_UNTESTED);
        endPos.assign(n, { 0, 0, 0 });
        framesUsed.assign(n, 0);
    }
    size_t Index(int i, int j, int k) const {
        return ((size_t)j * yawCount + i) * offCount + k;
    }
    bool Valid() const {
        return !outcome.empty();
    }
    size_t Total() const {
        return outcome.size();
    }
};

static SweepConfig sCfg;
static SweepResults sGhostResults;
static SweepResults sLiveResults;
static int sSelYaw = -1, sSelSpeed = -1; // selected heatmap cell (shared between tabs)

static f32 EffectiveRadius() {
    if (sCfg.radiusFromLink && gPlayState != nullptr) {
        Player* player = GET_PLAYER(gPlayState);
        if (player != nullptr && player->ageProperties != nullptr) {
            return player->ageProperties->wallCheckRadius;
        }
    }
    return sCfg.radius;
}

// The plane-crossing predicate: a sign flip across the marked plane only counts when the
// crossing point lies within polyMargin of the marked TRIANGLE itself (exact 2D distance, not an
// AABB) or -- when enabled and a seam is in the sweep snapshot -- within seamMargin of the seam
// segment. Paths that wrap around the poly's corner cross the infinite plane far from both and
// are rejected, which kills the brush-around false greens.
static bool ClipCrossed(const MarkedPlane& m, const Vec3f& prev, const Vec3f& cur, const SweepConfig& cfg) {
    Vec3f pt;
    if (!PlaneCrossingPoint(m, prev, cur, pt)) {
        return false;
    }
    if (TriDist2D(pt, m.v, m.n) <= sPred.polyMargin) {
        return true;
    }
    if (sPred.nearSeam) {
        // cfg.seamA/B are zero when no seam was snapshotted; the distance test then just fails.
        if (PointSegDist(pt, cfg.seamA, cfg.seamB) <= sPred.seamMargin &&
            (fabsf(cfg.seamA.x) + fabsf(cfg.seamA.y) + fabsf(cfg.seamA.z) > 0.01f ||
             fabsf(cfg.seamB.x) + fabsf(cfg.seamB.y) + fabsf(cfg.seamB.z) > 0.01f)) {
            return true;
        }
    }
    return false;
}

// Momentum-tech presets: speed envelope, trial length, and Y mode per tech (see the -18 shield
// recoil at z_player.c:4841, the attack wall-rebound at z_player.c:9171, and the knockback staging
// in z_actor.c func_8002F698). Sustained techs re-assert linearVelocity every frame with no bonk,
// so the ghost's constant-speed model is faithful for them; air techs get gravity so fast falls
// exercise the checkHeight+dy<5 buggy line-test branch like the real states do.
// Speeds/behaviors cross-checked against ZSR (oot/tech/superslide, extended-superslide, megaflip)
// and the TASVideos OoT resource page: superslide is the -18 reference; ESS is "slightly slower"
// and steerable (270-degree cap); HESS matches superslide speed with unlimited steering (NOT
// double speed); WESS is the water ESS seeded by the jumpslash wall rebound; megaflip/megasidehop
// carry superslide speed airborne. "FESS" is an OoT3D/MM3D term, so the forward entry is labeled
// by mechanism instead. Speed signs encode the tech's facing (negative = travels backward); the
// sweep always drives travel TOWARD the target and derives facing from the sign.
struct TechPreset {
    const char* name;
    f32 spdMin, spdMax, spdStep;
    int frames;
    int yMode;       // 0 lock, 1 snap, 2 gravity
    int liveSustain; // sustain frames suggestion for idle-armed live bases
    const char* tip;
};

static const TechPreset kTechPresets[] = {
    { "Superslide", -19.0f, -17.0f, 0.5f, 16, 1, 16,
      "Straight -18 grounded slide: shield-blocked hit during iframes injects speed with no\n"
      "action change (z_player.c:4841). Holds R, no steering. Grinds walls indefinitely - the\n"
      "ghost models this almost exactly. Live tip: arm the base savestate WHILE sliding." },
    { "ESS", -18.0f, -13.0f, 0.5f, 20, 1, 20,
      "Extended Superslide: slightly slower than a full superslide, steerable by Z-locking a\n"
      "direction (max ~270 degrees of rotation). Sweep the small speed band to cover the decay." },
    { "HESS", -19.0f, -17.0f, 0.5f, 20, 1, 20,
      "Hyper ESS: full superslide speed (-18, NOT double) with unlimited steering. Set up via\n"
      "Nayru's Love + shield + damage, or a megaflip into/out of water." },
    { "WESS", -19.0f, -14.0f, 0.5f, 20, 1, 20,
      "Water ESS: jumpslash into a wall (the -18 rebound at z_player.c:9171), recoil through\n"
      "water, exit sliding. Faster than a normal ESS, just under superslide speed." },
    { "Lunge storage / forward slide", 5.0f, 18.0f, 0.5f, 15, 1, 15,
      "Forward-signed sustained speed (positive linearVelocity surviving into a non-decaying\n"
      "state). Same wall-grind behavior as the slide family, opposite direction." },
    { "Megaflip / megasidehop", -18.0f, -18.0f, 1.0f, 25, 2, 4,
      "Backflip/sidehop carrying explosion knockback at full superslide speed for the whole\n"
      "~25-frame arc, yaw frozen. Gravity mode reproduces the arc; there's no landing in the\n"
      "ghost, so pair with a tight goal box rather than a generous plane margin." },
    { "Jumpslash approach", 4.0f, 6.0f, 0.5f, 15, 2, 4,
      "Forward air arc at modest speed - the documented 'too small to accommodate Link' acute\n"
      "angle clips. Once fall speed passes ~-14 (dy < -21/frame) the wall test flips into the\n"
      "buggy checkHeight+dy<5 line-test branch - gravity mode reaches it." },
    { "Jumpslash wall rebound", -18.0f, -18.0f, 1.0f, 8, 2, 4,
      "The melee wall-hit handler sets linearVelocity = -18 at the wall face (z_player.c:9171).\n"
      "Set the base pose AT the wall: this sweeps the backward impulse, not the approach." },
};

static const TechPreset* sAppliedPreset = nullptr;

// ============================================================================================
// Shared geometry helpers (poly collection + segment distance), used by the Seam Map scanner.
// (The Gap Atlas pass that formerly lived here was thrown away per the design consensus --
// superseded by the structural Seam Map.)
// ============================================================================================

static void CollectPolys(std::vector<PolyRef>& out, bool includeDyna) {
    CollisionContext* colCtx = &gPlayState->colCtx;
    for (int i = 0; i < colCtx->colHeader->numPolygons; i++) {
        out.push_back({ i, BGCHECK_SCENE });
    }
    if (!includeDyna) {
        return;
    }
    for (int bgIndex = 0; bgIndex < BG_ACTOR_MAX; bgIndex++) {
        if (!(colCtx->dyna.bgActorFlags[bgIndex] & 1)) {
            continue;
        }
        DynaLookup* lookup = &colCtx->dyna.bgActors[bgIndex].dynaLookup;
        SSList* lists[3] = { &lookup->wall, &lookup->floor, &lookup->ceiling };
        for (SSList* list : lists) {
            if (list->head == 0xFFFF) { // SS_NULL (local to z_bgcheck.c)
                continue;
            }
            SSNode* node = &colCtx->dyna.polyNodes.tbl[list->head];
            while (true) {
                out.push_back({ node->polyId, bgIndex });
                if (node->next == 0xFFFF) {
                    break;
                }
                node = &colCtx->dyna.polyNodes.tbl[node->next];
            }
        }
    }
}

// Minimum distance between two 3D segments (standard closest-point-on-segments).
static f32 SegSegDist(const Vec3f& p1, const Vec3f& q1, const Vec3f& p2, const Vec3f& q2) {
    Vec3f d1 = VecSub(q1, p1), d2 = VecSub(q2, p2), r = VecSub(p1, p2);
    f32 a = VecDot(d1, d1), e = VecDot(d2, d2), f = VecDot(d2, r);
    f32 s, t;
    if (a <= 0.0001f && e <= 0.0001f) {
        return VecLen(r);
    }
    if (a <= 0.0001f) {
        s = 0.0f;
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        f32 c = VecDot(d1, r);
        if (e <= 0.0001f) {
            t = 0.0f;
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            f32 b = VecDot(d1, d2), denom = a * e - b * b;
            s = (denom > 0.0001f) ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    Vec3f c1 = VecAdd(p1, VecScale(d1, s));
    Vec3f c2 = VecAdd(p2, VecScale(d2, t));
    return DistXYZ(c1, c2);
}

// ============================================================================================
// Seam Map: the structural front door. Enumerates SEAMS BETWEEN WALL SECTIONS -- not the
// triangulation edges of whatever poly Link happens to touch (those are usually coplanar quad
// diagonals, which is why hunting "the wall you're touching" kept missing real gaps).
//
// Why seams clip (the mechanics this scanner encodes): the entity wall pipeline is a one-faced
// line test plus TWO axis-aligned sphere passes (z_bgcheck.c BgCheck_SphVsStaticWall). The
// Z-pass only processes polys with |nz|/xz >= 0.4, the X-pass only |nx|/xz >= 0.4, and each pass
// only displaces when an AXIS-ALIGNED cast from the center's column actually hits the triangle
// (CollisionPoly_CheckZ/XIntersectApprox). At a gap between two wall sections a center can sit
// within radius of BOTH planes while both axis casts thread the hole: zero push-out, Link stands
// inside the seam corridor, and the next frame's displacement walks him out the back. Clip spots
// are therefore exactly: holes between sections, near-axis walls seen by only one pass, and
// corners whose push vectors conflict.
//
// Classes: GAP   = two near-parallel open edges from different sections with a measurable hole
//                  ("two objects connect with holes in between") -- the priority class.
//          CORNER= a shared edge between two non-coplanar wall polys (walls touching).
//          JOINT = a GAP whose sides belong to different bg entities (static vs dyna: doors etc).
// Every candidate is then verified with the engine's own line test threading through the hole;
// verified seams are auto-highlighted in-world.
// ============================================================================================

enum SceneSeamClass : uint8_t {
    SEAM_GAP = 0,    // paired open edges with a real hole between two sections
    SEAM_CORNER = 1, // shared (manifold) edge between two non-coplanar walls
    SEAM_JOINT = 2,  // gap whose sides belong to different bg entities (static/dyna)
    SEAM_PLANEX = 3, // plane-INTERSECTION of two overlapping walls -- NO mesh edge at the seam.
                     // Topology-independent: catches the common OoT corner where one wall's face
                     // continues behind the other. Distinct color/class since the clip approach
                     // differs (you thread the plane crossing line, not an edge gap).
};

static const char* kSeamClassNames[4] = { "Gap", "Corner", "Joint", "Overlap" };
static constexpr int kSeamClassCount = 4;

struct SceneSeam {
    uint8_t cls;
    Vec3f a, b;     // seam span (chain-merged)
    f32 gapWidth;   // measured hole width; 0 for shared-edge corners
    f32 length;
    f32 verticality; // |unit dir . up|
    s16 throughYaw;  // horizontal travel yaw THROUGH the gap
    PolyRef pa, pb;  // representative polys on each side (pb may be {-1,...})
    std::vector<Vec3f> holes;   // #1 thin-ray threadable points (broad, seeds the through dir)
    std::vector<Vec3f> pockets; // #1 sphere-OCCUPIABLE centers: Link's real radius fits with no
                                //    net push-out -- the true "Link can sit inside this seam" test
    bool probed = false;
    f32 score = 0.0f;
    int lastTestGreens = -1;  // -1 = not tested; otherwise hunt-battery clip count
    f32 lastTestBestSpeed = 0.0f;
    // #3 guard profile: which sphere pass(es) guard each side. bit0 = X-pass (|nx|/xz >= 0.4),
    // bit1 = Z-pass (|nz|/xz >= 0.4). crossAxis = sides guarded by DIFFERENT single axes (the
    // canonical corner clip); weakGuard = a side sits in the [0.4,0.55] band (largest catch
    // window, most exploitable).
    uint8_t guardA = 0, guardB = 0;
    bool crossAxis = false;
    bool weakGuard = false;
};

struct SeamMapConfig {
    bool autoScan = true;
    bool includeDyna = true;
    f32 minLength = 40.0f;   // "large seams only"
    f32 maxGap = 40.0f;
    bool classEnabled[kSeamClassCount] = { true, true, true, true };
    bool planeCorners = true;  // run the plane-intersection corner pass (overlapping walls)
    f32 planeProximity = 16.0f; // how close the intersection line must run to BOTH poly footprints
    bool confirmedOnly = true;     // highlight/list only seams with verified holes
    bool showClippableOnly = false; // table filter: only Auto-Hunt-confirmed clippable seams
    int probeBudget = 300;          // verification line tests per frame
};

static SeamMapConfig sSeamCfg;
static std::vector<SceneSeam> sSeams;
static int sSelSceneSeam = -1;
static bool sSeamScanRequested = false;
static size_t sSeamProbeCursor = 0; // verification progress (seam index)
static char sSeamStatus[256] = "No seam scan yet.";

// Horizontal travel yaw through a gap, from the adjacent wall normals (which point OUT of the
// solid): travel INTO the wall plane = opposite the average normal. Falls back to the seam-line
// perpendicular when the normals cancel (opposing walls of a thin slit).
static s16 SeamThroughYaw(const Vec3f& nA, const Vec3f& nB, const Vec3f& seamDir) {
    Vec3f sum = VecAdd(nA, nB);
    sum.y = 0.0f;
    if (VecLen(sum) > 0.1f) {
        return (s16)(Math_Atan2S(sum.z, sum.x) + 0x8000);
    }
    Vec3f perp = VecCross(seamDir, Vec3f{ 0.0f, 1.0f, 0.0f });
    perp.y = 0.0f;
    if (VecLen(perp) < 0.05f) {
        perp = nA;
        perp.y = 0.0f;
    }
    return Math_Atan2S(perp.z, perp.x);
}

static Vec3f PolyNormalF(const PolyRef& ref) {
    CollisionPoly* poly = RefPoly(ref);
    return { COLPOLY_GET_NORMAL(poly->normal.x), COLPOLY_GET_NORMAL(poly->normal.y),
             COLPOLY_GET_NORMAL(poly->normal.z) };
}

// #3 guard profile of one wall side, from the sphere pass's own gating: the Z-pass skips a poly
// when |nz|/xz < 0.4, the X-pass when |nx|/xz < 0.4 (z_bgcheck.c BgCheck_SphVsStaticWall). bit0 =
// X-pass guards, bit1 = Z-pass guards. A side guarded by only ONE axis is half-blind; two such
// sides guarded by DIFFERENT axes is the corner-clip sweet spot.
static uint8_t SideGuard(const Vec3f& n, bool* weak) {
    f32 xz = sqrtf(n.x * n.x + n.z * n.z);
    if (xz < 0.001f) {
        if (weak) {
            *weak = false;
        }
        return 0; // flat floor/ceiling: not a wall guard at all
    }
    f32 rx = fabsf(n.x) / xz;
    f32 rz = fabsf(n.z) / xz;
    uint8_t g = 0;
    if (rx >= 0.4f) {
        g |= 1;
    }
    if (rz >= 0.4f) {
        g |= 2;
    }
    if (weak) {
        // Either active ratio sitting just above the cutoff = oversized catch window, most prone.
        *weak = (rx >= 0.4f && rx <= 0.55f) || (rz >= 0.4f && rz <= 0.55f);
    }
    return g;
}

// #1 sphere residency: does Link's real collision sphere fit at `center` with no net push-out?
// Passing prev==next makes BgCheck_EntitySphVsWall3 skip its movement line test (dx=dz=0) and run
// ONLY the two axis sphere passes -- exactly "is this a valid resting center for a radius-r body".
static bool SphereOccupiable(CollisionContext* colCtx, const Vec3f& center, f32 radius) {
    Vec3f next = center, prev = center, result;
    CollisionPoly* poly = nullptr;
    s32 bgId;
    BgCheck_EntitySphVsWall3(colCtx, &result, &next, &prev, radius, &poly, &bgId, NULL, 26.0f);
    return DistXYZ(result, center) < 0.5f;
}

// Merge collinear seam segments (same class, touching endpoints, aligned directions) into long
// seams so a wall-section boundary reads as ONE entry instead of a stack of triangle edges.
// Near-linear chain merge via an endpoint spatial hash. The previous version set merged=true and
// restarted the whole O(n^2) double loop on EVERY single merge -- effectively O(n^3) on the game
// thread, which froze (read: "crashed") the game on detailed scenes with thousands of raw seams.
// Here each seam greedily absorbs collinear, same-class neighbors that touch one of its endpoints,
// found by quantized-endpoint lookup; stale map entries for already-merged seams are skipped via
// the dead[] flag plus an endpoint re-check, so no rebuild is needed.
static void SeamMap_MergeChains(std::vector<SceneSeam>& seams) {
    if (seams.size() < 2) {
        return;
    }
    auto qkey = [](const Vec3f& p) -> uint64_t {
        int16_t xi = (int16_t)lroundf(p.x / 2.0f);
        int16_t yi = (int16_t)lroundf(p.y / 2.0f);
        int16_t zi = (int16_t)lroundf(p.z / 2.0f);
        return ((uint64_t)(uint16_t)xi << 32) ^ ((uint64_t)(uint16_t)yi << 16) ^ (uint64_t)(uint16_t)zi;
    };
    std::unordered_multimap<uint64_t, int> endpointMap;
    endpointMap.reserve(seams.size() * 2);
    for (int i = 0; i < (int)seams.size(); i++) {
        endpointMap.emplace(qkey(seams[i].a), i);
        endpointMap.emplace(qkey(seams[i].b), i);
    }
    std::vector<bool> dead(seams.size(), false);
    for (int i = 0; i < (int)seams.size(); i++) {
        if (dead[i]) {
            continue;
        }
        bool extended = true;
        int guard = 0;
        while (extended && guard++ < 4096) {
            extended = false;
            for (int endSel = 0; endSel < 2 && !extended; endSel++) {
                Vec3f endP = (endSel == 0) ? seams[i].a : seams[i].b;
                auto range = endpointMap.equal_range(qkey(endP));
                for (auto it = range.first; it != range.second; ++it) {
                    int j = it->second;
                    if (j == i || dead[j] || seams[j].cls != seams[i].cls) {
                        continue;
                    }
                    Vec3f di = VecNorm(VecSub(seams[i].b, seams[i].a));
                    Vec3f dj = VecNorm(VecSub(seams[j].b, seams[j].a));
                    if (fabsf(VecDot(di, dj)) < 0.98f) {
                        continue;
                    }
                    Vec3f* je = (DistXYZ(seams[j].a, endP) <= 1.5f)   ? &seams[j].a
                                : (DistXYZ(seams[j].b, endP) <= 1.5f) ? &seams[j].b
                                                                      : nullptr;
                    if (je == nullptr) {
                        continue; // stale bucket entry (quantization collision)
                    }
                    Vec3f jFar = (je == &seams[j].a) ? seams[j].b : seams[j].a;
                    if (endSel == 0) {
                        seams[i].a = jFar;
                    } else {
                        seams[i].b = jFar;
                    }
                    seams[i].gapWidth = std::max(seams[i].gapWidth, seams[j].gapWidth);
                    dead[j] = true;
                    endpointMap.emplace(qkey(jFar), i);
                    extended = true;
                    break;
                }
            }
        }
    }
    std::vector<SceneSeam> out;
    out.reserve(seams.size());
    for (int i = 0; i < (int)seams.size(); i++) {
        if (!dead[i]) {
            out.push_back(seams[i]);
        }
    }
    seams.swap(out);
}

static void SeamMap_Scan() {
    sSeams.clear();
    sSelSceneSeam = -1;
    sSeamProbeCursor = 0;
    if (gPlayState == nullptr || gPlayState->colCtx.colHeader == nullptr) {
        snprintf(sSeamStatus, sizeof(sSeamStatus), "No scene loaded.");
        return;
    }
    clock_t t0 = clock();

    std::vector<PolyRef> polys;
    CollectPolys(polys, sSeamCfg.includeDyna);

    // Wall-only edge map (canonical vertex keys merge duplicated coordinates across sections).
    struct SeamEdgeRec {
        int count = 0;
        PolyRef poly[2] = { { -1, BGCHECK_SCENE }, { -1, BGCHECK_SCENE } };
        uint64_t ka = 0, kb = 0;
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, SeamEdgeRec, PairHash> edges;
    edges.reserve(polys.size() * 2);

    // Wall polys cached for the plane-intersection corner pass (#overlap): ref, unit normal,
    // verts, centroid. Built here so we walk `polys` once.
    struct WallPolyRec {
        PolyRef ref;
        Vec3f n;
        Vec3f v[3];
        Vec3f centroid;
    };
    std::vector<WallPolyRec> wallPolys;
    wallPolys.reserve(polys.size());

    for (const PolyRef& ref : polys) {
        CollisionPoly* poly = RefPoly(ref);
        if (!PolyIsWall(poly) || PolyIgnoresEntities(poly)) {
            continue;
        }
        Vec3s verts[3];
        RefVerts(ref, verts);
        WallPolyRec wp;
        wp.ref = ref;
        wp.n = PolyNormalF(ref);
        wp.v[0] = Vec3sToF(verts[0]);
        wp.v[1] = Vec3sToF(verts[1]);
        wp.v[2] = Vec3sToF(verts[2]);
        wp.centroid = VecScale(VecAdd(VecAdd(wp.v[0], wp.v[1]), wp.v[2]), 1.0f / 3.0f);
        wallPolys.push_back(wp);
        uint64_t keys[3] = { VtxKey(verts[0]), VtxKey(verts[1]), VtxKey(verts[2]) };
        for (int e = 0; e < 3; e++) {
            uint64_t ka = keys[e], kb = keys[(e + 1) % 3];
            if (ka == kb) {
                continue;
            }
            auto key = std::make_pair(std::min(ka, kb), std::max(ka, kb));
            SeamEdgeRec& rec = edges[key];
            if (rec.count < 2) {
                rec.poly[rec.count] = ref;
            }
            rec.ka = key.first;
            rec.kb = key.second;
            rec.count++;
        }
    }

    // CORNER seams: shared edges between non-coplanar walls (walls touching each other).
    // Safety ceiling: even with the near-linear merge, a pathological scene shouldn't build an
    // unbounded raw vector on the game thread. Corners are the explosive class, so they yield
    // first when the cap is hit; gap/joint seams (rare, valuable) keep going.
    constexpr size_t kMaxRawSeams = 16000;

    std::vector<SceneSeam> raw;
    struct OpenSeamEdge {
        Vec3f a, b;
        PolyRef poly;
    };
    std::vector<OpenSeamEdge> open;
    for (auto& [key, rec] : edges) {
        Vec3f a = Vec3sToF(KeyToVtx(rec.ka));
        Vec3f b = Vec3sToF(KeyToVtx(rec.kb));
        if (rec.count == 1) {
            open.push_back({ a, b, rec.poly[0] });
            continue;
        }
        if (rec.count != 2) {
            continue; // non-manifold stack: skip
        }
        if (raw.size() >= kMaxRawSeams) {
            continue; // ceiling hit: stop adding corners (the flooding class)
        }
        Vec3f nA = PolyNormalF(rec.poly[0]);
        Vec3f nB = PolyNormalF(rec.poly[1]);
        // Require a genuine angle between the walls (>~45 deg). The old 0.95 threshold counted
        // every faintly-angled adjacent triangle pair as a "corner", flooding the scan with tens
        // of thousands of fragments from curved/detailed walls.
        if (VecDot(nA, nB) > 0.7f) {
            continue; // near-coplanar (quad diagonal or gentle curvature): not a structural corner
        }
        SceneSeam s{};
        s.cls = SEAM_CORNER;
        s.a = a;
        s.b = b;
        s.gapWidth = 0.0f;
        s.pa = rec.poly[0];
        s.pb = rec.poly[1];
        Vec3f dir = VecNorm(VecSub(b, a));
        s.throughYaw = SeamThroughYaw(nA, nB, dir);
        raw.push_back(s);
    }

    // GAP / JOINT seams: near-parallel open-edge pairs from different places with a real hole
    // between them. Spatial-binned pairing, then the seam line is the midline of the overlap.
    {
        constexpr f32 kBin = 128.0f;
        std::unordered_map<uint64_t, std::vector<int>> bins;
        auto binKey = [&](f32 x, f32 z) {
            return ((uint64_t)(uint32_t)(int32_t)floorf(x / kBin) << 32) | (uint32_t)(int32_t)floorf(z / kBin);
        };
        for (int i = 0; i < (int)open.size(); i++) {
            Vec3f mid = VecScale(VecAdd(open[i].a, open[i].b), 0.5f);
            bins[binKey(mid.x, mid.z)].push_back(i);
        }
        for (int i = 0; i < (int)open.size(); i++) {
            Vec3f di = VecNorm(VecSub(open[i].b, open[i].a));
            Vec3f midI = VecScale(VecAdd(open[i].a, open[i].b), 0.5f);
            for (int dx = -1; dx <= 1; dx++) {
                for (int dz = -1; dz <= 1; dz++) {
                    auto it = bins.find(binKey(midI.x + dx * kBin, midI.z + dz * kBin));
                    if (it == bins.end()) {
                        continue;
                    }
                    for (int j : it->second) {
                        if (j <= i) {
                            continue;
                        }
                        Vec3f dj = VecNorm(VecSub(open[j].b, open[j].a));
                        if (fabsf(VecDot(di, dj)) < 0.94f) {
                            continue;
                        }
                        f32 gap = SegSegDist(open[i].a, open[i].b, open[j].a, open[j].b);
                        if (gap < 0.05f || gap > sSeamCfg.maxGap) {
                            continue;
                        }
                        SceneSeam s{};
                        s.cls = (open[i].poly.bgId != open[j].poly.bgId) ? SEAM_JOINT : SEAM_GAP;
                        // midline of the two edges; if the edges run in opposite directions,
                        // pair i.a with j.b (matching ends) rather than j.a.
                        bool opposed = VecDot(di, dj) < 0.0f;
                        s.a = VecScale(VecAdd(open[i].a, opposed ? open[j].b : open[j].a), 0.5f);
                        s.b = VecScale(VecAdd(open[i].b, opposed ? open[j].a : open[j].b), 0.5f);
                        s.gapWidth = gap;
                        s.pa = open[i].poly;
                        s.pb = open[j].poly;
                        Vec3f dir = VecNorm(VecSub(s.b, s.a));
                        s.throughYaw = SeamThroughYaw(PolyNormalF(s.pa), PolyNormalF(s.pb), dir);
                        raw.push_back(s);
                    }
                }
            }
        }
    }

    // OVERLAP corners (plane-intersection): the common OoT corner where two walls overlap and the
    // seam has NO mesh edge -- invisible to the edge passes above. For nearby wall-poly pairs with
    // differing normals, intersect their planes, clip the line to where both footprints sit, and
    // emit a corner there. Topology-independent: catches flush/overlapping/T-junction corners.
    if (sSeamCfg.planeCorners) {
        constexpr f32 kBin = 160.0f;
        std::unordered_map<uint64_t, std::vector<int>> bins;
        auto binKey = [&](const Vec3f& c) {
            return ((uint64_t)(uint32_t)(int32_t)floorf(c.x / kBin) << 32) | (uint32_t)(int32_t)floorf(c.z / kBin);
        };
        for (int i = 0; i < (int)wallPolys.size(); i++) {
            bins[binKey(wallPolys[i].centroid)].push_back(i);
        }
        for (int i = 0; i < (int)wallPolys.size() && raw.size() < kMaxRawSeams; i++) {
            const WallPolyRec& A = wallPolys[i];
            int emitted = 0, tested = 0;
            Vec3f bc = A.centroid;
            for (int dx = -1; dx <= 1 && emitted < 3; dx++) {
                for (int dz = -1; dz <= 1 && emitted < 3; dz++) {
                    auto it = bins.find(binKey({ bc.x + dx * kBin, 0.0f, bc.z + dz * kBin }));
                    if (it == bins.end()) {
                        continue;
                    }
                    for (int j : it->second) {
                        if (j <= i) {
                            continue; // BUG FIX: was `break`, which abandoned the whole bin the
                                      // moment any earlier-indexed poly appeared -- bins are
                                      // unsorted, so most valid corner pairs were never tested.
                        }
                        if (emitted >= 3 || ++tested > 48) {
                            break; // per-poly caps
                        }
                        const WallPolyRec& B = wallPolys[j];
                        f32 nd = VecDot(A.n, B.n);
                        if (nd > 0.7f || nd < -0.92f) {
                            continue; // too similar (same wall) or opposing faces (degenerate line)
                        }
                        Vec3f L = VecCross(A.n, B.n);
                        f32 Llen = VecLen(L);
                        if (Llen < 0.1f) {
                            continue;
                        }
                        L = VecScale(L, 1.0f / Llen);
                        // point on both planes (n.p + d = 0): p0 = ((-dA)(nB x L)+(-dB)(L x nA))/(L.L)
                        f32 dA = (f32)RefPoly(A.ref)->dist;
                        f32 dB = (f32)RefPoly(B.ref)->dist;
                        Vec3f p0 = VecAdd(VecScale(VecCross(B.n, L), -dA), VecScale(VecCross(L, A.n), -dB));
                        // (L is unit, so L.L = 1)
                        // clip the infinite line to the along-line overlap of the two triangles
                        auto projRange = [&](const Vec3f v[3], f32& lo, f32& hi) {
                            lo = 1e30f;
                            hi = -1e30f;
                            for (int k = 0; k < 3; k++) {
                                f32 t = VecDot(VecSub(v[k], p0), L);
                                lo = std::min(lo, t);
                                hi = std::max(hi, t);
                            }
                        };
                        f32 aLo, aHi, bLo, bHi;
                        projRange(A.v, aLo, aHi);
                        projRange(B.v, bLo, bHi);
                        f32 lo = std::max(aLo, bLo), hi = std::min(aHi, bHi);
                        if (hi - lo < sSeamCfg.minLength * 0.4f) {
                            continue; // overlap too short
                        }
                        Vec3f sa = VecAdd(p0, VecScale(L, lo));
                        Vec3f sb = VecAdd(p0, VecScale(L, hi));
                        Vec3f mid = VecScale(VecAdd(sa, sb), 0.5f);
                        // the line must actually run ALONG both wall footprints, not just on their
                        // infinite planes far from the triangles
                        if (TriDist2D(mid, A.v, A.n) > sSeamCfg.planeProximity ||
                            TriDist2D(mid, B.v, B.n) > sSeamCfg.planeProximity) {
                            continue;
                        }
                        SceneSeam s{};
                        s.cls = SEAM_PLANEX;
                        s.a = sa;
                        s.b = sb;
                        s.gapWidth = 0.0f;
                        s.pa = A.ref;
                        s.pb = B.ref;
                        s.throughYaw = SeamThroughYaw(A.n, B.n, L);
                        raw.push_back(s);
                        emitted++;
                        if (raw.size() >= kMaxRawSeams) {
                            break;
                        }
                    }
                }
            }
        }
    }

    SeamMap_MergeChains(raw);

    // Finalize: length/verticality, "large seams only" filter, class filter, #3 guard profile,
    // score.
    for (SceneSeam& s : raw) {
        s.length = DistXYZ(s.a, s.b);
        Vec3f dir = VecNorm(VecSub(s.b, s.a));
        s.verticality = fabsf(dir.y);
        if (s.length < sSeamCfg.minLength && !(s.cls != SEAM_CORNER && s.length >= sSeamCfg.minLength * 0.5f)) {
            continue; // corners must be large; gaps/joints get a relaxed floor (they're rarer)
        }
        if (!sSeamCfg.classEnabled[s.cls]) {
            continue;
        }

        // #3 guard profile from the two sides' normals.
        bool weakA = false, weakB = false;
        s.guardA = SideGuard(PolyNormalF(s.pa), &weakA);
        s.guardB = (s.pb.polyId >= 0) ? SideGuard(PolyNormalF(s.pb), &weakB) : s.guardA;
        // Cross-axis: each side guarded by a single, DIFFERENT axis (one X-only, one Z-only) --
        // the classic corner clip where each pass guards only its own side and the diagonal
        // approach threads between. popcount==1 each and disjoint bits.
        auto single = [](uint8_t g) { return g == 1 || g == 2; };
        s.crossAxis = single(s.guardA) && single(s.guardB) && (s.guardA != s.guardB);
        s.weakGuard = weakA || weakB;
        // Refine the through-direction toward the blind axis when a side is single-guarded: push
        // ALONG the axis the guarding pass can't see. For an X-only-guarded side that's the Z
        // axis, and vice-versa; blend toward it from the normal-derived yaw.
        if (single(s.guardA) != single(s.guardB) || s.crossAxis) {
            // dominant blind axis across the two sides
            bool blindZ = !((s.guardA | s.guardB) & 2); // neither side Z-guarded -> Z is the gap
            bool blindX = !((s.guardA | s.guardB) & 1);
            if (blindZ && !blindX) {
                s.throughYaw = (Math_CosS(s.throughYaw) >= 0) ? 0 : (s16)0x8000; // +Z / -Z
            } else if (blindX && !blindZ) {
                s.throughYaw = (Math_SinS(s.throughYaw) >= 0) ? 0x4000 : (s16)0xC000; // +X / -X
            }
        }

        s.score = s.length * 0.2f + s.verticality * 20.0f +
                  ((s.cls == SEAM_GAP && s.gapWidth > 0.5f && s.gapWidth < 30.0f) ? 30.0f : 0.0f) +
                  (s.cls == SEAM_JOINT ? 10.0f : 0.0f) + (s.cls == SEAM_PLANEX ? 35.0f : 0.0f) +
                  (s.crossAxis ? 40.0f : 0.0f) + (s.weakGuard ? 15.0f : 0.0f);
        sSeams.push_back(s);
    }
    std::sort(sSeams.begin(), sSeams.end(), [](const SceneSeam& x, const SceneSeam& y) { return x.score > y.score; });
    if (sSeams.size() > 600) {
        sSeams.resize(600);
    }

    double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
    snprintf(sSeamStatus, sizeof(sSeamStatus), "%zu seams (%zu raw edges) in %.1f ms; verifying gaps...",
             sSeams.size(), edges.size(), ms);
}

// Budgeted engine verification. Two tests per seam sample:
//   - ray (BgCheck_EntityLineTest1) -> "holes": a thin line threads the gap. Broad but optimistic.
//   - #1 sphere residency (SphereOccupiable) -> "pockets": Link's REAL radius fits with no net
//     push-out. This is the true "Link can be inside this seam" signal; a seam with pockets is
//     genuinely occupiable, while ray-only holes are usually too tight for the sphere.
// Confirmation/highlight/ranking key on pockets; holes are kept for the through-dir display.
static void SeamMap_VerifyService() {
    if (gPlayState == nullptr || sSeamProbeCursor >= sSeams.size()) {
        return;
    }
    CollisionContext* colCtx = &gPlayState->colCtx;
    f32 radius = EffectiveRadius();
    int budget = sSeamCfg.probeBudget;
    while (budget > 0 && sSeamProbeCursor < sSeams.size()) {
        SceneSeam& s = sSeams[sSeamProbeCursor];
        if (s.probed) {
            sSeamProbeCursor++;
            continue;
        }
        Vec3f dir = VecNorm(VecSub(s.b, s.a));
        Vec3f through = { Math_SinS(s.throughYaw), 0.0f, Math_CosS(s.throughYaw) };
        int samples = std::clamp((int)(s.length / 10.0f), 3, 16);
        for (int n = 0; n <= samples; n++) {
            Vec3f p = VecAdd(s.a, VecScale(VecSub(s.b, s.a), (f32)n / samples));
            // thin-ray hole (1 cast)
            Vec3f from = VecSub(p, VecScale(through, 6.0f));
            Vec3f to = VecAdd(p, VecScale(through, 6.0f));
            Vec3f hitPos;
            CollisionPoly* hitPoly = nullptr;
            s32 hitBgId;
            if (!BgCheck_EntityLineTest1(colCtx, &from, &to, &hitPos, &hitPoly, true, true, true, true, &hitBgId)) {
                if (s.holes.size() < 24) {
                    s.holes.push_back(p);
                }
            }
            budget--;
            // #1 sphere residency: test the seam-line center and a couple of depths into the gap.
            for (f32 depth : { 0.0f, -4.0f, 4.0f }) {
                Vec3f c = VecAdd(p, VecScale(through, depth));
                if (SphereOccupiable(colCtx, c, radius)) {
                    if (s.pockets.size() < 24) {
                        s.pockets.push_back(c);
                    }
                    break; // one occupiable depth at this sample is enough
                }
                budget -= 3; // sphere pass is several axis-poly tests
            }
        }
        s.probed = true;
        if (!s.pockets.empty()) {
            s.score += 80.0f + 6.0f * s.pockets.size(); // occupiable pockets are the strong signal
        } else if (!s.holes.empty()) {
            s.score += 20.0f; // ray-only: a hole exists but the sphere likely won't fit
        }
        sSeamProbeCursor++;
    }
    if (sSeamProbeCursor >= sSeams.size() && !sSeams.empty()) {
        std::sort(sSeams.begin(), sSeams.end(),
                  [](const SceneSeam& x, const SceneSeam& y) { return x.score > y.score; });
        size_t occupiable = 0;
        for (const SceneSeam& s : sSeams) {
            occupiable += !s.pockets.empty();
        }
        static size_t lastReported = SIZE_MAX;
        if (lastReported != sSeams.size()) {
            lastReported = sSeams.size();
            snprintf(sSeamStatus, sizeof(sSeamStatus), "%zu seams, %zu sphere-occupiable (Link fits).",
                     sSeams.size(), occupiable);
        }
    }
}

// ============================================================================================
// [REMOVED] Reachability flood-fill. Thrown away by design consensus: its premise -- a clip =
// a contiguous corridor of stationary sphere-occupiable cells -- is wrong for the dominant
// single-frame-penetration clip (no occupiable intermediate), so it produced false "sealed"
// verdicts; and a voxel grid is the wrong substrate to even visualize from (clips live in
// sub-cell slivers the discretized grid can't represent). The multi-frame "settle-and-squeeze"
// coverage it was meant to provide is to be recovered by a settle-variant GHOST resolved against
// the real collision mesh (same trusted substrate), behind the calibration gate.
// ============================================================================================

// ============================================================================================
// Ghost Sweep (headless bgcheck trajectories)
// ============================================================================================

// Pure per-trial simulation state, shared by the sweep and click-to-inspect resimulation so the
// latter can't touch sweep globals.
struct GhostSim {
    Vec3f cur, prev;
    f32 velY = 0.0f;
    int frame = 0;
};

struct GhostState {
    bool running = false;
    SweepConfig cfg;     // snapshot taken at start so mid-sweep UI edits don't skew results
    Vec3f basePos;
    int i = 0, j = 0, k = 0; // yaw / speed / offset indices
    s16 trialYaw = 0;        // facing for the current trial (aim-mode dependent)
    GhostSim sim;
    int budget = 600;
};

static GhostState sGhost;
static std::deque<std::pair<size_t, std::vector<Vec3f>>> sGhostSuccessTrajs; // cell index -> points
static constexpr size_t kMaxSuccessTrajs = 192;
static std::vector<Vec3f> sGhostCurTraj;
static char sGhostStatus[256] = "Idle.";

static bool GhostAdvanceCell(GhostState& g) {
    g.k++;
    if (g.k >= g.cfg.OffCount()) {
        g.k = 0;
        g.i++;
        if (g.i >= g.cfg.YawCount()) {
            g.i = 0;
            g.j++;
            if (g.j >= g.cfg.SpeedCount()) {
                return false;
            }
        }
    }
    return true;
}

static void GhostSimInit(const Vec3f& start, GhostSim& sim) {
    sim.cur = start;
    sim.prev = sim.cur;
    sim.velY = 0.0f;
    sim.frame = 0;
}

// One simulated game frame: integrate at the trial's yaw/speed, resolve against walls exactly
// like the player's wall pass (Wall3 variant: Actor_UpdateBgCheckInfo with flags & 1, !(flags & 0x80)),
// then apply the Y mode. Returns true when the predicate fired on this step's segment.
static bool GhostSimStep(const SweepConfig& cfg, s16 yaw, f32 speed, GhostSim& sim) {
    CollisionContext* colCtx = &gPlayState->colCtx;
    sim.prev = sim.cur;
    Vec3f next = sim.cur;
    next.x += Math_SinS(yaw) * speed * kSpeedToDisp;
    next.z += Math_CosS(yaw) * speed * kSpeedToDisp;
    if (cfg.yMode == 2) {
        sim.velY = std::max(sim.velY + cfg.gravity, cfg.terminalVel);
        next.y += sim.velY * kSpeedToDisp;
    }

    Vec3f resolved;
    CollisionPoly* poly = nullptr;
    s32 bgId;
    // NULL actor: skips the player NoClip cheat early-out and any dyna self-exclusion.
    BgCheck_EntitySphVsWall3(colCtx, &resolved, &next, &sim.prev, cfg.radius, &poly, &bgId, NULL, cfg.checkHeight);
    sim.cur = resolved;

    if (cfg.yMode == 1) {
        Vec3f probe = sim.cur;
        probe.y += 50.0f;
        CollisionPoly* fpoly = nullptr;
        s32 fbgId;
        f32 floorY = BgCheck_EntityRaycastFloor3(colCtx, &fpoly, &fbgId, &probe);
        if (floorY > BGCHECK_Y_MIN && fabsf(floorY - sim.cur.y) <= 60.0f) {
            sim.cur.y = floorY;
        }
    }
    sim.frame++;

    if (sPred.usePlane && ClipCrossed(sMark, sim.prev, sim.cur, cfg)) {
        return true;
    }
    if (sPred.useGoal && GoalReached(sGoal, sim.prev, sim.cur)) {
        return true;
    }
    return false;
}

static void GhostBeginTrial(GhostState& g) {
    Vec3f start;
    s16 travelYaw;
    g.cfg.TrialPose(g.basePos, g.i, g.j, g.k, start, g.trialYaw, travelYaw);
    GhostSimInit(start, g.sim);
    sGhostCurTraj.clear();
    sGhostCurTraj.push_back(g.sim.cur);
}

static void Ghost_Start() {
    if (gPlayState == nullptr || gPlayState->colCtx.colHeader == nullptr) {
        snprintf(sGhostStatus, sizeof(sGhostStatus), "No scene loaded.");
        return;
    }
    if (!sBasePoseValid) {
        snprintf(sGhostStatus, sizeof(sGhostStatus), "Set a base pose first.");
        return;
    }
    if (!sMark.valid && !sGoal.valid) {
        snprintf(sGhostStatus, sizeof(sGhostStatus), "Mark a wall or set a goal point first.");
        return;
    }
    if (sCfg.aimMode == 1 && !sSeam.valid) {
        snprintf(sGhostStatus, sizeof(sGhostStatus), "Mark a seam first (Gap Atlas finding or Probe leak).");
        return;
    }
    sGhost.cfg = sCfg;
    sGhost.cfg.radius = EffectiveRadius();
    sGhost.cfg.radiusFromLink = false;
    sGhost.cfg.seamA = sSeam.a;
    sGhost.cfg.seamB = sSeam.b;
    if (sGhost.cfg.aimFromNormal && !sGhost.cfg.aimNormalExplicit && sMark.valid) {
        sGhost.cfg.aimNormalYaw = (uint16_t)(Math_Atan2S(sMark.n.z, sMark.n.x) + 0x8000);
    }
    sGhost.basePos = sBasePos;
    sGhost.i = sGhost.j = sGhost.k = 0;
    sGhostResults.Reset(sGhost.cfg);
    sGhostSuccessTrajs.clear();
    GhostBeginTrial(sGhost);
    sGhost.running = true;
}

static void GhostFinishTrial(GhostState& g, uint8_t outcome) {
    size_t idx = sGhostResults.Index(g.i, g.j, g.k);
    sGhostResults.outcome[idx] = outcome;
    sGhostResults.endPos[idx] = g.sim.cur;
    sGhostResults.framesUsed[idx] = (uint16_t)g.sim.frame;
    if (outcome == OUTCOME_SUCCESS) {
        if (sGhostSuccessTrajs.size() >= kMaxSuccessTrajs) {
            sGhostSuccessTrajs.pop_front();
        }
        sGhostSuccessTrajs.push_back({ idx, sGhostCurTraj });
    }
    if (!GhostAdvanceCell(g)) {
        g.running = false;
        size_t successes = 0;
        for (uint8_t o : sGhostResults.outcome) {
            successes += (o == OUTCOME_SUCCESS);
        }
        snprintf(sGhostStatus, sizeof(sGhostStatus), "Done: %zu/%zu trials clipped.", successes,
                 sGhostResults.Total());
    } else {
        GhostBeginTrial(g);
    }
}

static void Ghost_Service() {
    if (!sGhost.running || gPlayState == nullptr) {
        return;
    }
    for (int n = 0; n < sGhost.budget && sGhost.running; n++) {
        GhostState& g = sGhost;
        bool success = GhostSimStep(g.cfg, g.trialYaw, g.cfg.SpeedAt(g.j), g.sim);
        if (sGhostCurTraj.size() < 256) {
            sGhostCurTraj.push_back(g.sim.cur);
        }
        if (success) {
            GhostFinishTrial(g, OUTCOME_SUCCESS);
        } else if (g.sim.frame >= g.cfg.frames) {
            GhostFinishTrial(g, OUTCOME_FAIL);
        }
    }
    if (sGhost.running) {
        size_t done = ((size_t)sGhost.j * sGhost.cfg.YawCount() + sGhost.i) * sGhost.cfg.OffCount() + sGhost.k;
        snprintf(sGhostStatus, sizeof(sGhostStatus), "Sweeping... %zu/%zu trials.", done, sGhostResults.Total());
    }
}

// Re-simulates one cell (all its frames) and returns the trajectory; used for click-to-inspect
// on cells whose trajectory wasn't retained. Purely local state, so it can't disturb a sweep
// that's still running, and the deterministic integration reproduces the original run exactly.
static std::vector<Vec3f> GhostResimulate(int i, int j, int k) {
    std::vector<Vec3f> traj;
    if (gPlayState == nullptr || !sGhostResults.Valid()) {
        return traj;
    }
    const SweepConfig& cfg = sGhost.cfg;
    GhostSim sim;
    Vec3f start;
    s16 yaw, travelYaw;
    cfg.TrialPose(sGhost.basePos, i, j, k, start, yaw, travelYaw);
    GhostSimInit(start, sim);
    traj.push_back(sim.cur);
    for (int f = 0; f < cfg.frames; f++) {
        bool success = GhostSimStep(cfg, yaw, cfg.SpeedAt(j), sim);
        traj.push_back(sim.cur);
        if (success) {
            break;
        }
    }
    return traj;
}

// ============================================================================================
// Live Sweep (savestate-driven trials on the real Link)
// ============================================================================================

// Tooling savestate slots, far away from the user-facing F5 slots and the macro rewind ring.
static constexpr unsigned int kLiveBaseSlot = 0xC11B0000u;

enum class LiveState {
    Idle,
    LoadTrial,   // QuietLoad base + force pose, then run
    RunTrial,
    Finish,      // optional base restore, then Idle
    LoadReplay,  // like LoadTrial but for a single watched cell, no advance, no restore
    RunReplay,
};

struct LiveSweep {
    LiveState state = LiveState::Idle;
    SweepConfig cfg;
    Vec3f basePos;
    size_t trial = 0;     // linear index over the grid
    int framesLeft = 0;
    int sustainLeft = 0;
    f32 startSign = 0.0f;
    Vec3f prevPos;
    s8 startRoom = -1;
    uint32_t lastFrames = 0; // GameState.frames, to detect whether a tick actually ran
    int trialFrames = 12;
    int sustainFrames = 6;
    bool onlyGhostPass = false;
    bool restoreAtEnd = true;
    size_t replayIdx = 0;
    size_t doneCount = 0;
    size_t successCount = 0;
};

static LiveSweep sLive;
static char sLiveStatus[256] = "Idle.";

static void LiveCellFromIndex(const SweepConfig& cfg, size_t idx, int& i, int& j, int& k) {
    int offCount = cfg.OffCount(), yawCount = cfg.YawCount();
    k = (int)(idx % offCount);
    i = (int)((idx / offCount) % yawCount);
    j = (int)(idx / ((size_t)offCount * yawCount));
}

static bool LiveTrialSkipped(size_t idx) {
    if (!sLive.onlyGhostPass || !sGhostResults.Valid()) {
        return false;
    }
    if (sGhostResults.yawCount != sLiveResults.yawCount || sGhostResults.speedCount != sLiveResults.speedCount ||
        sGhostResults.offCount != sLiveResults.offCount) {
        return false; // grid changed between sweeps: never skip silently
    }
    return sGhostResults.outcome[idx] != OUTCOME_SUCCESS;
}

static void LiveForcePose(size_t idx, bool positionToo) {
    Player* player = GET_PLAYER(gPlayState);
    int i, j, k;
    LiveCellFromIndex(sLive.cfg, idx, i, j, k);
    Vec3f start;
    s16 yaw, travelYaw;
    sLive.cfg.TrialPose(sLive.basePos, i, j, k, start, yaw, travelYaw);
    f32 speed = sLive.cfg.SpeedAt(j);
    if (positionToo) {
        player->actor.world.pos = start;
        player->actor.prevPos = start;
        player->actor.velocity.y = 0.0f;
    }
    player->actor.shape.rot.y = yaw;
    player->actor.world.rot.y = yaw;
    player->yaw = yaw;
    player->linearVelocity = speed;
    player->actor.speedXZ = speed;
}

static bool LiveEvaluate(size_t idx) {
    Player* player = GET_PLAYER(gPlayState);
    Vec3f cur = player->actor.world.pos;
    bool success = false;
    if (sPred.usePlane && ClipCrossed(sMark, sLive.prevPos, cur, sLive.cfg)) {
        success = true;
    }
    if (sPred.useGoal && GoalReached(sGoal, sLive.prevPos, cur)) {
        success = true;
    }
    if (sPred.useTransition && gPlayState->transitionTrigger != 0) {
        success = true;
    }
    if (sPred.useRoomChange && gPlayState->roomCtx.curRoom.num != sLive.startRoom) {
        success = true;
    }
    sLive.prevPos = cur;
    return success;
}

static void LiveRecord(size_t idx, uint8_t outcome) {
    Player* player = GET_PLAYER(gPlayState);
    sLiveResults.outcome[idx] = outcome;
    sLiveResults.endPos[idx] = player->actor.world.pos;
    sLiveResults.framesUsed[idx] = (uint16_t)(sLive.trialFrames - sLive.framesLeft);
    sLive.doneCount++;
    if (outcome == OUTCOME_SUCCESS) {
        sLive.successCount++;
    }
}

static void Live_Start() {
    if (gPlayState == nullptr) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "No scene loaded.");
        return;
    }
    if (!sBasePoseValid) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "Set a base pose first.");
        return;
    }
    if (!sMark.valid && !sGoal.valid && !sPred.useTransition && !sPred.useRoomChange) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "No success predicate configured.");
        return;
    }
    if (sCfg.aimMode == 1 && !sSeam.valid) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "Mark a seam first (Gap Atlas finding or Probe leak).");
        return;
    }
    if (!SaveStates::QuietSave(kLiveBaseSlot)) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "Base savestate capture failed.");
        return;
    }
    sLive.cfg = sCfg;
    sLive.cfg.frames = sLive.trialFrames;
    sLive.cfg.seamA = sSeam.a;
    sLive.cfg.seamB = sSeam.b;
    if (sLive.cfg.aimFromNormal && !sLive.cfg.aimNormalExplicit && sMark.valid) {
        sLive.cfg.aimNormalYaw = (uint16_t)(Math_Atan2S(sMark.n.z, sMark.n.x) + 0x8000);
    }
    sLive.basePos = sBasePos;
    sLiveResults.Reset(sLive.cfg);
    sLive.trial = 0;
    sLive.doneCount = 0;
    sLive.successCount = 0;
    sLive.state = LiveState::LoadTrial;
    if (SohSaveAnywhere::Macro_StepIsPaused()) {
        SohSaveAnywhere::Macro_StepResume(); // trials need the game ticking
    }
    snprintf(sLiveStatus, sizeof(sLiveStatus), "Running %zu trials...", sLiveResults.Total());
}

static void Live_Abort(const char* why) {
    sLive.state = LiveState::Idle;
    snprintf(sLiveStatus, sizeof(sLiveStatus), "Aborted: %s", why);
}

static void Live_Service() {
    if (sLive.state == LiveState::Idle || gPlayState == nullptr) {
        return;
    }

    switch (sLive.state) {
        case LiveState::LoadTrial:
        case LiveState::LoadReplay: {
            bool replay = (sLive.state == LiveState::LoadReplay);
            size_t idx = replay ? sLive.replayIdx : sLive.trial;
            if (!replay) {
                // Skip cells filtered out by the ghost-pass funnel.
                while (sLive.trial < sLiveResults.Total() && LiveTrialSkipped(sLive.trial)) {
                    sLive.trial++;
                }
                if (sLive.trial >= sLiveResults.Total()) {
                    sLive.state = LiveState::Finish;
                    return;
                }
                idx = sLive.trial;
            }
            if (!SaveStates::QuietLoad(kLiveBaseSlot)) {
                Live_Abort("base state failed to load");
                return;
            }
            LiveForcePose(idx, true);
            Player* player = GET_PLAYER(gPlayState);
            sLive.prevPos = player->actor.world.pos;
            sLive.startSign = sMark.valid ? PlaneSignedDist(sMark, sLive.prevPos) : 0.0f;
            sLive.startRoom = gPlayState->roomCtx.curRoom.num;
            sLive.framesLeft = sLive.trialFrames;
            sLive.sustainLeft = sLive.sustainFrames;
            sLive.lastFrames = gPlayState->state.frames;
            sLive.state = replay ? LiveState::RunReplay : LiveState::RunTrial;
            return;
        }
        case LiveState::RunTrial:
        case LiveState::RunReplay: {
            if (gPlayState->state.frames == sLive.lastFrames) {
                return; // no tick ran this host frame (paused / lag)
            }
            sLive.lastFrames = gPlayState->state.frames;
            bool replay = (sLive.state == LiveState::RunReplay);
            size_t idx = replay ? sLive.replayIdx : sLive.trial;
            bool success = LiveEvaluate(idx);
            sLive.framesLeft--;
            if (sLive.sustainLeft > 0) {
                LiveForcePose(idx, false); // keep speed/yaw pinned for the next tick
                sLive.sustainLeft--;
            }
            if (success || sLive.framesLeft <= 0) {
                if (replay) {
                    sLive.state = LiveState::Idle;
                    snprintf(sLiveStatus, sizeof(sLiveStatus), "Replay finished (%s).",
                             success ? "clipped" : "no clip");
                } else {
                    LiveRecord(idx, success ? OUTCOME_SUCCESS : OUTCOME_FAIL);
                    sLive.trial++;
                    sLive.state = LiveState::LoadTrial;
                    snprintf(sLiveStatus, sizeof(sLiveStatus), "Trial %zu/%zu (%zu clips)...", sLive.doneCount,
                             sLiveResults.Total(), sLive.successCount);
                }
            }
            return;
        }
        case LiveState::Finish: {
            // Best-effort "put me back where I started". Can legitimately be refused (a trial that changed
            // scene makes the base state unrestorable), so say so rather than leaving Link silently displaced.
            const bool restoreFailed = sLive.restoreAtEnd && !SaveStates::QuietLoad(kLiveBaseSlot);
            sLive.state = LiveState::Idle;
            snprintf(sLiveStatus, sizeof(sLiveStatus), "Done: %zu clips / %zu trials.%s", sLive.successCount,
                     sLive.doneCount, restoreFailed ? " (could not restore start position - scene changed?)" : "");
            return;
        }
        default:
            return;
    }
}

static void ApplyTechPreset(const TechPreset& p) {
    sCfg.speedMin = p.spdMin;
    sCfg.speedMax = p.spdMax;
    sCfg.speedStep = p.spdStep;
    sCfg.frames = p.frames;
    sCfg.yMode = p.yMode;
    if (p.yMode == 2) {
        sCfg.gravity = -1.0f;
        sCfg.terminalVel = -20.0f;
    }
    sLive.trialFrames = p.frames;
    sLive.sustainFrames = p.liveSustain;
    sAppliedPreset = &p;
}

static size_t GhostGreenCount() {
    if (!sGhostResults.Valid()) {
        return 0;
    }
    size_t n = 0;
    for (uint8_t o : sGhostResults.outcome) {
        n += (o == OUTCOME_SUCCESS);
    }
    return n;
}

// The auto-funnel: verify the ghost sweep's greens on the real Link. Copies the GHOST's config
// (grid dims, aim mode, seam snapshot, resolved radius) instead of the live UI config, so the
// cell-for-cell funnel can never silently break because the grid was edited in between.
static void Live_StartFromGhost() {
    if (gPlayState == nullptr) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "No scene loaded.");
        return;
    }
    if (!sGhostResults.Valid() || GhostGreenCount() == 0) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "No ghost greens to verify.");
        return;
    }
    if (!SaveStates::QuietSave(kLiveBaseSlot)) {
        snprintf(sLiveStatus, sizeof(sLiveStatus), "Base savestate capture failed.");
        return;
    }
    sLive.cfg = sGhost.cfg;
    sLive.cfg.frames = sLive.trialFrames;
    sLive.basePos = sGhost.basePos;
    sLiveResults.Reset(sLive.cfg);
    sLive.onlyGhostPass = true;
    sLive.trial = 0;
    sLive.doneCount = 0;
    sLive.successCount = 0;
    sLive.state = LiveState::LoadTrial;
    if (SohSaveAnywhere::Macro_StepIsPaused()) {
        SohSaveAnywhere::Macro_StepResume();
    }
    snprintf(sLiveStatus, sizeof(sLiveStatus), "Verifying %zu ghost greens live...", GhostGreenCount());
}

// ============================================================================================
// Hunt orchestrator: a methodical multi-pass search around a marked seam. Each pass is a full
// ghost sweep; passes vary the approach DISTANCE (which also shifts the per-frame phase of where
// frame boundaries land on the wall plane - a real clip variable). Within a pass, start
// positions form a polar fan: aim points along the whole seam x incidence angles centered on the
// wall's inward normal (geometry-derived, so where Link happens to stand doesn't bias anything)
// x the preset's speed band. Greens from every pass accumulate into one hit log.
// ============================================================================================

struct HuntPass {
    f32 distance;
    f32 spdMin, spdMax, spdStep;
    int frames;
};

struct HuntHit {
    int pass;
    f32 distance;
    int i, j, k;
    s16 travelYaw;
    f32 speed;
    f32 off;
    uint16_t frames;
};

struct HuntState {
    bool active = false;
    int mode = 0;        // 0 = wall/seam hunt, 1 = goal-point hunt, 2 = seam-map battery
    int targetSeam = -1; // mode 2: index into sSeams to write the verdict back to
    int passIdx = 0;
    std::vector<HuntPass> passes; // kept after the hunt so log rows can re-run their pass
    std::vector<HuntHit> hits;
    SweepConfig cfgTemplate; // shared pass config; distance/speed window/frames overwritten per pass
    char status[256] = "No hunt yet.";
};

static HuntState sHunt;
static constexpr size_t kMaxHuntHits = 4000;

static void Hunt_CollectPass() {
    const SweepConfig& cfg = sGhost.cfg;
    for (int j = 0; j < sGhostResults.speedCount && sHunt.hits.size() < kMaxHuntHits; j++) {
        for (int i = 0; i < sGhostResults.yawCount; i++) {
            for (int k = 0; k < sGhostResults.offCount; k++) {
                size_t idx = sGhostResults.Index(i, j, k);
                if (sGhostResults.outcome[idx] != OUTCOME_SUCCESS) {
                    continue;
                }
                Vec3f start;
                s16 facing, travel;
                cfg.TrialPose(sGhost.basePos, i, j, k, start, facing, travel);
                sHunt.hits.push_back({ sHunt.passIdx, cfg.backOff, i, j, k, travel, cfg.SpeedAt(j), cfg.OffAt(k),
                                       sGhostResults.framesUsed[idx] });
                if (sHunt.hits.size() >= kMaxHuntHits) {
                    return;
                }
            }
        }
    }
}

static void Hunt_ApplyPass(const HuntPass& pass) {
    sCfg = sHunt.cfgTemplate;
    sCfg.backOff = pass.distance;
    sCfg.speedMin = pass.spdMin;
    sCfg.speedMax = pass.spdMax;
    sCfg.speedStep = pass.spdStep;
    sCfg.frames = pass.frames;
}

static void Hunt_StartPass() {
    Hunt_ApplyPass(sHunt.passes[sHunt.passIdx]);
    Ghost_Start();
    if (!sGhost.running) {
        sHunt.active = false;
        snprintf(sHunt.status, sizeof(sHunt.status), "Hunt aborted: %s", sGhostStatus);
        return;
    }
    sGhost.budget = std::max(sGhost.budget, 2500); // hunts are bulk work; don't crawl at UI budgets
    snprintf(sHunt.status, sizeof(sHunt.status), "Hunt pass %d/%zu (dist %.0f, spd %.0f..%.0f)... %zu clips so far.",
             sHunt.passIdx + 1, sHunt.passes.size(), sCfg.backOff, sCfg.speedMin, sCfg.speedMax, sHunt.hits.size());
}

static void Hunt_Service() {
    if (!sHunt.active || sGhost.running) {
        return;
    }
    // The current pass just finished: harvest it, then advance.
    Hunt_CollectPass();
    sHunt.passIdx++;
    if (sHunt.passIdx >= (int)sHunt.passes.size() || sHunt.hits.size() >= kMaxHuntHits) {
        sHunt.active = false;
        snprintf(sHunt.status, sizeof(sHunt.status), "Hunt complete: %zu clips across %d passes.%s",
                 sHunt.hits.size(), sHunt.passIdx,
                 sHunt.hits.size() >= kMaxHuntHits ? " (hit cap reached)" : "");
        // Seam-map battery: write the verdict back onto the seam row.
        if (sHunt.mode == 2 && sHunt.targetSeam >= 0 && sHunt.targetSeam < (int)sSeams.size()) {
            SceneSeam& seam = sSeams[sHunt.targetSeam];
            seam.lastTestGreens = (int)sHunt.hits.size();
            seam.lastTestBestSpeed = 0.0f;
            for (const HuntHit& h : sHunt.hits) {
                f32 sp = fabsf(h.speed);
                if (seam.lastTestBestSpeed == 0.0f || sp < seam.lastTestBestSpeed) {
                    seam.lastTestBestSpeed = sp;
                }
            }
        }
        return;
    }
    Hunt_StartPass();
}

static void Hunt_BuildSpeedPasses(const f32* distances, int distanceCount, f32 framesSlackDist) {
    sHunt.passes.clear();
    for (int n = 0; n < distanceCount; n++) {
        f32 d = distances[n];
        // Frames sized for the slowest speed in the window (|4| -> 6 u/f) plus grind slack.
        int frames = std::clamp((int)ceilf((d + framesSlackDist) / 6.0f) + 8, 12, 60);
        sHunt.passes.push_back({ d, -27.0f, -4.0f, 2.0f, frames }); // backward-travel techs
        sHunt.passes.push_back({ d, 4.0f, 27.0f, 2.0f, frames });   // forward-travel techs
    }
}

// Launches the orchestrated wall hunt from the current mark + seam. Pure velocity x angle x seam
// x distance: no tech assumptions (the ghost can't honor tech state machines anyway) -- both
// speed signs are swept per distance, facing derived from the sign, the seam's span is the
// offset axis, and the incidence fan is centered on the wall's inward normal. Every start is
// GROUNDED at the base pose's height (Link's current ground height) regardless of where the
// seam sample sits vertically.
static void Hunt_Start() {
    if (!sMark.valid || !sSeam.valid) {
        snprintf(sHunt.status, sizeof(sHunt.status), "Mark a wall + seam first.");
        return;
    }
    if (gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);

    SweepConfig c = sCfg;
    c.aimMode = 1;
    c.aimFromNormal = true;
    c.startAtBaseY = true;   // grounded approaches at Link's current height
    c.yawRangeHalf = 0x1800; // +-33.75 degrees of incidence around straight-in
    c.yawStep = 0x80;

    // Clip the hunted seam to the height band a grounded Link can actually interact with
    // (feet-20 .. head+checkHeight-ish). Aim points up a tall corner edge just spray trials at
    // the top of the triangle where no grounded contact can happen; this focuses every trial on
    // the reachable stretch (visible in the overlay: the seam shortens to the hunted band).
    {
        f32 yLow = player->actor.world.pos.y - 20.0f;
        f32 yHigh = player->actor.world.pos.y + 70.0f;
        Vec3f a = sSeam.a, b = sSeam.b;
        if (fabsf(b.y - a.y) > 0.5f) {
            f32 t0 = (yLow - a.y) / (b.y - a.y);
            f32 t1 = (yHigh - a.y) / (b.y - a.y);
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            t0 = std::clamp(t0, 0.0f, 1.0f);
            t1 = std::clamp(t1, 0.0f, 1.0f);
            if (t1 - t0 < 0.01f) {
                // Seam entirely outside the band: aim at the end nearest the band.
                bool below = (a.y < yLow && b.y < yLow);
                f32 t = below ? ((a.y > b.y) ? 0.0f : 1.0f) : ((a.y < b.y) ? 0.0f : 1.0f);
                sSeam.a = sSeam.b = VecAdd(a, VecScale(VecSub(b, a), t));
            } else {
                sSeam.a = VecAdd(a, VecScale(VecSub(b, a), t0));
                sSeam.b = VecAdd(a, VecScale(VecSub(b, a), t1));
            }
        }
    }

    f32 seamLen = DistXYZ(sSeam.a, sSeam.b);
    Vec3f seamDir = VecNorm(VecSub(sSeam.b, sSeam.a));
    if (seamLen < 1.0f || fabsf(seamDir.y) > 0.7f) {
        // Point seams and near-vertical corner seams: grounded starts make height sampling
        // meaningless (travel yaw ignores Y), so collapse the offset axis and let the incidence
        // fan carry the variation through the corner.
        c.offMin = -4.0f;
        c.offMax = 4.0f;
        c.offStep = 4.0f;
    } else {
        f32 half = seamLen * 0.5f + 4.0f;
        c.offMin = -half;
        c.offMax = half;
        c.offStep = std::clamp(seamLen / 24.0f, 0.5f, 4.0f);
    }
    c.yMode = 1; // grounded (snap to floor); run a manual gravity sweep for falling-branch spots
    sHunt.cfgTemplate = c;

    const f32 distances[] = { 15.0f, 30.0f, 50.0f, 75.0f, 110.0f, 150.0f };
    Hunt_BuildSpeedPasses(distances, 6, 0.0f);
    sHunt.hits.clear();
    sHunt.passIdx = 0;
    sHunt.mode = 0;
    sHunt.active = true;

    // Base pose = Link's actual stance: supplies the grounded start height (and the approach
    // side fallback); the incidence fan itself is normal-centered, not stance-centered.
    sBasePos = player->actor.world.pos;
    sBaseYaw = (uint16_t)(Math_Atan2S(sMark.n.z, sMark.n.x) + 0x8000);
    sBasePoseValid = true;

    Hunt_StartPass();
}

// Goal-point hunt: instead of hunting a wall, hunt the TARGET -- from Link's current stance, fan
// travel directions around the direct bearing to the goal point, sweep both speed signs, nudge
// the start laterally, and try a few small back-offs (frame-phase variation). All grounded at
// Link's height; success is the trial's path passing within the goal radius (plus whatever other
// predicates are enabled).
static void Hunt_StartPoint() {
    if (!sGoal.valid) {
        snprintf(sHunt.status, sizeof(sHunt.status), "Set a goal point first.");
        return;
    }
    if (gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);
    Vec3f linkPos = player->actor.world.pos;

    SweepConfig c = sCfg;
    c.aimMode = 0; // yaw grid around the base pose (= Link), exactly what "from where Link is" means
    c.aimFromNormal = false;
    c.yawCenter = (uint16_t)Math_Vec3f_Yaw(&linkPos, &sGoal.pos);
    c.yawRangeHalf = 0x2000; // +-45 degrees around the direct bearing
    c.yawStep = 0x80;
    c.offMin = -24.0f; // lateral nudges around the stance
    c.offMax = 24.0f;
    c.offStep = 4.0f;
    c.yMode = 1; // grounded
    sHunt.cfgTemplate = c;

    f32 goalDist = DistXYZ(linkPos, sGoal.pos);
    const f32 backOffs[] = { 0.0f, 12.0f, 24.0f };
    Hunt_BuildSpeedPasses(backOffs, 3, goalDist);
    sHunt.hits.clear();
    sHunt.passIdx = 0;
    sHunt.mode = 1;
    sHunt.active = true;

    sBasePos = linkPos;
    sBaseYaw = c.yawCenter;
    sBasePoseValid = true;
    // Pure goal-seeking: success = a path from Link reaches the point, nothing else. Scope the
    // predicate to the goal only so a stale marked wall / transition can't pollute the greens --
    // "did any trajectory get to the point behind the seam?" is the whole question.
    sPred.useGoal = true;
    sPred.usePlane = false;
    sPred.useTransition = false;
    sPred.useRoomChange = false;

    Hunt_StartPass();
}

// Seam-map battery: the targeted test for one scanned seam. Unlike the blind wall hunt, this
// knows the seam's geometry: trials aim along the seam span (clipped to the verified-hole band
// when holes exist), the angle fan is TIGHT (+-13.5 deg) around the through-the-gap direction,
// starts are grounded at the seam's own local floor, and the speed ladder is positive-only --
// ghost trials are facing-agnostic (displacement = dir(travel) * |speed| for either sign), so
// |speed| is the result and tech sign-mapping happens at live-verify time.
static void Seam_Test(int seamIdx) {
    if (seamIdx < 0 || seamIdx >= (int)sSeams.size() || gPlayState == nullptr) {
        return;
    }
    SceneSeam& seam = sSeams[seamIdx];

    // Target plumbing: the seam becomes the marked seam; its representative poly becomes the
    // plane predicate; the seam span clips to the verified-hole band when verification found one.
    sSeam.valid = true;
    sSeam.a = seam.a;
    sSeam.b = seam.b;
    if (!seam.holes.empty()) {
        Vec3f lo = seam.holes[0], hi = seam.holes[0];
        for (const Vec3f& h : seam.holes) {
            if (DistXYZ(h, seam.a) < DistXYZ(lo, seam.a)) {
                lo = h;
            }
            if (DistXYZ(h, seam.a) > DistXYZ(hi, seam.a)) {
                hi = h;
            }
        }
        sSeam.a = lo;
        sSeam.b = hi;
    }
    MarkFromPoly(seam.pa);
    sPred.usePlane = true;
    sPred.nearSeam = true;

    Vec3f mid = VecScale(VecAdd(sSeam.a, sSeam.b), 0.5f);
    Vec3f through = { Math_SinS(seam.throughYaw), 0.0f, Math_CosS(seam.throughYaw) };

    // Grounded at the seam's LOCAL floor (not wherever Link is standing): raycast down on the
    // approach side of the gap.
    Vec3f basePoint = VecSub(mid, VecScale(through, 40.0f));
    Vec3f probe = basePoint;
    probe.y = mid.y + 60.0f;
    CollisionPoly* fpoly = nullptr;
    s32 fbgId;
    f32 floorY = BgCheck_EntityRaycastFloor3(&gPlayState->colCtx, &fpoly, &fbgId, &probe);
    basePoint.y = (floorY > BGCHECK_Y_MIN) ? floorY : mid.y;

    SweepConfig c = sCfg;
    c.aimMode = 1;
    c.aimFromNormal = true;
    c.aimNormalExplicit = true;
    c.aimNormalYaw = (uint16_t)seam.throughYaw;
    c.startAtBaseY = true;
    c.yawRangeHalf = 0x600; // tight fan: we KNOW the through direction
    c.yawStep = 0x40;
    f32 span = DistXYZ(sSeam.a, sSeam.b);
    Vec3f seamDir = VecNorm(VecSub(sSeam.b, sSeam.a));
    if (span < 1.0f || fabsf(seamDir.y) > 0.7f) {
        c.offMin = -6.0f;
        c.offMax = 6.0f;
        c.offStep = 1.5f; // vertical/point seam: tight lateral sampling through the corridor
    } else {
        f32 half = span * 0.5f + 2.0f;
        c.offMin = -half;
        c.offMax = half;
        c.offStep = std::clamp(span / 20.0f, 0.5f, 3.0f);
    }
    c.yMode = 1;
    sHunt.cfgTemplate = c;

    sHunt.passes.clear();
    for (f32 d : { 18.0f, 36.0f, 60.0f }) {
        int frames = std::clamp((int)ceilf(d / 6.0f) + 8, 12, 30);
        sHunt.passes.push_back({ d, 4.0f, 27.0f, 1.5f, frames }); // |speed| ladder; sign-agnostic in the ghost
    }
    sHunt.hits.clear();
    sHunt.passIdx = 0;
    sHunt.mode = 2;
    sHunt.targetSeam = seamIdx;
    sHunt.active = true;

    sBasePos = basePoint;
    sBaseYaw = (uint16_t)seam.throughYaw;
    sBasePoseValid = true;

    Hunt_StartPass();
}

// ============================================================================================
// Auto-Hunt Scene: full automation of discovery. Scan enumerates every candidate seam; the
// per-seam battery (Seam_Test) confirms clips. This driver chains them -- it runs the battery on
// every eligible seam in turn, unattended, and leaves a ranked verdict per seam (lastTestGreens).
// You don't pick spots; the tool tests them all and hands you the shortlist. The same battery
// that confirms known clips, applied scene-wide.
// ============================================================================================

struct AutoHuntState {
    bool active = false;
    int cursor = 0;        // index into the eligible-seam worklist
    std::vector<int> work; // seam indices to test, score-ordered
    int tested = 0;
    int clipped = 0;
    bool prioritizeOccupiable = true; // test sphere-occupiable seams FIRST (never skip any) -- per
                                      // consensus, skip-authority is verdict-authority and can
                                      // silently drop single-frame clips a point-sample misjudges
    bool limitToDistance = true;      // restrict the worklist to seams near Link (a spatial SCOPE
                                      // the user chooses, not a silent clip-class skip)
    f32 maxDist = 700.0f;             // radius (units) from Link's position at start
    int maxSeams = 120;               // budget cap on the queue, applied AFTER prioritization, so it
                                      // drops the LOWEST-priority seams, not a specific clip class
    char status[200] = "";
};

static AutoHuntState sAuto;

// One-button "test the area around me": rescan seams, then auto-hunt within the radius -- all
// chained so the user just presses once and watches the clippable seams light up green.
// 0 = idle, 1 = scan requested (waiting for it to run), 2 = scan done (start the hunt next frame).
static int sQuickTestPhase = 0;

static void AutoHunt_Start() {
    if (gPlayState == nullptr || sSeams.empty()) {
        snprintf(sAuto.status, sizeof(sAuto.status), "Scan seams first.");
        return;
    }
    if (sSeamProbeCursor < sSeams.size()) {
        snprintf(sAuto.status, sizeof(sAuto.status), "Verification still running -- wait, then start.");
        return;
    }
    Vec3f linkPos = GET_PLAYER(gPlayState)->actor.world.pos; // fixed scope center (Link doesn't move
                                                             // during the ghost batteries)
    sAuto.work.clear();
    int inRange = 0;
    for (int i = 0; i < (int)sSeams.size(); i++) {
        sSeams[i].lastTestGreens = -1; // reset ALL prior verdicts so the table never shows stale
                                       // results from a past run
        if (sAuto.limitToDistance) {
            Vec3f mid = VecScale(VecAdd(sSeams[i].a, sSeams[i].b), 0.5f);
            if (DistXYZ(mid, linkPos) > sAuto.maxDist) {
                continue; // outside the chosen search radius -- a transparent spatial scope
            }
        }
        sAuto.work.push_back(i); // every seam IN SCOPE is tested -- nothing skipped within range
        inRange++;
    }
    // Prioritize (don't filter): order occupiable seams first so the budget cap and the user's
    // attention land on the most promising, but the rest still get tested if budget allows.
    // sSeams is already score-sorted, so stable_sort preserves that within each group.
    if (sAuto.prioritizeOccupiable) {
        std::stable_sort(sAuto.work.begin(), sAuto.work.end(), [](int a, int b) {
            return !sSeams[a].pockets.empty() && sSeams[b].pockets.empty();
        });
    }
    // Budget cap, applied AFTER prioritization (drops lowest-priority seams, never a clip class).
    if ((int)sAuto.work.size() > sAuto.maxSeams) {
        sAuto.work.resize(sAuto.maxSeams);
    }
    if (sAuto.work.empty()) {
        snprintf(sAuto.status, sizeof(sAuto.status),
                 sAuto.limitToDistance ? "No seams within %.0f u of Link (widen the radius or move closer)."
                                       : "No seams to test (scan first).",
                 sAuto.maxDist);
        return;
    }
    sAuto.cursor = 0;
    sAuto.tested = 0;
    sAuto.clipped = 0;
    sAuto.active = true;
    Seam_Test(sAuto.work[0]);
    if (sAuto.limitToDistance) {
        snprintf(sAuto.status, sizeof(sAuto.status), "Auto-hunting %zu seams within %.0f u of Link...",
                 sAuto.work.size(), sAuto.maxDist);
    } else {
        snprintf(sAuto.status, sizeof(sAuto.status), "Auto-hunting %zu seams (whole scene)...", sAuto.work.size());
    }
}

static void AutoHunt_Service() {
    if (!sAuto.active || gPlayState == nullptr) {
        return;
    }
    // Wait for the current seam's battery to finish (Hunt writes the verdict on completion).
    if (sHunt.active || sGhost.running) {
        return;
    }
    // Tally the seam we just finished.
    if (sAuto.cursor < (int)sAuto.work.size()) {
        int idx = sAuto.work[sAuto.cursor];
        if (idx >= 0 && idx < (int)sSeams.size()) {
            sAuto.tested++;
            if (sSeams[idx].lastTestGreens > 0) {
                sAuto.clipped++;
            }
        }
        sAuto.cursor++;
    }
    if (sAuto.cursor >= (int)sAuto.work.size()) {
        sAuto.active = false;
        snprintf(sAuto.status, sizeof(sAuto.status), "Auto-hunt done: %d clippable of %d tested.", sAuto.clipped,
                 sAuto.tested);
        return;
    }
    snprintf(sAuto.status, sizeof(sAuto.status), "Auto-hunt %d/%zu (%d clippable so far)...", sAuto.tested,
             sAuto.work.size(), sAuto.clipped);
    Seam_Test(sAuto.work[sAuto.cursor]);
}

// ============================================================================================
// Calibration harness (THE GATE): a per-scene set of KNOWN clip / non-clip spots with expected
// verdicts. "Run" reproduces the tool's verdict at each spot -- find the nearest scanned seam,
// run the per-seam battery -- and scores it against ground truth. This is the one thing that
// converts the tool's greens from "internally consistent" to "validated against reality": if it
// passes known clips and rejects known non-clips, you can trust the heatmaps; if not, you've
// found exactly which assumption is wrong. Persisted to cliplab/calibration.txt.
// ============================================================================================

static std::string ExportDir(); // defined below in the export section

// Scene id / collision header tracked by the scene-generation guard below; defined up here so the
// calibration harness (which keys entries by scene) can reference it.
static s16 sLastSceneNum = -1;
static void* sLastColHeader = nullptr;

struct CalibEntry {
    s16 scene;
    Vec3f pos;
    uint8_t expectClip;    // 1 = known clip here, 0 = known NON-clip
    char name[48];
    int resultGreens = -1; // tool verdict at this spot: -1 untested, 0 no-clip, >0 clips
    int matchedSeam = -2;  // -2 unresolved, -1 no seam nearby, else seam index
};

static std::vector<CalibEntry> sCalib;
static f32 sCalibMatchDist = 90.0f; // a scanned seam within this of the point counts as "the" seam
static char sCalibStatus[200] = "No calibration runs yet.";
static char sCalibNameBuf[48] = "";

struct CalibRunner {
    bool active = false;
    int cursor = 0;
    std::vector<int> work; // sCalib indices (this scene, with a matched seam) to battery in turn
    char status[160] = "";
};
static CalibRunner sCalibRun;

static int Calib_NearestSeam(const Vec3f& pos) {
    int best = -1;
    f32 bd = 1.0e30f;
    for (int i = 0; i < (int)sSeams.size(); i++) {
        f32 d = DistXYZ(VecScale(VecAdd(sSeams[i].a, sSeams[i].b), 0.5f), pos);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return (best >= 0 && bd <= sCalibMatchDist) ? best : -1;
}

static void Calib_Score() {
    int pass = 0, total = 0, missScan = 0, falsePos = 0, falseNeg = 0;
    for (const CalibEntry& e : sCalib) {
        if (e.scene != sLastSceneNum) {
            continue;
        }
        total++;
        bool toolClip = e.resultGreens > 0;
        if (toolClip == (e.expectClip != 0)) {
            pass++;
        } else if (e.expectClip && e.matchedSeam == -1) {
            missScan++; // known clip but the scanner found no seam there at all
        } else if (e.expectClip && !toolClip) {
            falseNeg++; // seam found but battery said no-clip
        } else {
            falsePos++; // known non-clip but tool said clip
        }
    }
    snprintf(sCalibStatus, sizeof(sCalibStatus),
             "Calibration: %d/%d match  (scanner-miss %d, false-neg %d, false-pos %d)", pass, total, missScan,
             falseNeg, falsePos);
}

static void Calib_Start() {
    if (gPlayState == nullptr) {
        snprintf(sCalibStatus, sizeof(sCalibStatus), "No scene loaded.");
        return;
    }
    if (sSeams.empty()) {
        snprintf(sCalibStatus, sizeof(sCalibStatus), "Scan seams first (Seam Map tab).");
        return;
    }
    if (sSeamProbeCursor < sSeams.size()) {
        snprintf(sCalibStatus, sizeof(sCalibStatus), "Seam verification still running -- wait, then run.");
        return;
    }
    sCalibRun.work.clear();
    int sceneEntries = 0;
    for (int i = 0; i < (int)sCalib.size(); i++) {
        if (sCalib[i].scene != sLastSceneNum) {
            continue;
        }
        sceneEntries++;
        sCalib[i].matchedSeam = Calib_NearestSeam(sCalib[i].pos);
        if (sCalib[i].matchedSeam >= 0) {
            sCalib[i].resultGreens = -1; // pending battery
            sCalibRun.work.push_back(i);
        } else {
            sCalib[i].resultGreens = 0; // no seam geometry near the spot => tool verdict "no clip"
        }
    }
    if (sceneEntries == 0) {
        snprintf(sCalibStatus, sizeof(sCalibStatus), "No calibration entries for this scene. Capture some first.");
        return;
    }
    if (sCalibRun.work.empty()) {
        Calib_Score(); // all entries resolved as no-seam already
        return;
    }
    sCalibRun.cursor = 0;
    sCalibRun.active = true;
    Seam_Test(sCalibRun.work[0]);
    snprintf(sCalibRun.status, sizeof(sCalibRun.status), "Calibrating %zu spots...", sCalibRun.work.size());
}

static void Calib_Service() {
    if (!sCalibRun.active || gPlayState == nullptr) {
        return;
    }
    if (sHunt.active || sGhost.running) {
        return; // current spot's battery still running
    }
    if (sCalibRun.cursor < (int)sCalibRun.work.size()) {
        int e = sCalibRun.work[sCalibRun.cursor];
        int seam = sCalib[e].matchedSeam;
        sCalib[e].resultGreens = (seam >= 0 && seam < (int)sSeams.size())
                                     ? std::max(0, sSeams[seam].lastTestGreens)
                                     : 0;
        sCalibRun.cursor++;
    }
    if (sCalibRun.cursor >= (int)sCalibRun.work.size()) {
        sCalibRun.active = false;
        Calib_Score();
        return;
    }
    snprintf(sCalibRun.status, sizeof(sCalibRun.status), "Calibrating %d/%zu...", sCalibRun.cursor,
             sCalibRun.work.size());
    Seam_Test(sCalibRun.work[sCalibRun.cursor]);
}

static void Calib_AddHere(bool expectClip) {
    if (gPlayState == nullptr) {
        return;
    }
    CalibEntry e{};
    e.scene = sLastSceneNum;
    e.pos = GET_PLAYER(gPlayState)->actor.world.pos;
    e.expectClip = expectClip ? 1 : 0;
    snprintf(e.name, sizeof(e.name), "%s", sCalibNameBuf[0] ? sCalibNameBuf : (expectClip ? "clip" : "noclip"));
    sCalib.push_back(e);
}

static void Calib_Save() {
    std::string path = ExportDir() + "/calibration.txt";
    std::ofstream f(path);
    for (const CalibEntry& e : sCalib) {
        char row[160];
        snprintf(row, sizeof(row), "%d %.1f %.1f %.1f %d %s\n", e.scene, e.pos.x, e.pos.y, e.pos.z, e.expectClip,
                 e.name);
        f << row;
    }
    snprintf(sCalibStatus, sizeof(sCalibStatus), "Saved %zu entries to %s", sCalib.size(), path.c_str());
}

static void Calib_Load() {
    std::string path = ExportDir() + "/calibration.txt";
    std::ifstream f(path);
    if (!f.good()) {
        return;
    }
    sCalib.clear();
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) {
            continue;
        }
        CalibEntry e{};
        int scene, expect;
        char name[48] = "";
        // name is the trailing token(s); read fixed fields then the rest
        if (sscanf(line.c_str(), "%d %f %f %f %d %47[^\n]", &scene, &e.pos.x, &e.pos.y, &e.pos.z, &expect, name) >= 5) {
            e.scene = (s16)scene;
            e.expectClip = (uint8_t)(expect ? 1 : 0);
            snprintf(e.name, sizeof(e.name), "%s", name);
            sCalib.push_back(e);
        }
    }
}

// ============================================================================================
// Telemetry (z_bgcheck.c wall-resolution tap)
// ============================================================================================

struct WallCheckSample {
    uint32_t frame;
    Vec3f prev, next, resolved;
    Vec3f polyV[3];
    Vec3f polyN;
    f32 polyDist;
    f32 radius, checkHeight;
    f32 speed;       // linearVelocity at capture
    s16 yaw, wallYaw;
    s32 bgId;
    uint8_t hit;
    f32 margin;      // signed distance of resolved pos to the hit poly plane (< 0 => center crossed)
    f32 markDist;    // signed distance to the marked plane (if any)
};

static constexpr size_t kTelemetryRing = 600;
static std::deque<WallCheckSample> sTelemetry;
static int sSelTelemetry = -1;
static bool sTelemetryBreakEnabled = false;
static f32 sTelemetryBreakMargin = 8.0f;
static bool sTelemetryDrawLive = true;

// ============================================================================================
// Scene generation guard: scene-tied data must not survive a scene change.
// (sLastSceneNum / sLastColHeader are defined above, near the calibration harness that uses them.)
// ============================================================================================

static void InvalidateSceneData() {
    sGhost.running = false;
    sGhostResults = SweepResults{};
    sGhostSuccessTrajs.clear();
    sLiveResults = SweepResults{};
    sHunt.active = false;
    sHunt.hits.clear();
    sSeams.clear();
    sSelSceneSeam = -1;
    sSeamProbeCursor = 0;
    sAuto.active = false;
    sAuto.work.clear();
    if (sLive.state != LiveState::Idle) {
        Live_Abort("scene changed");
    }
    sMark.valid = false;
    sGoal.valid = false;
    sSeam.valid = false;
    sBasePoseValid = false;
    sTelemetry.clear();
    sSelTelemetry = -1;
    sSelYaw = sSelSpeed = -1;
}

static void CheckSceneGeneration() {
    if (gPlayState == nullptr) {
        return;
    }
    if (gPlayState->sceneNum != sLastSceneNum || (void*)gPlayState->colCtx.colHeader != sLastColHeader) {
        if (sLastSceneNum != -1) {
            InvalidateSceneData();
        }
        sLastSceneNum = gPlayState->sceneNum;
        sLastColHeader = (void*)gPlayState->colCtx.colHeader;
        if (sSeamCfg.autoScan) {
            sSeamScanRequested = true;
        }
    }
}

// ============================================================================================
// CSV export
// ============================================================================================

static std::string ExportDir() {
    auto dir = std::filesystem::path(Ship::Context::GetPathRelativeToAppDirectory("cliplab"));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.string();
}

static std::string TimeStamp() {
    char buf[32];
    time_t now = time(nullptr);
    strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", localtime(&now));
    return buf;
}

static char sExportStatus[512] = "";

static void ExportSweepCSV(const SweepResults& res, const SweepConfig& cfg, const Vec3f& base, const char* tag) {
    if (!res.Valid()) {
        snprintf(sExportStatus, sizeof(sExportStatus), "Nothing to export.");
        return;
    }
    std::string path = ExportDir() + "/" + tag + "_scene" + std::to_string(sLastSceneNum) + "_" + TimeStamp() + ".csv";
    std::ofstream f(path);
    f << "travel_yaw_hex,facing_yaw_hex,travel_deg,speed,offset,outcome,frames,start_x,start_y,start_z,end_x,end_y,"
         "end_z\n";
    for (int j = 0; j < res.speedCount; j++) {
        for (int i = 0; i < res.yawCount; i++) {
            for (int k = 0; k < res.offCount; k++) {
                size_t idx = res.Index(i, j, k);
                Vec3f start;
                s16 facing, travel;
                cfg.TrialPose(base, i, j, k, start, facing, travel); // identical resolution to the run
                char row[320];
                snprintf(row, sizeof(row), "0x%04X,0x%04X,%.2f,%.2f,%.2f,%d,%u,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
                         (uint16_t)travel, (uint16_t)facing, (f32)travel * 360.0f / 65536.0f, cfg.SpeedAt(j),
                         cfg.OffAt(k), res.outcome[idx], res.framesUsed[idx], start.x, start.y, start.z,
                         res.endPos[idx].x, res.endPos[idx].y, res.endPos[idx].z);
                f << row;
            }
        }
    }
    snprintf(sExportStatus, sizeof(sExportStatus), "Wrote %s", path.c_str());
}

static void ExportTelemetryCSV() {
    if (sTelemetry.empty()) {
        snprintf(sExportStatus, sizeof(sExportStatus), "Nothing to export.");
        return;
    }
    std::string path = ExportDir() + "/telemetry_scene" + std::to_string(sLastSceneNum) + "_" + TimeStamp() + ".csv";
    std::ofstream f(path);
    f << "frame,speed,yaw,wallYaw,hit,margin,markDist,prev_x,prev_y,prev_z,next_x,next_y,next_z,res_x,res_y,res_z\n";
    for (const WallCheckSample& s : sTelemetry) {
        char row[384];
        snprintf(row, sizeof(row), "%u,%.2f,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n",
                 s.frame, s.speed, s.yaw, s.wallYaw, s.hit, s.margin, s.markDist, s.prev.x, s.prev.y, s.prev.z,
                 s.next.x, s.next.y, s.next.z, s.resolved.x, s.resolved.y, s.resolved.z);
        f << row;
    }
    snprintf(sExportStatus, sizeof(sExportStatus), "Wrote %s", path.c_str());
}

// ============================================================================================
// In-world overlay (colViewer-style display list injection on OnPlayDrawEnd)
// ============================================================================================

// Vertex/combiner helper macros that aren't in gbi.h (same definitions as colViewer.cpp).
#define G_CC_PRIMITIVE_ENVA 0, 0, 0, PRIMITIVE, 0, 0, 0, ENVIRONMENT
#define qs105(n) ((int16_t)((n)*0x0020))
#define gdSPDefVtxN(x, y, z, s, t, nx, ny, nz, ca)                                            \
    {                                                                                         \
        .n = {.ob = { x, y, z }, .tc = { qs105(s), qs105(t) }, .n = { nx, ny, nz }, .a = ca } \
    }

static std::vector<Gfx> sOpaDl;
static std::vector<Gfx> sXluDl;
static std::vector<Vtx> sVtxDl;

struct OverlayConfig {
    bool drawSeamMap = true;
    bool drawTrajs = true;
    int trajMode = 1; // 0 none, 1 successes, 2 successes + selected
    int maxTrajs = 64;
    bool drawMark = true;
    bool drawGoal = true;
    bool drawBase = true;
    bool drawTelemetry = true;
    bool drawSubdiv = false;
    f32 drawDist = 1500.0f;
    int alpha = 160;
};

static OverlayConfig sOv;

static short ClampS16f(f32 v) {
    return (short)std::clamp(v, -32000.0f, 32000.0f);
}

static void PushVtx(const Vec3f& p) {
    sVtxDl.push_back(gdSPDefVtxN(ClampS16f(p.x), ClampS16f(p.y), ClampS16f(p.z), 0, 0, 0, 127, 0, 0xFF));
}

static void PushTri(std::vector<Gfx>& dl, const Vec3f& a, const Vec3f& b, const Vec3f& c) {
    PushVtx(a);
    PushVtx(b);
    PushVtx(c);
    dl.push_back(gsSPVertex((uintptr_t)&sVtxDl.at(sVtxDl.size() - 3), 3, 0));
    dl.push_back(gsSP1Triangle(0, 1, 2, 0));
}

static void PushQuad(std::vector<Gfx>& dl, const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d) {
    PushVtx(a);
    PushVtx(b);
    PushVtx(c);
    PushVtx(d);
    dl.push_back(gsSPVertex((uintptr_t)&sVtxDl.at(sVtxDl.size() - 4), 4, 0));
    dl.push_back(gsSP2Triangles(0, 1, 2, 0, 0, 2, 3, 0));
}

// A 3D line drawn as two perpendicular thin quads (culling is off, so visible from any angle).
static void PushLine(std::vector<Gfx>& dl, const Vec3f& a, const Vec3f& b, f32 halfWidth) {
    Vec3f u = VecNorm(VecSub(b, a));
    Vec3f up = (fabsf(u.y) < 0.9f) ? Vec3f{ 0, 1, 0 } : Vec3f{ 1, 0, 0 };
    Vec3f w1 = VecScale(VecNorm(VecCross(u, up)), halfWidth);
    Vec3f w2 = VecScale(VecNorm(VecCross(u, w1)), halfWidth);
    PushQuad(dl, VecSub(a, w1), VecAdd(a, w1), VecAdd(b, w1), VecSub(b, w1));
    PushQuad(dl, VecSub(a, w2), VecAdd(a, w2), VecAdd(b, w2), VecSub(b, w2));
}

static void PushOcta(std::vector<Gfx>& dl, const Vec3f& p, f32 r) {
    Vec3f v0 = { p.x, p.y + r, p.z };
    Vec3f v1 = { p.x + r, p.y, p.z };
    Vec3f v2 = { p.x, p.y, p.z + r };
    Vec3f v3 = { p.x - r, p.y, p.z };
    Vec3f v4 = { p.x, p.y, p.z - r };
    Vec3f v5 = { p.x, p.y - r, p.z };
    PushVtx(v0);
    PushVtx(v1);
    PushVtx(v2);
    PushVtx(v3);
    PushVtx(v4);
    PushVtx(v5);
    dl.push_back(gsSPVertex((uintptr_t)&sVtxDl.at(sVtxDl.size() - 6), 6, 0));
    dl.push_back(gsSP2Triangles(0, 1, 2, 0, 0, 2, 3, 0));
    dl.push_back(gsSP2Triangles(0, 3, 4, 0, 0, 4, 1, 0));
    dl.push_back(gsSP2Triangles(5, 2, 1, 0, 5, 3, 2, 0));
    dl.push_back(gsSP2Triangles(5, 4, 3, 0, 5, 1, 4, 0));
}

static void SetPrim(std::vector<Gfx>& dl, uint8_t r, uint8_t g, uint8_t b) {
    dl.push_back(gsDPSetPrimColor(0, 0, r, g, b, 255));
}

static void InitOverlayGfx(std::vector<Gfx>& gfx, bool xlu, int alpha) {
    uint32_t rm, blc1, blc2;
    if (xlu) {
        rm = Z_CMP | IM_RD | CVG_DST_FULL | FORCE_BL;
        blc1 = GBL_c1(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA);
        blc2 = GBL_c2(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA);
    } else {
        rm = Z_CMP | Z_UPD | CVG_DST_CLAMP | FORCE_BL;
        blc1 = GBL_c1(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1);
        blc2 = GBL_c2(G_BL_CLR_IN, G_BL_0, G_BL_CLR_IN, G_BL_1);
    }
    rm |= ZMODE_XLU;
    gfx.push_back(gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF));
    gfx.push_back(gsDPSetCycleType(G_CYC_1CYCLE));
    gfx.push_back(gsDPSetRenderMode(rm | blc1, rm | blc2));
    gfx.push_back(gsDPSetCombineMode(G_CC_PRIMITIVE_ENVA, G_CC_PRIMITIVE_ENVA));
    gfx.push_back(gsSPLoadGeometryMode(G_ZBUFFER)); // no culling: thin ribbons stay visible
    gfx.push_back(gsDPSetEnvColor(0xFF, 0xFF, 0xFF, (uint8_t)(xlu ? alpha : 0xFF)));
}

template <typename T> static size_t ResetVec(T& vec) {
    size_t oldSize = vec.size();
    vec.clear();
    vec.reserve(oldSize + oldSize / 4 + 64);
    return vec.capacity();
}

static void BuildOverlay() {
    Player* player = GET_PLAYER(gPlayState);
    Vec3f eye = (player != nullptr) ? player->actor.world.pos : Vec3f{ 0, 0, 0 };
    auto inRange = [&](const Vec3f& p) { return DistXYZ(p, eye) <= sOv.drawDist; };

    std::vector<Gfx>& dl = sXluDl;
    InitOverlayGfx(dl, true, sOv.alpha);
    dl.push_back(gsSPMatrix(&gMtxClear, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH));

    // Marked wall (cyan tri + outline)
    if (sOv.drawMark && sMark.valid) {
        SetPrim(dl, 0, 220, 220);
        PushTri(dl, sMark.v[0], sMark.v[1], sMark.v[2]);
        PushLine(dl, sMark.v[0], sMark.v[1], 1.0f);
        PushLine(dl, sMark.v[1], sMark.v[2], 1.0f);
        PushLine(dl, sMark.v[2], sMark.v[0], 1.0f);
        PushLine(dl, sMark.center, VecAdd(sMark.center, VecScale(sMark.n, 20.0f)), 0.8f);
    }

    // Goal point (green marker + radius ring)
    if (sOv.drawGoal && sGoal.valid) {
        SetPrim(dl, 40, 230, 60);
        PushOcta(dl, sGoal.pos, 4.0f);
        Vec3f prevRing = { sGoal.pos.x + sGoal.radius, sGoal.pos.y, sGoal.pos.z };
        for (int s = 1; s <= 16; s++) {
            f32 a = (f32)s / 16.0f * 2.0f * 3.14159265f;
            Vec3f next = { sGoal.pos.x + cosf(a) * sGoal.radius, sGoal.pos.y, sGoal.pos.z + sinf(a) * sGoal.radius };
            PushLine(dl, prevRing, next, 0.6f);
            prevRing = next;
        }
    }

    // Seam Map: every scanned structural seam, auto-highlighted. Engine-confirmed threadable
    // seams draw bright (gap = orange-red, edge-corner = yellow, joint = purple, OVERLAP plane-
    // intersection corner = BLUE, cross-axis = magenta, flood-proven = green) with cyan pocket
    // markers; sealed seams draw dim unless "confirmed only" is off. Selection draws white.
    if (sOv.drawSeamMap) {
        for (int n = 0; n < (int)sSeams.size(); n++) {
            const SceneSeam& s = sSeams[n];
            // "confirmed" = Link's sphere actually fits somewhere on the seam (#1 pockets), the
            // strong signal; ray-only holes are a weak tier shown dimmer.
            bool occupiable = !s.pockets.empty();
            bool rayOnly = !occupiable && !s.holes.empty();
            bool sel = (n == sSelSceneSeam);
            if (sSeamCfg.confirmedOnly && !occupiable && !sel) {
                continue;
            }
            Vec3f mid = VecScale(VecAdd(s.a, s.b), 0.5f);
            if (!inRange(mid) && !inRange(s.a) && !inRange(s.b)) {
                continue;
            }
            if (sel) {
                SetPrim(dl, 255, 255, 255);
            } else if (s.lastTestGreens > 0) {
                SetPrim(dl, 120, 255, 160); // AUTO-HUNT CONFIRMED CLIPPABLE: brightest green
            } else if (!occupiable) {
                SetPrim(dl, rayOnly ? 130 : 80, rayOnly ? 110 : 80, 80);
            } else if (s.cls == SEAM_PLANEX) {
                SetPrim(dl, 50, 150, 255); // overlap (plane-intersection) corner: BLUE -- distinct
                                           // method (thread the plane crossing, not an edge gap)
            } else if (s.crossAxis) {
                SetPrim(dl, 255, 40, 255); // cross-axis edge corner clip: magenta (prime)
            } else if (s.cls == SEAM_GAP) {
                SetPrim(dl, 255, 90, 30);
            } else if (s.cls == SEAM_CORNER) {
                SetPrim(dl, 255, 220, 40);
            } else {
                SetPrim(dl, 200, 80, 255);
            }
            PushLine(dl, s.a, s.b, sel ? 2.2f : (s.lastTestGreens > 0 ? 2.0f : occupiable ? 1.4f : 0.6f));
            if (occupiable) {
                Vec3f through = { Math_SinS(s.throughYaw), 0.0f, Math_CosS(s.throughYaw) };
                PushLine(dl, mid, VecAdd(mid, VecScale(through, 14.0f)), 0.8f);
            }
            // sphere-occupiable pocket markers (cyan): where Link's body actually fits
            if (sel || occupiable) {
                SetPrim(dl, 40, 230, 255);
                for (const Vec3f& p : s.pockets) {
                    PushOcta(dl, p, sel ? 3.0f : 1.8f);
                }
            }
        }
    }

    // Marked seam (bright spring-green line; point seams show their vertical sampling axis)
    if (sOv.drawMark && sSeam.valid) {
        SetPrim(dl, 0, 255, 160);
        if (DistXYZ(sSeam.a, sSeam.b) < 1.0f) {
            Vec3f lo = { sSeam.a.x, sSeam.a.y - 25.0f, sSeam.a.z };
            Vec3f hi = { sSeam.a.x, sSeam.a.y + 25.0f, sSeam.a.z };
            PushLine(dl, lo, hi, 1.2f);
            PushOcta(dl, sSeam.a, 4.0f);
        } else {
            PushLine(dl, sSeam.a, sSeam.b, 1.6f);
            PushOcta(dl, sSeam.a, 3.0f);
            PushOcta(dl, sSeam.b, 3.0f);
        }
    }

    // Base pose (white marker + facing tick)
    if (sOv.drawBase && sBasePoseValid) {
        SetPrim(dl, 240, 240, 240);
        PushOcta(dl, sBasePos, 6.0f);
        Vec3f fwd = { Math_SinS((s16)sBaseYaw), 0.0f, Math_CosS((s16)sBaseYaw) };
        PushLine(dl, sBasePos, VecAdd(sBasePos, VecScale(fwd, 25.0f)), 0.8f);
    }

    // Ghost trajectories (green = success)
    if (sOv.drawTrajs && sOv.trajMode != 0) {
        SetPrim(dl, 60, 255, 90);
        int drawn = 0;
        for (auto& [idx, traj] : sGhostSuccessTrajs) {
            if (drawn >= sOv.maxTrajs) {
                break;
            }
            if (traj.empty() || !inRange(traj.front())) {
                continue;
            }
            for (size_t s = 1; s < traj.size(); s++) {
                PushLine(dl, traj[s - 1], traj[s], 0.5f);
            }
            drawn++;
        }
        // Selected heatmap cell: re-simulated trajectory in yellow, one per offset.
        if (sOv.trajMode == 2 && sSelYaw >= 0 && sSelSpeed >= 0 && sGhostResults.Valid()) {
            SetPrim(dl, 255, 255, 60);
            for (int k = 0; k < sGhostResults.offCount; k++) {
                std::vector<Vec3f> traj = GhostResimulate(sSelYaw, sSelSpeed, k);
                for (size_t s = 1; s < traj.size(); s++) {
                    PushLine(dl, traj[s - 1], traj[s], 0.8f);
                }
            }
        }
    }

    // Telemetry arrows for the selected (or latest) sample
    if (sOv.drawTelemetry && !sTelemetry.empty()) {
        const WallCheckSample* s = nullptr;
        if (sSelTelemetry >= 0 && sSelTelemetry < (int)sTelemetry.size()) {
            s = &sTelemetry[sSelTelemetry];
        } else if (sTelemetryDrawLive) {
            s = &sTelemetry.back();
        }
        if (s != nullptr && inRange(s->prev)) {
            SetPrim(dl, 255, 220, 0); // intended displacement
            PushLine(dl, s->prev, s->next, 0.9f);
            PushOcta(dl, s->next, 2.0f);
            SetPrim(dl, 60, 255, 90); // resolved displacement
            PushLine(dl, s->prev, s->resolved, 0.9f);
            PushOcta(dl, s->resolved, 2.0f);
            if (s->hit) {
                SetPrim(dl, 255, 60, 60); // displacement the wall ate
                PushLine(dl, s->resolved, s->next, 0.6f);
                SetPrim(dl, 0, 160, 255);
                PushTri(dl, s->polyV[0], s->polyV[1], s->polyV[2]);
            }
        }
    }

    // Static lookup-grid boundaries near the player (the subdiv-miss hunting aid)
    if (sOv.drawSubdiv && gPlayState->colCtx.colHeader != nullptr) {
        CollisionContext* colCtx = &gPlayState->colCtx;
        SetPrim(dl, 255, 140, 0);
        f32 y0 = eye.y - 60.0f, y1 = eye.y + 120.0f;
        for (int axis = 0; axis < 2; axis++) {
            f32 minB = axis == 0 ? colCtx->minBounds.x : colCtx->minBounds.z;
            f32 len = axis == 0 ? colCtx->subdivLength.x : colCtx->subdivLength.z;
            int amount = axis == 0 ? colCtx->subdivAmount.x : colCtx->subdivAmount.z;
            if (len <= 1.0f) {
                continue;
            }
            for (int i = 1; i < amount; i++) {
                f32 c = minB + i * len;
                f32 d = axis == 0 ? fabsf(c - eye.x) : fabsf(c - eye.z);
                if (d > sOv.drawDist * 0.5f) {
                    continue;
                }
                // A vertical strip of the boundary plane near the player.
                if (axis == 0) {
                    PushLine(dl, { c, y0, eye.z - 200.0f }, { c, y0, eye.z + 200.0f }, 0.6f);
                    PushLine(dl, { c, y1, eye.z - 200.0f }, { c, y1, eye.z + 200.0f }, 0.6f);
                    PushLine(dl, { c, y0, eye.z }, { c, y1, eye.z }, 0.6f);
                } else {
                    PushLine(dl, { eye.x - 200.0f, y0, c }, { eye.x + 200.0f, y0, c }, 0.6f);
                    PushLine(dl, { eye.x - 200.0f, y1, c }, { eye.x + 200.0f, y1, c }, 0.6f);
                    PushLine(dl, { eye.x, y0, c }, { eye.x, y1, c }, 0.6f);
                }
            }
        }
    }
}

// Defined extern "C" below the namespace: OPEN_DISPS declares FrameInterpolation_RecordOpenChild
// at block scope, which only links if the enclosing function has C linkage (colViewer does the same).

// ============================================================================================
// UI helpers
// ============================================================================================

static void HelpTip(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", text);
    }
}

static void DrawTargetsStrip() {
    Player* player = (gPlayState != nullptr) ? GET_PLAYER(gPlayState) : nullptr;
    bool inGame = (player != nullptr);

    ImGui::BeginDisabled(!inGame);
    if (ImGui::Button("Mark wall Link touches")) {
        if (player->actor.bgCheckFlags & 8 && player->actor.wallPoly != nullptr) {
            CollisionContext* colCtx = &gPlayState->colCtx;
            PolyRef ref;
            ref.bgId = player->actor.wallBgId;
            if (ref.bgId == BGCHECK_SCENE) {
                ref.polyId = (s32)(player->actor.wallPoly - colCtx->colHeader->polyList);
            } else {
                ref.polyId = (s32)(player->actor.wallPoly - colCtx->dyna.polyList);
            }
            MarkFromPoly(ref);
        }
    }
    HelpTip("Walk into the wall you want to clip through, then press this. The crossing of this\n"
            "poly's plane (within its expanded bounds) becomes the success condition for sweeps.");
    ImGui::SameLine();
    ImGui::TextColored(sMark.valid ? ImVec4(0.3f, 1.0f, 0.5f, 1.0f) : ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                       sMark.valid ? "wall marked (poly %d, bg %d)" : "no wall marked", sMark.polyId, sMark.bgId);

    if (sMark.valid) {
        // Auto-derive a seam from one of the marked poly's edges: edge seams (poly borders =
        // where it meets neighbors) are where clips actually live. Left/right are as seen
        // standing in front of the wall (on its normal side) looking at it; with a triangle,
        // two picks can resolve to the same edge.
        auto pickEdge = [](int which) { // 0 = left, 1 = right, 2 = top, 3 = bottom
            Vec3f up = { 0.0f, 1.0f, 0.0f };
            Vec3f rightDir = VecNorm(VecCross(up, sMark.n)); // viewer-right when facing the front
            int best = 0;
            f32 bestScore = -1.0e30f;
            for (int e = 0; e < 3; e++) {
                Vec3f mid = VecScale(VecAdd(sMark.v[e], sMark.v[(e + 1) % 3]), 0.5f);
                Vec3f rel = VecSub(mid, sMark.center);
                f32 score = 0.0f;
                switch (which) {
                    case 0:
                        score = -VecDot(rel, rightDir);
                        break;
                    case 1:
                        score = VecDot(rel, rightDir);
                        break;
                    case 2:
                        score = rel.y;
                        break;
                    case 3:
                        score = -rel.y;
                        break;
                }
                if (score > bestScore) {
                    bestScore = score;
                    best = e;
                }
            }
            sSeam.valid = true;
            sSeam.a = sMark.v[best];
            sSeam.b = sMark.v[(best + 1) % 3];
            sCfg.aimMode = 1;
            if (gPlayState != nullptr && !sBasePoseValid) {
                sBasePos = GET_PLAYER(gPlayState)->actor.world.pos;
                sBaseYaw = (uint16_t)GET_PLAYER(gPlayState)->actor.shape.rot.y;
                sBasePoseValid = true;
            }
        };
        ImGui::TextUnformatted("  aim seam at edge:");
        ImGui::SameLine();
        if (ImGui::SmallButton("Left##edge")) {
            pickEdge(0);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Right##edge")) {
            pickEdge(1);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Top##edge")) {
            pickEdge(2);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Bottom##edge")) {
            pickEdge(3);
        }
        HelpTip("Marks one edge of the marked poly as the sweep seam and switches to seam-targeted\n"
                "aim mode. Edges are the poly's borders with its neighbors - corner seams and\n"
                "wall-floor junctions. Left/right = facing the wall from its front side; vertical\n"
                "edges make the offset axis sample heights along the corner.");
    }

    if (ImGui::Button("Set base pose from Link")) {
        sBasePos = player->actor.world.pos;
        sBaseYaw = (uint16_t)player->actor.shape.rot.y;
        sBasePoseValid = true;
        sCfg.yawCenter = sBaseYaw;
    }
    HelpTip("Captures Link's position/facing as the sweep origin. Sweep offsets and the yaw grid\n"
            "are all relative to this pose.");
    ImGui::SameLine();
    if (sBasePoseValid) {
        ImGui::Text("base: (%.0f, %.0f, %.0f) yaw 0x%04X", sBasePos.x, sBasePos.y, sBasePos.z, sBaseYaw);
    } else {
        ImGui::TextDisabled("no base pose");
    }

    if (ImGui::Button("Set goal point at Link")) {
        sGoal.pos = player->actor.world.pos;
        sGoal.valid = true;
    }
    HelpTip("Sets the goal point at Link's CURRENT position. Workflow for a behind-the-seam point:\n"
            "noclip/teleport Link just behind the wall at the seam, press this, then move Link back\n"
            "to a start spot in front. 'HUNT to point' then searches angles/speeds FROM Link's live\n"
            "position for any path that reaches this point (goal-only: a clip that threads the seam\n"
            "and arrives is the win). The point stays fixed in the world wherever you set it.");
    ImGui::SameLine();
    if (sGoal.valid) {
        ImGui::Text("goal (%.0f, %.0f, %.0f)", sGoal.pos.x, sGoal.pos.y, sGoal.pos.z);
        ImGui::SameLine();
        if (ImGui::SmallButton("clear##goal")) {
            sGoal.valid = false;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("radius##goal", &sGoal.radius, 0.5f, 2.0f, 100.0f, "%.0f u");
    } else {
        ImGui::TextDisabled("no goal point");
    }

    if (sSeam.valid) {
        f32 seamLen = DistXYZ(sSeam.a, sSeam.b);
        ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.7f, 1.0f), "seam marked (%.1f u%s)", seamLen,
                           seamLen < 1.0f ? ", point" : "");
        ImGui::SameLine();
        if (ImGui::SmallButton("clear##seam")) {
            sSeam.valid = false;
        }
    } else {
        ImGui::TextDisabled("no seam marked (use a Gap Atlas finding or Probe leak)");
    }

    // The one-press methodical search: mark the touched wall (or reuse the existing mark+seam),
    // then run the multi-pass hunt -- the angle fan is centered on the wall's own inward normal
    // and the start positions form polar rings at several approach distances, so Link's current
    // stance has no influence on coverage.
    ImGui::Separator();
    bool touching = inGame && (player->actor.bgCheckFlags & 8) && player->actor.wallPoly != nullptr;
    bool huntReady = touching || (sMark.valid && sSeam.valid);
    if (sHunt.active) {
        if (ImGui::Button("Cancel hunt", ImVec2(160, 0))) {
            sHunt.active = false;
            sGhost.running = false;
            snprintf(sHunt.status, sizeof(sHunt.status), "Hunt cancelled (%zu clips kept).", sHunt.hits.size());
        }
    } else {
        ImGui::BeginDisabled(!huntReady);
        if (ImGui::Button("HUNT this wall", ImVec2(160, 0))) {
            if (touching) {
                CollisionContext* colCtx = &gPlayState->colCtx;
                PolyRef ref;
                ref.bgId = player->actor.wallBgId;
                ref.polyId = (ref.bgId == BGCHECK_SCENE)
                                 ? (s32)(player->actor.wallPoly - colCtx->colHeader->polyList)
                                 : (s32)(player->actor.wallPoly - colCtx->dyna.polyList);
                MarkFromPoly(ref);

                // Seam = the most vertical edge of the poly nearest Link (corner seams are the
                // usual clip spots); if the poly has no vertical-ish edge, the nearest edge.
                Vec3f linkPos = player->actor.world.pos;
                int best = -1, bestAny = 0;
                f32 bestDist = 1.0e30f, bestAnyDist = 1.0e30f;
                for (int e = 0; e < 3; e++) {
                    Vec3f a = sMark.v[e], b = sMark.v[(e + 1) % 3];
                    Vec3f d = VecNorm(VecSub(b, a));
                    f32 mid = DistXYZ(VecScale(VecAdd(a, b), 0.5f), linkPos);
                    if (fabsf(d.y) > 0.6f && mid < bestDist) {
                        bestDist = mid;
                        best = e;
                    }
                    if (mid < bestAnyDist) {
                        bestAnyDist = mid;
                        bestAny = e;
                    }
                }
                int pick = (best >= 0) ? best : bestAny;
                sSeam.valid = true;
                sSeam.a = sMark.v[pick];
                sSeam.b = sMark.v[(pick + 1) % 3];
            }
            Hunt_Start();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!sGoal.valid);
        if (ImGui::Button("HUNT to point", ImVec2(140, 0))) {
            Hunt_StartPoint();
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (huntReady || sGoal.valid || sHunt.active) {
        ImGui::TextDisabled("grounded, velocity +-4..27 x angle, at Link's height");
    } else {
        ImGui::TextDisabled("touch a wall / mark seam / set goal point");
    }
    HelpTip("Two methodical multi-pass searches, both GROUNDED at Link's current height with raw\n"
            "velocity x angle (both speed signs, facing auto-derived - no tech assumptions):\n"
            "- HUNT this wall: aims along the marked seam, incidence fan +-33.75 deg around the\n"
            "  wall's inward normal, six approach distances (15..150). Touching a wall marks it\n"
            "  and picks its best corner edge; otherwise the existing mark + seam are used.\n"
            "- HUNT to point: from Link's stance toward the goal point - travel angles fan +-45\n"
            "  deg around the direct bearing, lateral nudges +-24, three small back-offs. Success\n"
            "  is the path passing within the goal radius.\n"
            "Greens collect into the hunt log on the Ghost Sweep tab; map a green's speed back to\n"
            "real tech afterwards (18 = superslide family, 13-18 = ESS, 5-9 = lunges/rolls).");
    ImGui::TextUnformatted(sHunt.status);
    ImGui::EndDisabled();
}

static void TeleportLinkTo(const Vec3f& pos) {
    if (gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);
    player->actor.world.pos = pos;
    player->actor.prevPos = pos;
    player->linearVelocity = 0.0f;
    player->actor.speedXZ = 0.0f;
    player->actor.velocity = { 0.0f, 0.0f, 0.0f };
}

// ---------------------------------- Calibration tab ----------------------------------

static void DrawCalibTab() {
    ImGui::TextWrapped("Ground-truth gate. Capture spots you KNOW the answer for -- stand at a confirmed clip "
                       "and 'Mark CLIP', stand at a wall that famously does NOT clip and 'Mark NO-CLIP'. Then "
                       "'Run' reproduces the tool's verdict at each (nearest scanned seam + battery) and scores "
                       "it against what you told it. High match = trust the heatmaps; mismatches point at the "
                       "exact wrong assumption.");
    ImGui::Separator();

    bool inGame = (gPlayState != nullptr);
    ImGui::SetNextItemWidth(180.0f);
    ImGui::InputText("Label", sCalibNameBuf, sizeof(sCalibNameBuf));
    ImGui::SameLine();
    ImGui::BeginDisabled(!inGame);
    if (ImGui::Button("Mark CLIP here")) {
        Calib_AddHere(true);
    }
    ImGui::SameLine();
    if (ImGui::Button("Mark NO-CLIP here")) {
        Calib_AddHere(false);
    }
    ImGui::EndDisabled();
    HelpTip("Captures Link's current position as a ground-truth spot for this scene. Stand exactly where the\n"
            "clip happens (or at the non-clipping wall) before pressing.");

    ImGui::BeginDisabled(sCalibRun.active || sHunt.active || sGhost.running || sSeams.empty());
    if (ImGui::Button("Run calibration (this scene)", ImVec2(220, 0))) {
        Calib_Start();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        Calib_Save();
    }
    ImGui::SameLine();
    if (ImGui::Button("Load")) {
        Calib_Load();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::SliderFloat("Match dist", &sCalibMatchDist, 20.0f, 300.0f, "%.0f u");
    HelpTip("How near a scanned seam must be to a calibration point to be treated as 'the' seam for it.");
    ImGui::TextUnformatted(sCalibStatus);
    if (sCalibRun.active) {
        ImGui::TextUnformatted(sCalibRun.status);
    }

    Vec3f linkPos = inGame ? GET_PLAYER(gPlayState)->actor.world.pos : Vec3f{ 0, 0, 0 };
    if (ImGui::BeginTable("calib", 6,
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, 260))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Label");
        ImGui::TableSetupColumn("Expect", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Tool", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Match", ImGuiTableColumnFlags_WidthFixed, 56.0f);
        ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 44.0f);
        ImGui::TableHeadersRow();
        int deleteIdx = -1;
        for (int i = 0; i < (int)sCalib.size(); i++) {
            CalibEntry& e = sCalib[i];
            if (e.scene != sLastSceneNum) {
                continue;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.name);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.expectClip ? "CLIP" : "no-clip");
            ImGui::TableNextColumn();
            if (e.resultGreens < 0) {
                ImGui::TextDisabled("-");
            } else if (e.resultGreens > 0) {
                ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.5f, 1.0f), "clip");
            } else {
                ImGui::TextUnformatted("no-clip");
            }
            ImGui::TableNextColumn();
            if (e.resultGreens < 0) {
                ImGui::TextDisabled("-");
            } else if ((e.resultGreens > 0) == (e.expectClip != 0)) {
                ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.5f, 1.0f), "PASS");
            } else {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "FAIL");
            }
            ImGui::TableNextColumn();
            ImGui::Text("%.0f", DistXYZ(e.pos, linkPos));
            ImGui::TableNextColumn();
            char del[24];
            snprintf(del, sizeof(del), "X##cal%d", i);
            if (ImGui::SmallButton(del)) {
                deleteIdx = i;
            }
        }
        ImGui::EndTable();
        if (deleteIdx >= 0) {
            sCalib.erase(sCalib.begin() + deleteIdx);
        }
    }
    ImGui::BeginDisabled(!inGame);
    if (ImGui::Button("Teleport to selected scene's first entry") && !sCalib.empty()) {
        for (const CalibEntry& e : sCalib) {
            if (e.scene == sLastSceneNum) {
                Vec3f p = e.pos;
                p.y += 5.0f;
                TeleportLinkTo(p);
                break;
            }
        }
    }
    ImGui::EndDisabled();
}

// ---------------------------------- Seam Map tab ----------------------------------

static void DrawSeamMapTab() {
    ImGui::TextWrapped("The structural front door: every seam BETWEEN wall sections in the scene - gaps "
                       "between objects (priority), corners where walls touch, and static/dyna joints - "
                       "found topologically, verified by threading the engine's own line test through the "
                       "hole, and auto-highlighted in-world. Test one with a targeted battery aimed through "
                       "its gap.");
    ImGui::Separator();

    if (ImGui::Button("Scan seams", ImVec2(120, 0))) {
        sSeamScanRequested = true;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Auto-scan on scene load", &sSeamCfg.autoScan);
    ImGui::SameLine();
    ImGui::Checkbox("Include dyna", &sSeamCfg.includeDyna);
    ImGui::SetNextItemWidth(160.0f);
    ImGui::SliderFloat("Min seam length", &sSeamCfg.minLength, 10.0f, 200.0f, "%.0f u");
    HelpTip("'Large seams only': corner seams below this are dropped; gap/joint seams get a relaxed\n"
            "half-length floor since real holes between objects are rarer and more valuable.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderFloat("Max gap", &sSeamCfg.maxGap, 4.0f, 80.0f, "%.0f u");
    for (int c = 0; c < kSeamClassCount; c++) {
        ImGui::Checkbox(kSeamClassNames[c], &sSeamCfg.classEnabled[c]);
        if (c < kSeamClassCount - 1) {
            ImGui::SameLine();
        }
    }
    ImGui::Checkbox("Plane-intersection corners", &sSeamCfg.planeCorners);
    HelpTip("The 'Overlap' class (blue): corners where two walls overlap with NO mesh edge at the\n"
            "seam - the common OoT corner an edge scan can't see. Found by intersecting nearby\n"
            "wall planes. A DIFFERENT clip method than edge gaps (you thread the plane crossing),\n"
            "hence the distinct color.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderFloat("Plane proximity", &sSeamCfg.planeProximity, 4.0f, 40.0f, "%.0f u");
    HelpTip("How close the plane-intersection line must run to BOTH wall footprints to count -\n"
            "tighter rejects far-apart walls whose planes happen to cross somewhere off in space.");
    ImGui::SameLine();
    ImGui::Checkbox("Confirmed only##seamlist", &sSeamCfg.confirmedOnly);
    HelpTip("List/highlight only seams where verification found at least one point the engine's\n"
            "line test threads with no hit. Sealed seams are still scanned (uncheck to see them).");
    ImGui::TextUnformatted(sSeamStatus);
    if (sSeamProbeCursor < sSeams.size()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(verifying %zu/%zu)", sSeamProbeCursor, sSeams.size());
    }

    // ---- Auto-Hunt: the one button that does the searching for you ----
    ImGui::Separator();
    bool verifying = sSeamProbeCursor < sSeams.size();
    if (!sAuto.active) {
        ImGui::BeginDisabled(sSeams.empty() || verifying || sHunt.active || sGhost.running);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.4f, 0.5f, 1.0f));
        if (ImGui::Button("AUTO-HUNT SCENE", ImVec2(190, 0))) {
            AutoHunt_Start();
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();
        HelpTip("Runs the per-seam clip battery on EVERY eligible seam in the scene, unattended, and\n"
                "marks the ones that clip (brightest green in-world, 'PUSH'/green in the Test column).\n"
                "This is the 'find stuff for me' button: you don't pick spots, it tests them all and\n"
                "hands you the shortlist. Tick 'Clippable only' afterward to see just the hits.");
    } else {
        if (ImGui::Button("Stop auto-hunt", ImVec2(190, 0))) {
            sAuto.active = false;
            sHunt.active = false;
            sGhost.running = false;
            snprintf(sAuto.status, sizeof(sAuto.status), "Auto-hunt stopped: %d clippable of %d tested.",
                     sAuto.clipped, sAuto.tested);
        }
    }
    ImGui::SameLine();
    ImGui::Checkbox("Prioritize roomy seams", &sAuto.prioritizeOccupiable);
    HelpTip("Test sphere-occupiable seams first (most promising). Does NOT skip the rest -- a single\n"
            "point-sample can misjudge a sub-cell sliver where a single-frame clip lives, so every\n"
            "seam still gets tested if the Max-seams budget allows.");

    ImGui::Checkbox("Limit to distance from Link", &sAuto.limitToDistance);
    HelpTip("Only auto-hunt seams within the radius below, measured from Link's position when you\n"
            "press the button. Search your immediate surroundings instead of the whole scene.");
    if (sAuto.limitToDistance) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160.0f);
        ImGui::SliderFloat("Radius", &sAuto.maxDist, 100.0f, 5000.0f, "%.0f u");
        if (gPlayState != nullptr) {
            // live count of in-range seams so you can see the scope before committing
            Vec3f lp = GET_PLAYER(gPlayState)->actor.world.pos;
            int n = 0;
            for (const SceneSeam& s : sSeams) {
                if (DistXYZ(VecScale(VecAdd(s.a, s.b), 0.5f), lp) <= sAuto.maxDist) {
                    n++;
                }
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(%d in range)", n);
        }
    }
    ImGui::SetNextItemWidth(120.0f);
    ImGui::SliderInt("Max seams", &sAuto.maxSeams, 10, 300);
    ImGui::SameLine();
    ImGui::Checkbox("Clippable only", &sSeamCfg.showClippableOnly);
    HelpTip("Filter the list to only seams Auto-Hunt confirmed clippable. Your shortlist.");
    if (sAuto.status[0] != '\0') {
        ImGui::TextUnformatted(sAuto.status);
    }

    Player* player = (gPlayState != nullptr) ? GET_PLAYER(gPlayState) : nullptr;
    Vec3f linkPos = (player != nullptr) ? player->actor.world.pos : Vec3f{ 0, 0, 0 };

    // Pre-filter into a visible-index list, THEN clip over that. ImGuiListClipper does not support
    // skipping rows with `continue` inside the clipped range -- when a filter hides most rows it
    // corrupts the clipper's height accounting and asserts/crashes in debug. Filtering first and
    // clipping the result is the correct pattern.
    static std::vector<int> visibleSeams;
    visibleSeams.clear();
    for (int n = 0; n < (int)sSeams.size(); n++) {
        const SceneSeam& s = sSeams[n];
        if (n != sSelSceneSeam) {
            if (sSeamCfg.confirmedOnly && s.probed && s.pockets.empty()) {
                continue;
            }
            if (sSeamCfg.showClippableOnly && s.lastTestGreens <= 0) {
                continue;
            }
        }
        visibleSeams.push_back(n);
    }

    if (ImGui::BeginTable("seams", 8,
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, 240))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 38.0f);
        ImGui::TableSetupColumn("Class", ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("Len", ImGuiTableColumnFlags_WidthFixed, 44.0f);
        ImGui::TableSetupColumn("Gap", ImGuiTableColumnFlags_WidthFixed, 44.0f);
        ImGui::TableSetupColumn("Fits", ImGuiTableColumnFlags_WidthFixed, 50.0f); // #1 sphere pockets
        ImGui::TableSetupColumn("Guard", ImGuiTableColumnFlags_WidthFixed, 56.0f); // #3 axis profile
        ImGui::TableSetupColumn("Test", ImGuiTableColumnFlags_WidthFixed, 80.0f);  // ghost battery verdict
        ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 52.0f);
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin((int)visibleSeams.size());
        while (clipper.Step()) {
            for (int vi = clipper.DisplayStart; vi < clipper.DisplayEnd; vi++) {
                int n = visibleSeams[vi];
                const SceneSeam& s = sSeams[n];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                char label[16];
                snprintf(label, sizeof(label), "%d", n);
                if (ImGui::Selectable(label, sSelSceneSeam == n, ImGuiSelectableFlags_SpanAllColumns)) {
                    sSelSceneSeam = n;
                }
                ImGui::TableNextColumn();
                if (s.crossAxis) {
                    ImGui::TextColored(ImVec4(1.0f, 0.4f, 1.0f, 1.0f), "%s", kSeamClassNames[s.cls]);
                } else {
                    ImGui::TextUnformatted(kSeamClassNames[s.cls]);
                }
                ImGui::TableNextColumn();
                ImGui::Text("%.0f", s.length);
                ImGui::TableNextColumn();
                if (s.cls == SEAM_CORNER) {
                    ImGui::TextUnformatted("-");
                } else {
                    ImGui::Text("%.1f", s.gapWidth);
                }
                ImGui::TableNextColumn();
                if (!s.probed) {
                    ImGui::TextDisabled("...");
                } else if (!s.pockets.empty()) {
                    ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f), "%zu", s.pockets.size()); // sphere fits
                } else if (!s.holes.empty()) {
                    ImGui::TextDisabled("ray"); // thin hole only; sphere too big
                } else {
                    ImGui::TextDisabled("no");
                }
                ImGui::TableNextColumn();
                {
                    uint8_t g = s.guardA | s.guardB;
                    const char* gtxt = s.crossAxis ? "X x Z"
                                       : g == 3    ? "XZ"
                                       : g == 1    ? "X"
                                       : g == 2    ? "Z"
                                                   : "-";
                    if (s.crossAxis) {
                        ImGui::TextColored(ImVec4(1.0f, 0.4f, 1.0f, 1.0f), "%s", gtxt);
                    } else if (s.weakGuard) {
                        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%s~", gtxt);
                    } else {
                        ImGui::TextUnformatted(gtxt);
                    }
                }
                ImGui::TableNextColumn();
                if (sHunt.active && sHunt.mode == 2 && sHunt.targetSeam == n) {
                    ImGui::TextDisabled("...");
                } else if (s.lastTestGreens > 0) {
                    ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), "%d@%.0f", s.lastTestGreens,
                                       s.lastTestBestSpeed);
                } else if (s.lastTestGreens == 0) {
                    ImGui::TextDisabled("no clip");
                } else {
                    ImGui::TextUnformatted("-");
                }
                ImGui::TableNextColumn();
                Vec3f mid = VecScale(VecAdd(s.a, s.b), 0.5f);
                ImGui::Text("%.0f", DistXYZ(mid, linkPos));
            }
        }
        ImGui::EndTable();
    }

    bool haveSel = sSelSceneSeam >= 0 && sSelSceneSeam < (int)sSeams.size();
    ImGui::BeginDisabled(!haveSel || gPlayState == nullptr);
    if (ImGui::Button("Teleport to seam")) {
        const SceneSeam& s = sSeams[sSelSceneSeam];
        Vec3f mid = VecScale(VecAdd(s.a, s.b), 0.5f);
        Vec3f through = { Math_SinS(s.throughYaw), 0.0f, Math_CosS(s.throughYaw) };
        Vec3f p = VecSub(mid, VecScale(through, 50.0f));
        p.y += 5.0f;
        TeleportLinkTo(p);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(sHunt.active || sGhost.running);
    if (ImGui::Button("Test this seam", ImVec2(130, 0))) {
        Seam_Test(sSelSceneSeam);
    }
    ImGui::EndDisabled();
    HelpTip("Targeted velocity battery: trials aimed THROUGH the gap (tight +-13.5 deg fan around\n"
            "the through direction), spanning the pocket band, grounded at the seam's own floor,\n"
            "|speed| ladder 4..27, three distances. The green count + min speed land in the Test\n"
            "column; details in the Ghost hunt log. (Auto-Hunt runs this on every seam for you.)");
    ImGui::SameLine();
    if (ImGui::Button("Load into sweep")) {
        const SceneSeam& s = sSeams[sSelSceneSeam];
        sSeam.valid = true;
        sSeam.a = s.a;
        sSeam.b = s.b;
        MarkFromPoly(s.pa);
        sCfg.aimMode = 1;
    }
    HelpTip("Just sets this seam + its poly as the sweep targets (no run) for manual Ghost/Live\n"
            "sweeps with your own grid.");
    ImGui::EndDisabled();
    if (sHunt.active && sHunt.mode == 2) {
        ImGui::TextUnformatted(sHunt.status);
    }
    if (haveSel) {
        const SceneSeam& s = sSeams[sSelSceneSeam];
        ImGui::TextDisabled("sel: %s len %.0f gap %.1f | fits %zu | guard %s%s | test %s",
                            kSeamClassNames[s.cls], s.length, s.gapWidth, s.pockets.size(),
                            s.crossAxis ? "XxZ" : (s.guardA | s.guardB) == 3 ? "XZ" : (s.guardA | s.guardB) == 1 ? "X" : "Z",
                            s.weakGuard ? "~" : "",
                            s.lastTestGreens < 0 ? "-" : s.lastTestGreens == 0 ? "no clip" : "clips");
    }
}

// ---------------------------------- Sweep config + heatmap (shared) ----------------------------------

static void DrawSweepConfig() {
    if (ImGui::TreeNodeEx("Sweep grid", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::BeginCombo("Tech preset", sAppliedPreset ? sAppliedPreset->name : "apply a tech preset...")) {
            for (const TechPreset& p : kTechPresets) {
                if (ImGui::Selectable(p.name)) {
                    ApplyTechPreset(p);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", p.tip);
                }
            }
            ImGui::EndCombo();
        }
        HelpTip("One click per momentum tech: sets the speed range/step, trial frames, ghost Y mode,\n"
                "and a live-sweep sustain suggestion. Yaw, offsets, aim mode, and targets are left\n"
                "alone. Negative speeds mean the tech travels backward - the sweep still drives\n"
                "travel toward the target and flips Link's facing automatically.\n"
                "Hover each entry for the mechanics and any setup notes.");

        ImGui::SetNextItemWidth(240.0f);
        ImGui::Combo("Aim mode", &sCfg.aimMode, "Yaw grid around base pose\0Aim at marked seam\0");
        HelpTip("Yaw grid: classic sweep - fixed yaw columns, start points offset sideways around\n"
                "the base pose.\n"
                "Aim at seam: every trial is aimed at a point ALONG the marked seam segment - the\n"
                "offset axis walks the seam (heights, for vertical corner seams), the yaw axis\n"
                "becomes angle-of-incidence deviation, and back-off is the approach distance.\n"
                "Threading the gap is what clips, so this concentrates trials on the gap itself.");
        if (sCfg.aimMode == 1) {
            if (sSeam.valid) {
                f32 len = DistXYZ(sSeam.a, sSeam.b);
                ImGui::Text("Seam: (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f), %.1f u%s", sSeam.a.x, sSeam.a.y,
                            sSeam.a.z, sSeam.b.x, sSeam.b.y, sSeam.b.z, len,
                            len < 1.0f ? " (point: offsets sample vertically)" : "");
            } else {
                ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f),
                                   "No seam marked - use 'Mark seam from finding' (Gap Atlas) or "
                                   "'Mark seam at leak' (Probe).");
            }
        }

        uint16_t yawStepU = (uint16_t)sCfg.yawStep, yawRangeU = (uint16_t)sCfg.yawRangeHalf;
        if (sCfg.aimMode == 0) {
            ImGui::SetNextItemWidth(110.0f);
            ImGui::InputScalar("Travel yaw center", ImGuiDataType_U16, &sCfg.yawCenter, nullptr, nullptr, "%04X",
                               ImGuiInputTextFlags_CharsHexadecimal);
            HelpTip("Direction of MOTION, not facing: backward techs (negative speed) automatically\n"
                    "face the opposite way so they still travel along this yaw. No more manual\n"
                    "+0x8000 for superslides.");
            ImGui::SameLine();
            ImGui::TextDisabled("(%.1f deg)", (f32)(s16)sCfg.yawCenter * 360.0f / 65536.0f);
            ImGui::SameLine();
            if (ImGui::SmallButton("Link facing") && gPlayState != nullptr) {
                sCfg.yawCenter = (uint16_t)GET_PLAYER(gPlayState)->actor.shape.rot.y;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("into marked wall") && sMark.valid) {
                // The wall's outward yaw is atan2(n.z, n.x) (see Actor_UpdateBgCheckInfo); into it is +0x8000.
                sCfg.yawCenter = (uint16_t)(Math_Atan2S(sMark.n.z, sMark.n.x) + 0x8000);
            }
        }
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputScalar(sCfg.aimMode ? "Incidence +- range" : "Yaw +- range", ImGuiDataType_U16, &yawRangeU,
                               nullptr, nullptr, "%04X", ImGuiInputTextFlags_CharsHexadecimal)) {
            sCfg.yawRangeHalf = std::clamp((int)yawRangeU, 0, 0x4000);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputScalar(sCfg.aimMode ? "Incidence step" : "Yaw step", ImGuiDataType_U16, &yawStepU, nullptr,
                               nullptr, "%04X", ImGuiInputTextFlags_CharsHexadecimal)) {
            sCfg.yawStep = std::clamp((int)yawStepU, 1, 0x2000);
        }
        ImGui::SetNextItemWidth(260.0f);
        float spd[3] = { sCfg.speedMin, sCfg.speedMax, sCfg.speedStep };
        if (ImGui::DragFloat3("Speed min/max/step", spd, 0.25f, -127.0f, 127.0f, "%.2f")) {
            sCfg.speedMin = spd[0];
            sCfg.speedMax = std::max(spd[0], spd[1]);
            sCfg.speedStep = std::max(0.05f, spd[2]);
        }
        HelpTip("Negative speeds are backwards motion (recoils, superslide ~-18). Displacement per\n"
                "frame is speed x 1.5.");
        ImGui::SetNextItemWidth(260.0f);
        float off[3] = { sCfg.offMin, sCfg.offMax, sCfg.offStep };
        if (ImGui::DragFloat3(sCfg.aimMode ? "Along-seam offset min/max/step" : "Lateral offset min/max/step", off,
                              0.25f, -512.0f, 512.0f, "%.2f")) {
            sCfg.offMin = off[0];
            sCfg.offMax = std::max(off[0], off[1]);
            sCfg.offStep = std::max(0.05f, off[2]);
        }
        HelpTip(sCfg.aimMode
                    ? "Aim-point positions along the marked seam, in units from its midpoint. For a\n"
                      "vertical corner seam this samples heights. Sub-unit steps thread precisely."
                    : "Start-position offsets perpendicular to the center yaw. Sub-unit positioning matters\n"
                      "for seam threads; widen this to map positional tolerance.");
        ImGui::SetNextItemWidth(160.0f);
        ImGui::DragFloat(sCfg.aimMode ? "Approach distance" : "Runway back-off", &sCfg.backOff, 0.5f, 0.0f, 500.0f,
                         "%.1f u");
        HelpTip(sCfg.aimMode
                    ? "How far back from the aim point each trial starts, along its own approach\n"
                      "direction (minimum 10). Larger = more frames in flight before arrival."
                    : "Moves every start point backwards along the center yaw, giving high speeds room\n"
                      "to reach the wall inside the trial window.");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderInt("Frames per trial", &sCfg.frames, 2, 80);

        ImGui::Checkbox("Radius from Link", &sCfg.radiusFromLink);
        ImGui::SameLine();
        if (sCfg.radiusFromLink) {
            ImGui::TextDisabled("(%.1f)", EffectiveRadius());
        } else {
            ImGui::SetNextItemWidth(120.0f);
            ImGui::DragFloat("##radius", &sCfg.radius, 0.1f, 1.0f, 40.0f, "%.1f u");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("Check height", &sCfg.checkHeight, 0.5f, 0.0f, 80.0f, "%.1f");
        HelpTip("The wall test's height offset (player uses 26, crawling 15). Below 5 + climb the\n"
                "engine switches to a different (buggy) line test branch - worth sweeping.");

        ImGui::SetNextItemWidth(200.0f);
        ImGui::Combo("Ghost Y mode", &sCfg.yMode, "Lock Y\0Snap to floor\0Gravity\0");
        if (sCfg.yMode == 2) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(180.0f);
            float grav[2] = { sCfg.gravity, sCfg.terminalVel };
            if (ImGui::DragFloat2("grav/term", grav, 0.05f, -30.0f, 0.0f, "%.2f")) {
                sCfg.gravity = grav[0];
                sCfg.terminalVel = grav[1];
            }
        }

        size_t total = (size_t)sCfg.YawCount() * sCfg.SpeedCount() * sCfg.OffCount();
        ImGui::Text("Grid: %d yaw x %d speed x %d offset = %zu trials", sCfg.YawCount(), sCfg.SpeedCount(),
                    sCfg.OffCount(), total);
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Success predicate", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Marked plane crossed", &sPred.usePlane);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("poly margin", &sPred.polyMargin, 0.5f, 0.0f, 40.0f, "%.1f u");
        HelpTip("Exact 2D distance beyond the marked TRIANGLE within which a plane crossing still\n"
                "counts (covers seam widths). This replaced the old AABB bound, which ballooned on\n"
                "diagonal walls and let corner-brushes count as clips.");
        ImGui::Checkbox("...or within", &sPred.nearSeam);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::DragFloat("of marked seam", &sPred.seamMargin, 0.5f, 0.0f, 60.0f, "%.1f u");
        HelpTip("Accepts crossings near the seam segment itself even if slightly outside the marked\n"
                "triangle - genuine seam threads cross in the gap BETWEEN polys. Corner-brushes pass\n"
                "far from the seam and stay rejected.");
        ImGui::Checkbox("Goal point reached", &sPred.useGoal);
        ImGui::Checkbox("Transition triggered (live only)", &sPred.useTransition);
        ImGui::Checkbox("Room changed (live only)", &sPred.useRoomChange);
        ImGui::TreePop();
    }
}

// Aggregated yaw x speed heatmap with offset roll-up; click selects a cell.
static void DrawHeatmap(const SweepResults& res, const SweepConfig& cfg, const Vec3f& base, const char* id) {
    if (!res.Valid()) {
        ImGui::TextDisabled("No results yet.");
        return;
    }
    static int cellPx = 12;
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Cell px", &cellPx, 4, 28);
    ImGui::SameLine();
    if (cfg.aimMode == 1) {
        ImGui::TextDisabled("x = incidence delta (+-0x%04X), y = speed (%.1f..%.1f)", (uint16_t)cfg.yawRangeHalf,
                            cfg.SpeedAt(0), cfg.SpeedAt(res.speedCount - 1));
    } else {
        ImGui::TextDisabled("x = travel yaw (0x%04X..0x%04X), y = speed (%.1f..%.1f)", (uint16_t)cfg.YawAt(0),
                            (uint16_t)cfg.YawAt(res.yawCount - 1), cfg.SpeedAt(0), cfg.SpeedAt(res.speedCount - 1));
    }

    ImGui::BeginChild(id, ImVec2(0, std::min(420, res.speedCount * cellPx + 20)), true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec2 origin = ImGui::GetCursorScreenPos();
    for (int j = 0; j < res.speedCount; j++) {
        for (int i = 0; i < res.yawCount; i++) {
            int success = 0, tested = 0;
            for (int k = 0; k < res.offCount; k++) {
                uint8_t o = res.outcome[res.Index(i, j, k)];
                tested += (o != OUTCOME_UNTESTED);
                success += (o == OUTCOME_SUCCESS);
            }
            ImU32 col;
            if (tested == 0) {
                col = IM_COL32(60, 60, 60, 255);
            } else if (success == 0) {
                col = IM_COL32(120, 30, 30, 255);
            } else {
                f32 frac = (f32)success / res.offCount;
                col = IM_COL32((int)(40 + 30 * (1.0f - frac)), (int)(120 + 135 * frac), 50, 255);
            }
            ImVec2 p0 = { origin.x + i * cellPx, origin.y + (res.speedCount - 1 - j) * cellPx };
            ImVec2 p1 = { p0.x + cellPx - 1, p0.y + cellPx - 1 };
            draw->AddRectFilled(p0, p1, col);
            if (sSelYaw == i && sSelSpeed == j) {
                draw->AddRect({ p0.x - 1, p0.y - 1 }, { p1.x + 1, p1.y + 1 }, IM_COL32(255, 255, 0, 255));
            }
        }
    }
    ImVec2 size = { (f32)(res.yawCount * cellPx), (f32)(res.speedCount * cellPx) };
    ImGui::InvisibleButton("heatcells", size);
    if (ImGui::IsItemHovered()) {
        ImVec2 m = ImGui::GetMousePos();
        int i = (int)((m.x - origin.x) / cellPx);
        int jFlip = (int)((m.y - origin.y) / cellPx);
        int j = res.speedCount - 1 - jFlip;
        if (i >= 0 && i < res.yawCount && j >= 0 && j < res.speedCount) {
            int success = 0, tested = 0;
            for (int k = 0; k < res.offCount; k++) {
                uint8_t o = res.outcome[res.Index(i, j, k)];
                tested += (o != OUTCOME_UNTESTED);
                success += (o == OUTCOME_SUCCESS);
            }
            if (cfg.aimMode == 1) {
                int n = cfg.yawRangeHalf / std::max(1, cfg.yawStep);
                s16 delta = (s16)((i - n) * cfg.yawStep);
                ImGui::SetTooltip("incidence %+.1f deg (delta 0x%04X)\nspeed %.2f (%.1f u/f)\n%d/%d aim points "
                                  "clipped%s",
                                  (f32)delta * 360.0f / 65536.0f, (uint16_t)delta, cfg.SpeedAt(j),
                                  cfg.SpeedAt(j) * kSpeedToDisp, success, tested, tested ? "" : " (untested)");
            } else {
                ImGui::SetTooltip("yaw 0x%04X (%.1f deg)\nspeed %.2f (%.1f u/f)\n%d/%d offsets clipped%s",
                                  (uint16_t)cfg.YawAt(i), (f32)cfg.YawAt(i) * 360.0f / 65536.0f, cfg.SpeedAt(j),
                                  cfg.SpeedAt(j) * kSpeedToDisp, success, tested, tested ? "" : " (untested)");
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                sSelYaw = i;
                sSelSpeed = j;
            }
        }
    }
    ImGui::EndChild();

    if (sSelYaw >= 0 && sSelSpeed >= 0 && sSelYaw < res.yawCount && sSelSpeed < res.speedCount) {
        Vec3f cellStart;
        s16 cellFacing, cellTravel;
        cfg.TrialPose(base, sSelYaw, sSelSpeed, res.offCount / 2, cellStart, cellFacing, cellTravel);
        if (cfg.aimMode == 1) {
            int n = cfg.yawRangeHalf / std::max(1, cfg.yawStep);
            ImGui::Text("Selected: incidence %+.1f deg, speed %.2f",
                        (f32)((sSelYaw - n) * cfg.yawStep) * 360.0f / 65536.0f, cfg.SpeedAt(sSelSpeed));
        } else {
            ImGui::Text("Selected: travel yaw 0x%04X, speed %.2f", (uint16_t)cfg.YawAt(sSelYaw),
                        cfg.SpeedAt(sSelSpeed));
        }

        // Hands-on translation: travel vs required facing, and where to hold the stick for that
        // facing given the CURRENT camera. Movement is camera-relative: worldYaw =
        // Camera_GetInputDirYaw + stickAngle (z_player.c Player_ProcessControlStick), with stick
        // angle 0 = straight up and positive = counter-clockwise (left).
        bool backward = cfg.SpeedAt(sSelSpeed) < 0.0f;
        ImGui::Text("Travel 0x%04X (%.0f deg) | face 0x%04X%s", (uint16_t)cellTravel,
                    (f32)cellTravel * 360.0f / 65536.0f, (uint16_t)cellFacing,
                    backward ? " (backward tech: faces away from travel)" : "");
        if (gPlayState != nullptr) {
            s16 camYaw = Camera_GetInputDirYaw(GET_ACTIVE_CAM(gPlayState));
            s16 stick = (s16)(cellFacing - camYaw);
            f32 stickDeg = (f32)stick * 360.0f / 65536.0f;
            int clock = (int)floorf(((-stickDeg) + 15.0f) / 30.0f);
            clock = ((clock % 12) + 12) % 12;
            ImGui::Text("Stick for that facing (current camera): %+.0f deg from up (~%d o'clock)", stickDeg,
                        clock == 0 ? 12 : clock);
            ImGui::SameLine();
            // mini stick diagram: 0 deg = up, positive = left
            ImDrawList* dlist = ImGui::GetWindowDrawList();
            ImVec2 c = ImGui::GetCursorScreenPos();
            f32 rad = 16.0f;
            c.x += rad + 2;
            c.y += rad - 6;
            dlist->AddCircle(c, rad, IM_COL32(140, 140, 140, 255), 24, 1.5f);
            f32 a = (f32)stick * (3.14159265f * 2.0f) / 65536.0f;
            ImVec2 dot = { c.x - sinf(a) * rad * 0.78f, c.y - cosf(a) * rad * 0.78f };
            dlist->AddLine(c, dot, IM_COL32(255, 255, 80, 255), 2.0f);
            dlist->AddCircleFilled(dot, 3.5f, IM_COL32(255, 255, 80, 255));
            ImGui::Dummy(ImVec2(rad * 2 + 6, rad * 2 + 2));
            ImGui::TextDisabled("(valid for the camera as it is right now; re-check after moving it)");
        }

        for (int k = 0; k < res.offCount; k++) {
            size_t idx = res.Index(sSelYaw, sSelSpeed, k);
            const char* txt = res.outcome[idx] == OUTCOME_SUCCESS ? "CLIP"
                              : res.outcome[idx] == OUTCOME_FAIL  ? "fail"
                                                                  : "-";
            ImGui::Text("  off %+6.2f: %s  (%u frames, end %.0f/%.0f/%.0f)", cfg.OffAt(k), txt, res.framesUsed[idx],
                        res.endPos[idx].x, res.endPos[idx].y, res.endPos[idx].z);
        }
    }
}

// ---------------------------------- Ghost tab ----------------------------------

static void DrawGhostTab() {
    ImGui::TextWrapped("Headless trajectory sweep: integrates a 'ghost Link' (no player state machine) and "
                       "resolves it against walls with BgCheck_EntitySphVsWall3, exactly like the player's "
                       "wall pass. Thousands of trials per second; verify hits with the Live sweep.");
    ImGui::Separator();
    DrawSweepConfig();
    ImGui::Separator();

    ImGui::SetNextItemWidth(180.0f);
    ImGui::SliderInt("Steps per frame", &sGhost.budget, 50, 5000);
    ImGui::SameLine();
    if (!sGhost.running) {
        if (ImGui::Button("Start ghost sweep", ImVec2(160, 0))) {
            Ghost_Start();
        }
    } else {
        if (ImGui::Button("Stop", ImVec2(160, 0))) {
            sGhost.running = false;
            snprintf(sGhostStatus, sizeof(sGhostStatus), "Stopped.");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Export CSV##ghost")) {
        ExportSweepCSV(sGhostResults, sGhost.cfg, sGhost.basePos, "ghost");
    }
    ImGui::TextUnformatted(sGhostStatus);

    size_t greens = GhostGreenCount();
    if (!sGhost.running && greens > 0 && sLive.state == LiveState::Idle) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.45f, 0.2f, 1.0f));
        char verifyLabel[64];
        snprintf(verifyLabel, sizeof(verifyLabel), "Verify %zu greens live", greens);
        if (ImGui::Button(verifyLabel, ImVec2(200, 0))) {
            Live_StartFromGhost();
        }
        ImGui::PopStyleColor();
        HelpTip("Runs the live sweep on exactly the ghost's grid (copied wholesale, so the funnel\n"
                "can't desync), skipping every cell the ghost failed. Captures the base savestate\n"
                "from the CURRENT game state - stand ready, or mid-tech for slide techs.");
    }

    if (!sHunt.hits.empty() || sHunt.active) {
        char huntHeader[96];
        snprintf(huntHeader, sizeof(huntHeader), "Hunt log: %zu clips###huntlog", sHunt.hits.size());
        if (ImGui::TreeNodeEx(huntHeader, ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TextUnformatted(sHunt.status);
            ImGui::SameLine();
            if (ImGui::SmallButton("Export hunt CSV")) {
                std::string path =
                    ExportDir() + "/hunt_scene" + std::to_string(sLastSceneNum) + "_" + TimeStamp() + ".csv";
                std::ofstream f(path);
                f << "distance,travel_yaw_hex,travel_deg,speed,offset,frames\n";
                for (const HuntHit& h : sHunt.hits) {
                    char row[160];
                    snprintf(row, sizeof(row), "%.0f,0x%04X,%.2f,%.2f,%.2f,%u\n", h.distance, (uint16_t)h.travelYaw,
                             (f32)h.travelYaw * 360.0f / 65536.0f, h.speed, h.off, h.frames);
                    f << row;
                }
                snprintf(sExportStatus, sizeof(sExportStatus), "Wrote %s", path.c_str());
            }
            if (ImGui::BeginTable("hunthits", 5,
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV,
                                  ImVec2(0, 150))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 50.0f);
                ImGui::TableSetupColumn("Travel", ImGuiTableColumnFlags_WidthFixed, 80.0f);
                ImGui::TableSetupColumn("Speed", ImGuiTableColumnFlags_WidthFixed, 60.0f);
                ImGui::TableSetupColumn("Offset", ImGuiTableColumnFlags_WidthFixed, 60.0f);
                ImGui::TableSetupColumn("Frames", ImGuiTableColumnFlags_WidthFixed, 60.0f);
                ImGui::TableHeadersRow();
                ImGuiListClipper clipper;
                clipper.Begin((int)sHunt.hits.size());
                while (clipper.Step()) {
                    for (int n = clipper.DisplayStart; n < clipper.DisplayEnd; n++) {
                        const HuntHit& h = sHunt.hits[n];
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        char label[32];
                        snprintf(label, sizeof(label), "%.0f##hunt%d", h.distance, n);
                        // Clicking re-runs that hit's pass (the heatmap holds one pass at a time)
                        // and selects its cell, ready for trajectory inspection / live verify.
                        if (ImGui::Selectable(label, false, ImGuiSelectableFlags_SpanAllColumns) && !sHunt.active &&
                            !sGhost.running && h.pass >= 0 && h.pass < (int)sHunt.passes.size()) {
                            Hunt_ApplyPass(sHunt.passes[h.pass]);
                            sSelYaw = h.i;
                            sSelSpeed = h.j;
                            Ghost_Start();
                        }
                        ImGui::TableNextColumn();
                        ImGui::Text("0x%04X", (uint16_t)h.travelYaw);
                        ImGui::TableNextColumn();
                        ImGui::Text("%.2f", h.speed);
                        ImGui::TableNextColumn();
                        ImGui::Text("%+.1f", h.off);
                        ImGui::TableNextColumn();
                        ImGui::Text("%u", h.frames);
                    }
                }
                ImGui::EndTable();
            }
            ImGui::TextDisabled("Click a row to re-run its pass (fills the heatmap) and select the cell.");
            ImGui::TreePop();
        }
    }

    DrawHeatmap(sGhostResults, sGhost.cfg.YawCount() ? sGhost.cfg : sCfg, sGhost.basePos, "ghostheat");
}

// ---------------------------------- Live tab ----------------------------------

static void DrawLiveTab() {
    ImGui::TextWrapped("Full-fidelity trials on the real Link: each cell reloads a base savestate, forces "
                       "position/yaw/speed, and runs the game for K frames. Slow but truthful - use it to "
                       "verify ghost hits. Keep the controller neutral while it runs.");
    ImGui::Separator();

    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Trial frames", &sLive.trialFrames, 2, 80);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0f);
    ImGui::SliderInt("Sustain speed frames", &sLive.sustainFrames, 0, 40);
    HelpTip("Re-forces yaw/speed for this many frames at trial start, emulating arriving with\n"
            "momentum. 0 = set once and let the action state take over immediately.");
    ImGui::Checkbox("Only cells the ghost sweep passed", &sLive.onlyGhostPass);
    HelpTip("The funnel: run the ghost sweep first, then verify only its successes live.\n"
            "Requires the same grid dimensions (don't change the grid in between).");
    ImGui::SameLine();
    ImGui::Checkbox("Restore base state when done", &sLive.restoreAtEnd);

    bool idle = (sLive.state == LiveState::Idle);
    if (idle) {
        if (ImGui::Button("Arm & run live sweep", ImVec2(180, 0))) {
            Live_Start();
        }
        HelpTip("Captures the base savestate from the CURRENT game state. Stand somewhere stable\n"
                "(ideally idle on flat ground) before arming.");
    } else {
        if (ImGui::Button("Abort", ImVec2(180, 0))) {
            Live_Abort("user");
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!idle || sSelYaw < 0 || sSelSpeed < 0 || !sLiveResults.Valid());
    if (ImGui::Button("Replay selected cell")) {
        if (SaveStates::Has(kLiveBaseSlot)) {
            sLive.replayIdx = sLiveResults.Index(sSelYaw, sSelSpeed, 0);
            sLive.state = LiveState::LoadReplay;
            if (SohSaveAnywhere::Macro_StepIsPaused()) {
                SohSaveAnywhere::Macro_StepResume();
            }
        }
    }
    HelpTip("Reloads the base state and runs the selected heatmap cell (offset index 0) once at\n"
            "normal speed so you can watch it. Pairs well with frame advance afterwards.");
    ImGui::EndDisabled();
    ImGui::TextUnformatted(sLiveStatus);

    size_t liveGreens = GhostGreenCount();
    if (sLive.state == LiveState::Idle && liveGreens > 0 && !sGhost.running) {
        if (ImGui::Button("Verify ghost greens live", ImVec2(200, 0))) {
            Live_StartFromGhost();
        }
        HelpTip("Same as the button on the Ghost tab: locks the live sweep to the ghost's exact\n"
                "grid and runs only the cells that ghost-clipped.");
    }

    DrawHeatmap(sLiveResults, sLive.cfg.YawCount() ? sLive.cfg : sCfg, sLive.basePos, "liveheat");
    ImGui::SameLine();
    if (ImGui::Button("Export CSV##live")) {
        ExportSweepCSV(sLiveResults, sLive.cfg, sLive.basePos, "live");
    }
}

// ---------------------------------- Telemetry tab ----------------------------------

static void DrawTelemetryTab() {
    ImGui::TextWrapped("Per-frame capture of Link's wall resolution from inside BgCheck_EntitySphVsWallImpl: "
                       "intended vs resolved displacement, the hit poly, and the penetration margin "
                       "(signed distance of the resolved center to the wall plane - below 0 means clipped).");
    ImGui::Separator();

    bool enabled = gClipLabWallTapEnabled != 0;
    if (ImGui::Checkbox("Capture enabled", &enabled)) {
        gClipLabWallTapEnabled = enabled ? 1 : 0;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Draw latest frame arrows", &sTelemetryDrawLive);
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        sTelemetry.clear();
        sSelTelemetry = -1;
    }
    ImGui::SameLine();
    if (ImGui::Button("Export CSV##telem")) {
        ExportTelemetryCSV();
    }

    ImGui::Checkbox("Auto-pause when margin below", &sTelemetryBreakEnabled);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::DragFloat("##breakmargin", &sTelemetryBreakMargin, 0.25f, -20.0f, 30.0f, "%.2f u");
    HelpTip("Freezes the game (frame stepper pause) the moment Link's resolved center gets closer\n"
            "to a wall plane than this. Catch near-clips red-handed, then frame-step and rewind.");

    if (gPlayState != nullptr) {
        Player* player = GET_PLAYER(gPlayState);
        ImGui::Separator();
        ImGui::Text("Live: speed %.2f (%.2f u/f)  yaw 0x%04X  wallYaw 0x%04X  touching: %s",
                    player->linearVelocity, player->linearVelocity * kSpeedToDisp,
                    (uint16_t)player->actor.shape.rot.y, (uint16_t)player->actor.wallYaw,
                    (player->actor.bgCheckFlags & 8) ? "yes" : "no");
        if (!sTelemetry.empty()) {
            const WallCheckSample& s = sTelemetry.back();
            ImGui::Text("Last wall check: %s  margin %.2f  (radius %.1f)", s.hit ? "HIT" : "free", s.margin,
                        s.radius);
        }
        if (sMark.valid) {
            ImGui::Text("Marked plane dist: %.2f", PlaneSignedDist(sMark, player->actor.world.pos));
        }
    }

    ImGui::Separator();
    if (ImGui::BeginTable("telem", 7,
                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV,
                          ImVec2(0, 240))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Frame", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Speed", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Intended", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Resolved", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Hit", ImGuiTableColumnFlags_WidthFixed, 40.0f);
        ImGui::TableSetupColumn("Margin", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("MarkDist", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin((int)sTelemetry.size());
        while (clipper.Step()) {
            for (int n = clipper.DisplayStart; n < clipper.DisplayEnd; n++) {
                // newest first
                int ri = (int)sTelemetry.size() - 1 - n;
                const WallCheckSample& s = sTelemetry[ri];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                char label[24];
                snprintf(label, sizeof(label), "%u##t%d", s.frame, n);
                if (ImGui::Selectable(label, sSelTelemetry == ri, ImGuiSelectableFlags_SpanAllColumns)) {
                    sSelTelemetry = (sSelTelemetry == ri) ? -1 : ri;
                }
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", s.speed);
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", DistXYZ(s.prev, s.next));
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", DistXYZ(s.prev, s.resolved));
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(s.hit ? "Y" : "-");
                ImGui::TableNextColumn();
                if (s.hit && s.margin < s.radius * 0.5f) {
                    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "%.2f", s.margin);
                } else {
                    ImGui::Text(s.hit ? "%.2f" : "-", s.margin);
                }
                ImGui::TableNextColumn();
                ImGui::Text("%.1f", s.markDist);
            }
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Select a row to draw its displacement arrows in-world (yellow = intended, green = "
                        "resolved, red = eaten by the wall).");
}

// ---------------------------------- Overlay tab ----------------------------------

static void DrawOverlayTab() {
    bool master = CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.OverlayEnabled"), 1);
    if (ImGui::Checkbox("Overlay enabled", &master)) {
        CVarSetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.OverlayEnabled"), master);
    }
    ImGui::SetNextItemWidth(200.0f);
    ImGui::SliderFloat("Draw distance", &sOv.drawDist, 200.0f, 8000.0f, "%.0f u");
    ImGui::SetNextItemWidth(200.0f);
    ImGui::SliderInt("Overlay opacity", &sOv.alpha, 30, 255);

    ImGui::Separator();
    ImGui::Checkbox("Seam map", &sOv.drawSeamMap);
    ImGui::SameLine();
    ImGui::Checkbox("Confirmed seams only", &sSeamCfg.confirmedOnly);
    ImGui::Checkbox("Marked wall", &sOv.drawMark);
    ImGui::SameLine();
    ImGui::Checkbox("Goal point", &sOv.drawGoal);
    ImGui::SameLine();
    ImGui::Checkbox("Base pose", &sOv.drawBase);
    ImGui::Checkbox("Telemetry arrows", &sOv.drawTelemetry);
    ImGui::SetNextItemWidth(220.0f);
    ImGui::Combo("Ghost trajectories", &sOv.trajMode, "None\0Successes\0Successes + selected cell\0");
    if (sOv.trajMode != 0) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderInt("max drawn", &sOv.maxTrajs, 8, (int)kMaxSuccessTrajs);
    }
    ImGui::Checkbox("Lookup-grid boundaries", &sOv.drawSubdiv);
    HelpTip("Draws the static collision subdivision planes near Link. The sphere-vs-static-wall\n"
            "check only consults the nearest cell, so walls hugging these planes are where the\n"
            "engine is most likely to miss collision (see the 'possible bug' note in z_bgcheck.c).");

    ImGui::Separator();
    ImGui::TextWrapped("Colors: open edge = orange, crack = red, T-junction = yellow, entity-ignored = purple, "
                       "degenerate = gray, leaks = magenta, marked wall = cyan, goal = green, success "
                       "trajectories = green, selected = yellow/white.");
}

} // namespace ClipLab

// ============================================================================================
// C hooks + window plumbing
// ============================================================================================

// extern "C" so the block-scope FrameInterpolation_RecordOpenChild declaration inside OPEN_DISPS
// gets C linkage and resolves against the C-linkage definition (same approach as DrawColViewer).
extern "C" void ClipLab_DrawOverlay(void) {
    using namespace ClipLab;
    if (gPlayState == nullptr || !CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.OverlayEnabled"), 1) ||
        !CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), 0)) {
        return;
    }

    ResetVec(sOpaDl);
    ResetVec(sXluDl);
    size_t vtxCapacity = ResetVec(sVtxDl);

    BuildOverlay();

    // Same settle trick as colViewer: pushing vertices can reallocate sVtxDl, invalidating the
    // pointers already baked into the display list. Rebuild once with the grown capacity.
    if (sVtxDl.size() > vtxCapacity) {
        ResetVec(sOpaDl);
        ResetVec(sXluDl);
        vtxCapacity = ResetVec(sVtxDl);
        BuildOverlay();
    }
    if (sVtxDl.size() > vtxCapacity) {
        return;
    }

    OPEN_DISPS(gPlayState->state.gfxCtx);
    sOpaDl.push_back(gsSPEndDisplayList());
    gSPDisplayList(POLY_OPA_DISP++, sOpaDl.data());
    sXluDl.push_back(gsSPEndDisplayList());
    gSPDisplayList(POLY_XLU_DISP++, sXluDl.data());
    CLOSE_DISPS(gPlayState->state.gfxCtx);
}

extern "C" void ClipLab_PostFrame(void) {
    using namespace ClipLab;
    if (!CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), 0)) {
        return;
    }
    if (gPlayState == nullptr) {
        return;
    }
    CheckSceneGeneration();
    if (sSeamScanRequested) {
        sSeamScanRequested = false;
        SeamMap_Scan();
        if (sQuickTestPhase == 1) {
            sQuickTestPhase = 2; // scan ran; kick the hunt once the engines are idle
        }
    }
    SeamMap_VerifyService();
    // Quick-test chain: start the area hunt the frame after the scan (don't wait for full
    // verification -- the battery tests every in-range seam regardless; verification only refines
    // the "Fits" column and prioritization, which catch up in the background).
    if (sQuickTestPhase == 2 && !sAuto.active && !sHunt.active && !sGhost.running) {
        sQuickTestPhase = 0;
        AutoHunt_Start();
    }
    Ghost_Service();
    Hunt_Service();     // advances multi-pass hunts when the current ghost pass finishes
    AutoHunt_Service(); // chains per-seam batteries across the whole scene (after Hunt_Service so
                        // it sees the just-finished verdict)
    Calib_Service();    // chains the calibration battery across known spots
    Live_Service();
}

extern "C" void ClipLab_OnEntityWallCheck(Actor* actor, Vec3f* posPrev, Vec3f* posNext, Vec3f* posResult, f32 radius,
                                          f32 checkHeight, s32 result, CollisionPoly* poly, s32 bgId) {
    using namespace ClipLab;
    if (actor == NULL || actor->id != ACTOR_PLAYER || gPlayState == nullptr) {
        return;
    }
    Player* player = (Player*)actor;

    WallCheckSample s{};
    s.frame = gPlayState->gameplayFrames;
    s.prev = *posPrev;
    s.next = *posNext;
    s.resolved = *posResult;
    s.radius = radius;
    s.checkHeight = checkHeight;
    s.speed = player->linearVelocity;
    s.yaw = player->actor.shape.rot.y;
    s.wallYaw = player->actor.wallYaw;
    s.bgId = bgId;
    s.hit = result ? 1 : 0;
    s.margin = 1000.0f;
    if (result && poly != NULL) {
        CollisionContext* colCtx = &gPlayState->colCtx;
        Vec3s* vtxList = (bgId == BGCHECK_SCENE) ? colCtx->colHeader->vtxList : colCtx->dyna.vtxList;
        s.polyV[0] = Vec3sToF(vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)]);
        s.polyV[1] = Vec3sToF(vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)]);
        s.polyV[2] = Vec3sToF(vtxList[COLPOLY_VTX_INDEX(poly->vIC)]);
        s.polyN = { COLPOLY_GET_NORMAL(poly->normal.x), COLPOLY_GET_NORMAL(poly->normal.y),
                    COLPOLY_GET_NORMAL(poly->normal.z) };
        s.polyDist = (f32)poly->dist;
        s.margin = VecDot(s.polyN, s.resolved) + s.polyDist;
    }
    s.markDist = sMark.valid ? PlaneSignedDist(sMark, s.resolved) : 0.0f;

    if (sTelemetry.size() >= kTelemetryRing) {
        sTelemetry.pop_front();
        if (sSelTelemetry > 0) {
            sSelTelemetry--;
        } else if (sSelTelemetry == 0) {
            sSelTelemetry = -1;
        }
    }
    sTelemetry.push_back(s);

    if (sTelemetryBreakEnabled && s.hit && s.margin < sTelemetryBreakMargin &&
        !SohSaveAnywhere::Macro_StepIsPaused()) {
        SohSaveAnywhere::Macro_StepTogglePause();
    }
}

void ClipLabWindow::InitElement() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayDrawEnd>(ClipLab_DrawOverlay);
    ClipLab::Calib_Load(); // restore the persisted ground-truth calibration set
}

void ClipLabWindow::DrawElement() {
    using namespace ClipLab;

    bool enabled = CVarGetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), 0);
    if (ImGui::Checkbox("Clip Lab enabled", &enabled)) {
        CVarSetInteger(CVAR_DEVELOPER_TOOLS("ClipLab.Enabled"), enabled);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("scene %d | %s%s", sLastSceneNum, sGhost.running ? "ghost " : "",
                        sLive.state != LiveState::Idle ? "live " : "");
    if (!enabled) {
        ImGui::TextWrapped("Enable to activate the engines (gap scans, probes, sweeps, telemetry capture).");
        return;
    }
    if (gPlayState == nullptr) {
        ImGui::TextWrapped("Load a scene to use Clip Lab.");
        return;
    }

    // ---- The easy path: walk up to a spot, press one button, watch clippable seams glow green ----
    ImGui::Separator();
    bool busy = ClipLab::sQuickTestPhase != 0 || ClipLab::sAuto.active || ClipLab::sHunt.active ||
                ClipLab::sGhost.running;
    ImGui::BeginDisabled(busy);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.45f, 0.25f, 1.0f));
    if (ImGui::Button("TEST AREA AROUND LINK", ImVec2(240, 0))) {
        ClipLab::sAuto.limitToDistance = true;
        ClipLab::sSeamScanRequested = true; // rescan, then the PostFrame chain auto-hunts in range
        ClipLab::sQuickTestPhase = 1;
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.0f);
    ImGui::SliderFloat("Radius", &ClipLab::sAuto.maxDist, 100.0f, 3000.0f, "%.0f u");
    HelpTip("The one-press flow: rescans seams, then batteries every seam within the radius of "
            "Link's CURRENT spot. Clippable ones light up brightest-green in the world (and show "
            "in the Seam Map table). Walk somewhere, press, look around. Everything below is the "
            "manual/advanced version of this.");
    if (busy) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "%s",
                           ClipLab::sQuickTestPhase ? "scanning..." : ClipLab::sAuto.status);
    } else if (ClipLab::sAuto.status[0] != '\0') {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", ClipLab::sAuto.status);
    }

    ImGui::Separator();
    DrawTargetsStrip();
    ImGui::Separator();

    if (ImGui::BeginTabBar("cliplabtabs")) {
        if (ImGui::BeginTabItem("Seam Map")) {
            DrawSeamMapTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Ghost Sweep")) {
            DrawGhostTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Live Sweep")) {
            DrawLiveTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Telemetry")) {
            DrawTelemetryTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Calibration")) {
            DrawCalibTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Overlay")) {
            DrawOverlayTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    if (sExportStatus[0] != '\0') {
        ImGui::Separator();
        ImGui::TextWrapped("%s", sExportStatus);
    }
}
