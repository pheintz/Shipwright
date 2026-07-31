#include "groundClip.h"
#include "soh/SohGui/UIWidgets.hpp"
#include "soh/SohGui/SohGui.hpp"
#include "soh/Enhancements/game-interactor/GameInteractor.h"

#include <vector>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>

extern "C" {
#include <z64.h>
#include "variables.h"
#include "functions.h"
#include "macros.h"
#include "soh/cvar_prefixes.h"
extern PlayState* gPlayState;
// The game's resting-floor-Y function (z_bgcheck.c): computes yIntersect at (x,z) and returns
// true when (x,z) lies inside the triangle. Using the game's own function keeps us faithful.
s32 CollisionPoly_CheckYIntersect(CollisionPoly* poly, Vec3s* vtxList, f32 x, f32 z, f32* yIntersect, f32 chkDist);
// The two engine functions the per-spot validator drives, exactly as Actor_UpdateBgCheckInfo does:
// the wall check (with floors folded in when speed > radius) and the floor-stick raycast.
s32 BgCheck_EntitySphVsWall3(CollisionContext* colCtx, Vec3f* posResult, Vec3f* posNext, Vec3f* posPrev, f32 radius,
                             CollisionPoly** outPoly, s32* outBgId, Actor* actor, f32 checkHeight);
f32 BgCheck_EntityRaycastFloor3(CollisionContext* colCtx, CollisionPoly** outPoly, s32* outBgId, Vec3f* pos);
}

// SOH [GroundClipFinder]
//
// Highlights positions on floor/slope polys where OoT's floating-point plane-distance test
// misfires -- the precision flaw behind height/ground clips. The whole tool routes through one
// quantity, computed with the ENGINE'S OWN arithmetic (identical expression + COLPOLY_NORMAL_FRAC
// + s16 normal/dist as CollisionPoly_LineVsPoly at z_bgcheck.c:400):
//
//     residual(p) = (poly->normal.x*p.x + poly->normal.y*p.y + poly->normal.z*p.z)*FRAC + poly->dist
//
// On the surface this is mathematically 0. Where float32 rounding makes it land < 0, a point
// resting there is misclassified as BELOW the floor -> the line check's same-sign early-return
// fires -> the floor fails to catch a downward crossing -> ground clip. We evaluate it at the
// resting Y the game itself computes (CollisionPoly_CheckYIntersect) and highlight the negatives.
//
// Faithful to THIS build by construction: same compiler, same SSE single-precision, same FRAC.
// (Note: the IS_ZERO snap-to-0 guard that neutralizes this is #if'd to Switch/WiiU only, so the
// flaw -- and this tool's findings -- are live on PC SoH and absent on those consoles.)

namespace GroundClip {

static void HelpTip(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", text);
    }
}

// Engine-truth residual: character-for-character the planeDistA expression the game executes.
static f32 PlaneResidual(const CollisionPoly* poly, const Vec3f& p) {
    return (poly->normal.x * p.x + poly->normal.y * p.y + poly->normal.z * p.z) * COLPOLY_NORMAL_FRAC + poly->dist;
}

// A floor/slope poly to scan, with the (world-space) vtx list it indexes into.
struct FloorPoly {
    CollisionPoly* poly;
    Vec3s* vtxList;
};

struct ScanConfig {
    bool includeDyna = true;
    f32 minNormalY = 0.5f;  // floors + slopes: unit ny above this is "standable" (45 deg = 0.707)
    f32 sampleSpacing = 12.0f; // grid step (units) across a slope poly's footprint
    int maxSamplesPerPoly = 80;
    int polysPerFrame = 150;   // budget the scan across frames
    bool autoScan = true;
};

static ScanConfig sCfg;

// Results.
struct ClipTri {
    Vec3f v[3];
    f32 residual;
};
static std::vector<ClipTri> sFlatClipTris;          // whole flat floors at a clip height (#1)
static std::vector<std::pair<Vec3f, f32>> sClipPts; // clippable sample points on slopes (#2): pos, residual

// Scan state (budgeted).
static std::vector<FloorPoly> sWork;
static size_t sCursor = 0;
static bool sScanning = false;
static bool sScanRequested = false;
static int sFlatScanned = 0, sSlopeSamples = 0;
static int sCappedSlopes = 0; // slopes whose grid hit maxSamplesPerPoly -- coverage gaps live there
static char sStatus[200] = "No scan yet.";

// Scene-generation guard.
static s16 sLastScene = -1;
static void* sLastCol = nullptr;

static Vec3f V3(const Vec3s& v) {
    return { (f32)v.x, (f32)v.y, (f32)v.z };
}

static void CollectFloors() {
    sWork.clear();
    CollisionContext* colCtx = &gPlayState->colCtx;
    CollisionHeader* col = colCtx->colHeader;
    for (int i = 0; i < col->numPolygons; i++) {
        CollisionPoly* p = &col->polyList[i];
        if (COLPOLY_GET_NORMAL(p->normal.y) > sCfg.minNormalY) {
            sWork.push_back({ p, col->vtxList });
        }
    }
    if (!sCfg.includeDyna) {
        return;
    }
    for (int b = 0; b < BG_ACTOR_MAX; b++) {
        if (!(colCtx->dyna.bgActorFlags[b] & 1)) {
            continue;
        }
        SSList* fl = &colCtx->dyna.bgActors[b].dynaLookup.floor;
        if (fl->head == 0xFFFF) { // SS_NULL
            continue;
        }
        SSNode* node = &colCtx->dyna.polyNodes.tbl[fl->head];
        while (true) {
            CollisionPoly* p = &colCtx->dyna.polyList[node->polyId];
            if (COLPOLY_GET_NORMAL(p->normal.y) > sCfg.minNormalY) {
                sWork.push_back({ p, colCtx->dyna.vtxList }); // dyna vtxList is world-space
            }
            if (node->next == 0xFFFF) {
                break;
            }
            node = &colCtx->dyna.polyNodes.tbl[node->next];
        }
    }
}

// ---- Horizontal slope-clip support: find the wall a slope meets, test squeezing past it --------

static f32 Dist3(const Vec3f& a, const Vec3f& b) {
    f32 dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

// Closest distance from point p to triangle abc (Ericson, Real-Time Collision Detection). Used to
// (a) pick the wall poly nearest Link's spot and (b) reject "walked around the corner" crossings by
// requiring the plane-crossing point to land within the wall's actual footprint.
static f32 PointTriDist3D(const Vec3f& p, const Vec3f& a, const Vec3f& b, const Vec3f& c) {
    Vec3f ab = { b.x - a.x, b.y - a.y, b.z - a.z };
    Vec3f ac = { c.x - a.x, c.y - a.y, c.z - a.z };
    Vec3f ap = { p.x - a.x, p.y - a.y, p.z - a.z };
    f32 d1 = ab.x * ap.x + ab.y * ap.y + ab.z * ap.z;
    f32 d2 = ac.x * ap.x + ac.y * ap.y + ac.z * ap.z;
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return Dist3(p, a);
    }
    Vec3f bp = { p.x - b.x, p.y - b.y, p.z - b.z };
    f32 d3 = ab.x * bp.x + ab.y * bp.y + ab.z * bp.z;
    f32 d4 = ac.x * bp.x + ac.y * bp.y + ac.z * bp.z;
    if (d3 >= 0.0f && d4 <= d3) {
        return Dist3(p, b);
    }
    f32 vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        f32 v = d1 / (d1 - d3);
        return Dist3(p, { a.x + ab.x * v, a.y + ab.y * v, a.z + ab.z * v });
    }
    Vec3f cp = { p.x - c.x, p.y - c.y, p.z - c.z };
    f32 d5 = ab.x * cp.x + ab.y * cp.y + ab.z * cp.z;
    f32 d6 = ac.x * cp.x + ac.y * cp.y + ac.z * cp.z;
    if (d6 >= 0.0f && d5 <= d6) {
        return Dist3(p, c);
    }
    f32 vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        f32 w = d2 / (d2 - d6);
        return Dist3(p, { a.x + ac.x * w, a.y + ac.y * w, a.z + ac.z * w });
    }
    f32 va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        f32 w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return Dist3(p, { b.x + (c.x - b.x) * w, b.y + (c.y - b.y) * w, b.z + (c.z - b.z) * w });
    }
    f32 denom = 1.0f / (va + vb + vc);
    f32 v = vb * denom, w = vc * denom;
    return Dist3(p, { a.x + ab.x * v + ac.x * w, a.y + ab.y * v + ac.y * w, a.z + ab.z * v + ac.z * w });
}

// The wall a slope runs into. The clip squeezes Link between the (quantized) floor and this wall's
// (quantized) plane through the sub-radius gap the axis-aligned sphere passes can't close.
struct JunctionWall {
    bool valid = false;
    CollisionPoly* poly = nullptr;
    Vec3s* vtxList = nullptr;
    Vec3f v[3] = {};
    f32 insideSign = 1.0f; // sign of the wall's plane function on Link's (in-bounds) side
    f32 dist3D = 0.0f;     // how far the wall sits from the spot (closest triangle distance)
};

// Nearest wall poly (|ny| <= 0.5) to `from`, across scene + active dyna walls, within searchR.
static JunctionWall FindJunctionWall(const Vec3f& from, f32 searchR) {
    JunctionWall best;
    f32 bestD = searchR;
    if (gPlayState == nullptr || gPlayState->colCtx.colHeader == nullptr) {
        return best;
    }
    CollisionContext* colCtx = &gPlayState->colCtx;
    auto consider = [&](CollisionPoly* p, Vec3s* vtx) {
        if (fabsf(COLPOLY_GET_NORMAL(p->normal.y)) > 0.5f) {
            return; // floor/ceiling, not a wall
        }
        Vec3f a = V3(vtx[COLPOLY_VTX_INDEX(p->flags_vIA)]);
        Vec3f b = V3(vtx[COLPOLY_VTX_INDEX(p->flags_vIB)]);
        Vec3f c = V3(vtx[p->vIC]);
        f32 d = PointTriDist3D(from, a, b, c);
        if (d < bestD) {
            bestD = d;
            best.valid = true;
            best.poly = p;
            best.vtxList = vtx;
            best.v[0] = a;
            best.v[1] = b;
            best.v[2] = c;
            best.dist3D = d;
        }
    };
    CollisionHeader* col = colCtx->colHeader;
    for (int i = 0; i < col->numPolygons; i++) {
        consider(&col->polyList[i], col->vtxList);
    }
    for (int b = 0; b < BG_ACTOR_MAX; b++) {
        if (!(colCtx->dyna.bgActorFlags[b] & 1)) {
            continue;
        }
        SSList* wl = &colCtx->dyna.bgActors[b].dynaLookup.wall;
        if (wl->head == 0xFFFF) {
            continue;
        }
        SSNode* node = &colCtx->dyna.polyNodes.tbl[wl->head];
        while (true) {
            consider(&colCtx->dyna.polyList[node->polyId], colCtx->dyna.vtxList);
            if (node->next == 0xFFFF) {
                break;
            }
            node = &colCtx->dyna.polyNodes.tbl[node->next];
        }
    }
    if (best.valid) {
        best.insideSign = (PlaneResidual(best.poly, from) >= 0.0f) ? 1.0f : -1.0f;
    }
    return best;
}

// The static-wall sphere pass's own gating (BgCheck_SphVsStaticWall z_bgcheck.c:722,803): the Z-pass
// skips a wall when |nz|/xz < 0.4, the X-pass when |nx|/xz < 0.4. A wall guarded by only ONE pass is
// half-blind; a ratio sitting just over 0.4 (<= ~0.55) has the widest catch window in that pass, so
// it's the most prone to a sphere-pass miss.
static void WallAxisGuard(const CollisionPoly* poly, bool& xPass, bool& zPass, bool& weak) {
    f32 nx = COLPOLY_GET_NORMAL(poly->normal.x);
    f32 nz = COLPOLY_GET_NORMAL(poly->normal.z);
    f32 xz = sqrtf(nx * nx + nz * nz);
    f32 rx = (xz > 0.001f) ? fabsf(nx) / xz : 0.0f;
    f32 rz = (xz > 0.001f) ? fabsf(nz) / xz : 0.0f;
    xPass = rx >= 0.4f;
    zPass = rz >= 0.4f;
    weak = (rx >= 0.4f && rx <= 0.55f) || (rz >= 0.4f && rz <= 0.55f);
}

static void Scan_Begin() {
    sFlatClipTris.clear();
    sClipPts.clear();
    sCursor = 0;
    sFlatScanned = 0;
    sSlopeSamples = 0;
    sCappedSlopes = 0;
    if (gPlayState == nullptr || gPlayState->colCtx.colHeader == nullptr) {
        snprintf(sStatus, sizeof(sStatus), "No scene loaded.");
        sScanning = false;
        return;
    }
    CollectFloors();
    sScanning = !sWork.empty();
    snprintf(sStatus, sizeof(sStatus), "Scanning %zu floor/slope polys...", sWork.size());
}

static void Scan_Service() {
    if (!sScanning || gPlayState == nullptr) {
        return;
    }
    int budget = sCfg.polysPerFrame;
    while (budget-- > 0 && sCursor < sWork.size()) {
        FloorPoly& fp = sWork[sCursor++];
        CollisionPoly* poly = fp.poly;
        Vec3f a = V3(fp.vtxList[COLPOLY_VTX_INDEX(poly->flags_vIA)]);
        Vec3f b = V3(fp.vtxList[COLPOLY_VTX_INDEX(poly->flags_vIB)]);
        Vec3f c = V3(fp.vtxList[poly->vIC]);

        // #1 fast path: a TRUE flat floor (s16 ny == 32767) has a uniform residual across its
        // whole footprint, so one eval decides the entire poly.
        if (poly->normal.y == (s16)SHT_MAX) {
            sFlatScanned++;
            Vec3f centroid = { (a.x + b.x + c.x) / 3.0f, (a.y + b.y + c.y) / 3.0f, (a.z + b.z + c.z) / 3.0f };
            f32 r = PlaneResidual(poly, centroid);
            if (r < 0.0f) {
                sFlatClipTris.push_back({ { a, b, c }, r });
            }
            continue;
        }

        // #2 slopes / non-flat: residual varies with the (x,z) footprint (catastrophic
        // cancellation grows with vertex magnitude), so sample the triangle's interior.
        f32 xMin = std::min({ a.x, b.x, c.x }), xMax = std::max({ a.x, b.x, c.x });
        f32 zMin = std::min({ a.z, b.z, c.z }), zMax = std::max({ a.z, b.z, c.z });
        f32 step = std::max(2.0f, sCfg.sampleSpacing);
        int taken = 0;
        bool capped = false;
        for (f32 x = xMin; x <= xMax && taken < sCfg.maxSamplesPerPoly; x += step) {
            for (f32 z = zMin; z <= zMax && taken < sCfg.maxSamplesPerPoly; z += step) {
                f32 yInt;
                // Resting Y exactly as the game's floor raycast computes it; false if (x,z) is
                // outside the triangle.
                if (!CollisionPoly_CheckYIntersect(poly, fp.vtxList, x, z, &yInt, 0.0f)) {
                    continue;
                }
                sSlopeSamples++;
                taken++;
                Vec3f p = { x, yInt, z };
                f32 r = PlaneResidual(poly, p);
                if (r < 0.0f && sClipPts.size() < 60000) {
                    sClipPts.push_back({ p, r });
                }
            }
        }
        capped = (taken >= sCfg.maxSamplesPerPoly);
        if (capped) {
            sCappedSlopes++;
        }
    }
    if (sCursor >= sWork.size()) {
        sScanning = false;
        char capNote[56] = "";
        if (sCappedSlopes > 0) {
            snprintf(capNote, sizeof(capNote), "; %d slopes sample-capped (coverage gaps)", sCappedSlopes);
        }
        snprintf(sStatus, sizeof(sStatus), "%zu flat-floor clip polys, %zu slope clip points (%d flat, %d samples%s).",
                 sFlatClipTris.size(), sClipPts.size(), sFlatScanned, sSlopeSamples, capNote);
    } else {
        snprintf(sStatus, sizeof(sStatus), "Scanning %zu/%zu polys... (%zu flat, %zu pts)", sCursor, sWork.size(),
                 sFlatClipTris.size(), sClipPts.size());
    }
}

// Returns true on a real scene change (not the first load), so PostFrame can drop pointers into the
// old scene's collision tables. (The wall/launch statics are declared further down, hence the split.)
static bool CheckSceneGen() {
    if (gPlayState == nullptr) {
        return false;
    }
    if (gPlayState->sceneNum != sLastScene || (void*)gPlayState->colCtx.colHeader != sLastCol) {
        bool changed = (sLastScene != -1);
        sLastScene = gPlayState->sceneNum;
        sLastCol = (void*)gPlayState->colCtx.colHeader;
        if (changed) {
            sFlatClipTris.clear();
            sClipPts.clear();
            sWork.clear();
            sScanning = false;
            sCursor = 0;
        }
        if (sCfg.autoScan) {
            sScanRequested = true;
        }
        return changed;
    }
    return false;
}

// Launch state declared here (ahead of the validator) so Validate can prefill it.
struct LaunchState {
    bool active = false;
    int framesLeft = 0;  // frames still FORCING the velocity (in the player-move hook)
    int settleLeft = 0;  // frames to let physics resolve before judging the result
    int sustain = 4;
    s16 yaw = 0;
    f32 speed = 18.0f;
    f32 vy = -15.0f;
    bool placeAtSpot = true;
    Vec3f spot = { 0, 0, 0 };
    bool haveSpot = false;
    // Clip confirmation against the exact poly Link launched from (engine-truth, footprint-aware):
    // a real ground clip means he ends up BELOW this poly's plane while his XZ is still inside it
    // (floor over his head). A bare Y-drop -- the old test -- also fires when he just slides off the
    // poly's edge and falls, which is the source of the false "CLIPPED" reports.
    CollisionPoly* startPoly = nullptr;
    Vec3s* startVtx = nullptr;
    f32 startFloorY = 0.0f;
    bool startValid = false;  // a floor poly was positively identified under the launch point
    bool clipped = false;     // went below startPoly while inside its footprint
    f32 deepestBelow = 0.0f;  // furthest he got below the start plane, inside the footprint
    // Horizontal (slope-clip) mode: confirm Link crossed to the OOB side of a marked junction wall
    // (instead of the vertical "below the start floor" test). Set by the slope-clip validator/launch.
    bool horizontal = false;
    bool wallValid = false;
    CollisionPoly* wallPoly = nullptr;
    Vec3f wallV[3] = {};
    f32 wallInsideSign = 1.0f;
    f32 wallFootMargin = 12.0f;
    bool crossedWall = false;
    f32 deepestOut = 0.0f; // furthest behind the wall plane reached, inside its footprint
    char status[240] = "";
};
static LaunchState sLaunch;

// ============================================================================================
// Per-spot validator: sweep (yaw x speed x vy) at the spot under Link and run the REAL two-stage
// resolution on each -- BgCheck_EntitySphVsWall3 (floors fold in when speed>radius), then the
// floor-stick raycast -- to find which inputs actually end with Link below the floor. Reports the
// valid window and the easiest combo. The collision half is exact (engine functions); whether the
// player state machine can PRODUCE a given (yaw,speed,vy) is mapped to tech afterward, not modeled.
// ============================================================================================

struct ValidateConfig {
    int yawSteps = 36;       // 10-degree resolution around the circle
    f32 spdMin = 6.0f, spdMax = 54.0f, spdStep = 3.0f;
    f32 vyMin = -2.0f, vyMax = -40.0f, vyStep = -2.0f; // downward sweep
    int comboBudget = 2500;  // candidates per frame
};
static ValidateConfig sVCfg;

struct ValidateState {
    bool active = false;
    Vec3f posA;
    CollisionPoly* floor = nullptr;
    f32 radius = 18.0f, checkHeight = 26.0f, restY = 0.0f;
    int nYaw = 0, nSpd = 0, nVy = 0;
    long total = 0, cursor = 0;
    int defeated = 0; // wall check let the descent through (the validated sign-flip core)
    int clips = 0;    // ALSO survived the same-frame floor snap-back (endpoint column escaped the floor)
    f32 bestSpeed = 1e9f, bestVy = 0.0f; // best over DEFEATED (fallback when nothing survives)
    s16 bestYaw = 0;
    f32 survSpeed = 1e9f, survVy = 0.0f; // best over SURVIVED (the headline: a clip that sticks)
    s16 survYaw = 0;
    int survYi = -1;
    f32 minAbsVy = 1e9f;
    // What the UI/prefill/Orient use: the survived best when any exist, else the defeated best.
    s16 headYaw = 0;
    f32 headSpeed = 18.0f, headVy = -15.0f;
    std::vector<uint8_t> yawHit;  // per-yaw "any line-test defeat at this direction"
    std::vector<uint8_t> yawSurv; // per-yaw "any SURVIVING clip at this direction"
    // XZ distance from the spot to this floor poly's footprint boundary along each yaw step.
    // dist/1.5 is the min speed to EXIT the poly in one frame -- necessary (not sufficient: the
    // next column's floor decides) to beat func_8002E2AC's same-frame snap-up.
    std::vector<f32> yawEdgeDist;
    Vec3s* floorVtx = nullptr;
    char status[420] = "No validation yet.";
};
static ValidateState sVal;

static int VSpdCount() {
    return std::max(1, (int)floorf((sVCfg.spdMax - sVCfg.spdMin) / std::max(0.1f, sVCfg.spdStep)) + 1);
}
static int VVyCount() {
    return std::max(1, (int)floorf((sVCfg.vyMin - sVCfg.vyMax) / std::max(0.1f, -sVCfg.vyStep)) + 1);
}

// XZ distance from p (inside the triangle) along direction (dx,dz) to the triangle's boundary;
// < 0 when p is outside or the direction never crosses an edge (degenerate). Standard 2D
// ray-vs-segment over the three edges, minimum positive hit.
static f32 RayTriExitDistXZ(const Vec3f& p, f32 dx, f32 dz, const Vec3f v[3]) {
    auto cross2 = [](f32 ux, f32 uz, f32 vx, f32 vz) { return ux * vz - uz * vx; };
    f32 best = -1.0f;
    for (int e = 0; e < 3; e++) {
        const Vec3f& a = v[e];
        const Vec3f& b = v[(e + 1) % 3];
        f32 ex = b.x - a.x, ez = b.z - a.z;
        f32 den = cross2(dx, dz, ex, ez);
        if (fabsf(den) < 1e-6f) {
            continue; // parallel to this edge
        }
        f32 apx = a.x - p.x, apz = a.z - p.z;
        f32 t = cross2(apx, apz, ex, ez) / den; // distance along the ray
        f32 u = cross2(apx, apz, dx, dz) / den; // position along the edge
        if (t > 0.0f && u >= -0.001f && u <= 1.001f && (best < 0.0f || t < best)) {
            best = t;
        }
    }
    return best;
}

static void Validate_Start() {
    if (gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);
    if (player == nullptr || player->actor.floorPoly == nullptr) {
        snprintf(sVal.status, sizeof(sVal.status), "Stand on a floor poly first.");
        return;
    }
    sVal.floor = player->actor.floorPoly;
    sVal.restY = player->actor.floorHeight;
    sVal.posA = { player->actor.world.pos.x, sVal.restY, player->actor.world.pos.z };
    sVal.floorVtx = (player->actor.floorBgId == BGCHECK_SCENE) ? gPlayState->colCtx.colHeader->vtxList
                                                               : gPlayState->colCtx.dyna.vtxList;
    sLaunch.spot = sVal.posA; // remember the spot so Launch can place Link back on it
    sLaunch.haveSpot = true;
    sVal.radius = (player->ageProperties != nullptr) ? player->ageProperties->wallCheckRadius : 18.0f;
    sVal.checkHeight = 26.0f;

    f32 r0 = PlaneResidual(sVal.floor, sVal.posA);
    if (r0 >= 0.0f) {
        snprintf(sVal.status, sizeof(sVal.status),
                 "Residual here = %.8f >= 0: not a precision-clip spot (nothing to validate).", r0);
        sVal.active = false;
        return;
    }

    sVal.nYaw = std::max(4, sVCfg.yawSteps);
    sVal.nSpd = VSpdCount();
    sVal.nVy = VVyCount();
    sVal.total = (long)sVal.nYaw * sVal.nSpd * sVal.nVy;
    sVal.cursor = 0;
    sVal.defeated = 0;
    sVal.clips = 0;
    sVal.bestSpeed = 1e9f;
    sVal.survSpeed = 1e9f;
    sVal.survYi = -1;
    sVal.minAbsVy = 1e9f;
    sVal.yawHit.assign(sVal.nYaw, 0);
    sVal.yawSurv.assign(sVal.nYaw, 0);
    // Distance to this poly's footprint edge along every swept direction, computed once up front.
    sVal.yawEdgeDist.assign(sVal.nYaw, -1.0f);
    {
        Vec3f tv[3] = { V3(sVal.floorVtx[COLPOLY_VTX_INDEX(sVal.floor->flags_vIA)]),
                        V3(sVal.floorVtx[COLPOLY_VTX_INDEX(sVal.floor->flags_vIB)]),
                        V3(sVal.floorVtx[sVal.floor->vIC]) };
        for (int yi = 0; yi < sVal.nYaw; yi++) {
            s16 yaw = (s16)((int)((int64_t)yi * 65536 / sVal.nYaw));
            sVal.yawEdgeDist[yi] = RayTriExitDistXZ(sVal.posA, Math_SinS(yaw), Math_CosS(yaw), tv);
        }
    }
    sVal.active = true;
    snprintf(sVal.status, sizeof(sVal.status), "Validating %ld combos (residual %.8f)...", sVal.total, r0);
}

static void Validate_Service() {
    if (!sVal.active || gPlayState == nullptr) {
        return;
    }
    CollisionContext* colCtx = &gPlayState->colCtx;
    int budget = sVCfg.comboBudget;
    while (budget-- > 0 && sVal.cursor < sVal.total) {
        long c = sVal.cursor++;
        int yi = (int)(c / ((long)sVal.nSpd * sVal.nVy));
        int rem = (int)(c % ((long)sVal.nSpd * sVal.nVy));
        int si = rem / sVal.nVy;
        int vi = rem % sVal.nVy;
        s16 yaw = (s16)((int)((int64_t)yi * 65536 / sVal.nYaw));
        f32 speed = sVCfg.spdMin + si * sVCfg.spdStep;
        f32 vy = sVCfg.vyMin + vi * sVCfg.vyStep;

        Vec3f disp = { Math_SinS(yaw) * speed * 1.5f, vy * 1.5f, Math_CosS(yaw) * speed * 1.5f };
        Vec3f posB = { sVal.posA.x + disp.x, sVal.posA.y + disp.y, sVal.posA.z + disp.z };
        // CONTROL: the same input starting 1 unit ABOVE the plane, where the residual is firmly
        // positive so a NORMAL floor catches the descent. Comparing magic-vs-control isolates the
        // sign flip from the case where the wall check's branch simply never tests the floor (which
        // would otherwise read as a false "pass" for vy too shallow to arm the fast-fall branch).
        Vec3f ctlA = { sVal.posA.x, sVal.posA.y + 1.0f, sVal.posA.z };
        Vec3f ctlB = { ctlA.x + disp.x, ctlA.y + disp.y, ctlA.z + disp.z };

        Vec3f rM, rC;
        CollisionPoly* op = nullptr;
        s32 bg;
        BgCheck_EntitySphVsWall3(colCtx, &rM, &posB, &sVal.posA, sVal.radius, &op, &bg, NULL, sVal.checkHeight);
        BgCheck_EntitySphVsWall3(colCtx, &rC, &ctlB, &ctlA, sVal.radius, &op, &bg, NULL, sVal.checkHeight);
        bool caughtMagic = (rM.y - posB.y) > 1.0f;   // descent was corrected back up
        bool caughtControl = (rC.y - ctlB.y) > 1.0f; // normal floor catches here
        // Genuine push-through: the floor catches a normal (control) descent but NOT the magic one.
        bool defeated = !caughtMagic && caughtControl;
        Vec3f result = rM;
        if (!defeated) {
            continue;
        }
        sVal.defeated++;
        sVal.yawHit[yi] = 1;
        // "Easiest" tracked over the PUSH-THROUGH set (the headline metric): gentlest speed, then
        // gentlest |vy| (closest to the fast-fall cutoff). This is what prefills Orient/Launch, so
        // it must be a real combo -- not the 1e9 sentinel.
        if (speed < sVal.bestSpeed || (speed == sVal.bestSpeed && fabsf(vy) < fabsf(sVal.bestVy))) {
            sVal.bestSpeed = speed;
            sVal.bestVy = vy;
            sVal.bestYaw = yaw;
        }
        if (fabsf(vy) < sVal.minAbsVy) {
            sVal.minAbsVy = fabsf(vy);
        }
        // The survivability gate: same probe as func_8002E2AC (prevPos.y + 50 at the endpoint
        // column). If the floor found there is at/above the result, the floor pass snaps Link back
        // up THE SAME FRAME (z_actor.c:1649) and the defeat is undone. Only endpoints whose column
        // escaped the floor (past the footprint edge, over void/lower ground) are real clips.
        Vec3f probe = { result.x, sVal.posA.y + 50.0f, result.z };
        CollisionPoly* fop = nullptr;
        s32 fbg;
        f32 fh = BgCheck_EntityRaycastFloor3(colCtx, &fop, &fbg, &probe);
        if ((fh <= BGCHECK_Y_MIN) || (fh - result.y < -1.0f)) {
            sVal.clips++;
            sVal.yawSurv[yi] = 1;
            if (speed < sVal.survSpeed || (speed == sVal.survSpeed && fabsf(vy) < fabsf(sVal.survVy))) {
                sVal.survSpeed = speed;
                sVal.survVy = vy;
                sVal.survYaw = yaw;
                sVal.survYi = yi;
            }
        }
    }
    if (sVal.cursor >= sVal.total) {
        sVal.active = false;
        int yawBins = 0, survBins = 0;
        for (int i = 0; i < sVal.nYaw; i++) {
            yawBins += sVal.yawHit[i];
            survBins += sVal.yawSurv[i];
        }
        // Nearest footprint edge over all swept directions (for the "why nothing survives" hint).
        f32 minEdge = -1.0f;
        int minEdgeYi = -1;
        for (int i = 0; i < sVal.nYaw; i++) {
            if (sVal.yawEdgeDist[i] > 0.0f && (minEdge < 0.0f || sVal.yawEdgeDist[i] < minEdge)) {
                minEdge = sVal.yawEdgeDist[i];
                minEdgeYi = i;
            }
        }
        if (sVal.clips > 0) {
            // Headline = the easiest SURVIVING combo: it defeats the line test AND its endpoint
            // column escapes the floor, so the same-frame snap-back can't undo it.
            sVal.headYaw = sVal.survYaw;
            sVal.headSpeed = sVal.survSpeed;
            sVal.headVy = sVal.survVy;
            f32 edge = (sVal.survYi >= 0) ? sVal.yawEdgeDist[sVal.survYi] : -1.0f;
            sLaunch.yaw = sVal.headYaw;
            sLaunch.speed = sVal.headSpeed;
            sLaunch.vy = sVal.headVy;
            snprintf(sVal.status, sizeof(sVal.status),
                     "DEFEATS floor test: %d/%ld. SURVIVES the same-frame snap-back: %d (at %d/%d angles). Easiest "
                     "survivor: speed %.0f, vy %.0f, facing 0x%04X -- poly edge %.0f u that way (exit needs >= %.1f "
                     "speed). Gentlest |vy| %.0f.",
                     sVal.defeated, sVal.total, sVal.clips, survBins, sVal.nYaw, sVal.survSpeed, sVal.survVy,
                     (uint16_t)sVal.survYaw, edge, (edge > 0.0f) ? edge / 1.5f : 0.0f, sVal.minAbsVy);
        } else if (sVal.defeated > 0) {
            // Everything the rounding lets through gets snapped back up by the floor pass
            // (func_8002E2AC: floorHeight >= pos.y => pos.y = floorHeight) because the endpoint
            // never leaves this poly's footprint. Prefill the defeated best anyway for experiments.
            sVal.headYaw = sVal.bestYaw;
            sVal.headSpeed = sVal.bestSpeed;
            sVal.headVy = sVal.bestVy;
            sLaunch.yaw = sVal.headYaw;
            sLaunch.speed = sVal.headSpeed;
            sLaunch.vy = sVal.headVy;
            snprintf(sVal.status, sizeof(sVal.status),
                     "DEFEATS floor test: %d/%ld combos -- but NONE survive: every endpoint stays over this floor's "
                     "footprint, so the floor pass snaps Link back up the same frame. Nearest footprint edge: %.0f u "
                     "at facing 0x%04X (needs speed >= %.1f to exit in one frame). Re-validate nearer an edge with "
                     "lower ground/void beyond it. (Prefilled the defeated best for hand experiments.)",
                     sVal.defeated, sVal.total, minEdge,
                     (minEdgeYi >= 0) ? (uint16_t)(int)((int64_t)minEdgeYi * 65536 / sVal.nYaw) : 0,
                     (minEdge > 0.0f) ? minEdge / 1.5f : 0.0f);
        } else {
            snprintf(sVal.status, sizeof(sVal.status),
                     "NO PUSH-THROUGH: residual is negative here, but no (angle,speed,vy) in the sweep gets Link "
                     "through the floor. Make sure vy reaches the fast-fall cutoff (vy < ~-14 standing), or widen "
                     "the sweep.");
        }
    } else {
        snprintf(sVal.status, sizeof(sVal.status), "Validating %ld/%ld... (defeated %d, survived %d)", sVal.cursor,
                 sVal.total, sVal.defeated, sVal.clips);
    }
}

// ============================================================================================
// Launch: drive the REAL Link with a chosen (facing, horizontal speed, downward vy) so you watch
// the model actually clip. Places him on the spot, injects the velocity, and re-asserts it for a
// few frames (the action state otherwise decays it -- same "sustain" band-aid as the old live
// sweep). Most faithful when fed a validated combo; the sliders let you free-experiment too.
// ============================================================================================

static void Launch_Begin() {
    if (gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);
    if (player == nullptr) {
        return;
    }
    Vec3f from = (sLaunch.placeAtSpot && sLaunch.haveSpot) ? sLaunch.spot : player->actor.world.pos;
    if (sLaunch.placeAtSpot && sLaunch.haveSpot) {
        player->actor.world.pos = sLaunch.spot; // exact floorHeight => prevPos lands on the plane
        player->actor.prevPos = sLaunch.spot;
    }
    player->actor.shape.rot.y = sLaunch.yaw;
    player->actor.world.rot.y = sLaunch.yaw;
    player->yaw = sLaunch.yaw;

    // Identify the floor poly Link is launching from with the game's own downward raycast, so the
    // clip test can ask "is he UNDER this exact poly" instead of just "did his Y drop".
    CollisionContext* colCtx = &gPlayState->colCtx;
    Vec3f probe = { from.x, from.y + 50.0f, from.z };
    CollisionPoly* fp = nullptr;
    s32 fbg = BGCHECK_SCENE;
    f32 fy = BgCheck_EntityRaycastFloor3(colCtx, &fp, &fbg, &probe);
    sLaunch.startPoly = fp;
    sLaunch.startFloorY = fy;
    sLaunch.startVtx = (fbg == BGCHECK_SCENE) ? colCtx->colHeader->vtxList : colCtx->dyna.vtxList;
    sLaunch.startValid = (fp != nullptr && fy > BGCHECK_Y_MIN);
    sLaunch.clipped = false;
    sLaunch.deepestBelow = 0.0f;
    sLaunch.crossedWall = false;
    sLaunch.deepestOut = 0.0f;

    sLaunch.framesLeft = sLaunch.sustain; // the actual velocity forcing happens in the player-move hook
    sLaunch.settleLeft = 20;              // then let physics settle before judging
    sLaunch.active = true;
    snprintf(sLaunch.status, sizeof(sLaunch.status), "Launching: speed %.0f, vy %.0f, facing 0x%04X...",
             sLaunch.speed, sLaunch.vy, (uint16_t)sLaunch.yaw);
}

static void Launch_Service() {
    if (!sLaunch.active || gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);
    if (player == nullptr) {
        sLaunch.active = false;
        return;
    }

    // Horizontal (slope-clip) confirmation: did Link cross to the OOB side of the marked junction
    // wall while his crossing stayed within the wall's footprint? That's a squeeze-through, as
    // opposed to merely rounding the wall's end in open space (which also flips the infinite plane).
    if (sLaunch.horizontal && sLaunch.wallValid && sLaunch.wallPoly != nullptr) {
        Vec3f pos = player->actor.world.pos;
        f32 f = PlaneResidual(sLaunch.wallPoly, pos);
        if ((f >= 0.0f ? 1.0f : -1.0f) != sLaunch.wallInsideSign &&
            PointTriDist3D(pos, sLaunch.wallV[0], sLaunch.wallV[1], sLaunch.wallV[2]) <= sLaunch.wallFootMargin) {
            sLaunch.crossedWall = true;
            if (fabsf(f) > sLaunch.deepestOut) {
                sLaunch.deepestOut = fabsf(f);
            }
        }
    }

    // Footprint-aware clip confirmation, evaluated EVERY launched frame: is Link below the plane of
    // the poly he started on WHILE his XZ is still inside that poly? If so the floor is over his
    // head -- a real pass-through. CheckYIntersect returns false the moment he leaves the footprint,
    // so a slide off the edge (same Y-drop, no clip) is rejected instead of reported as CLIPPED.
    if (!sLaunch.horizontal && sLaunch.startValid && sLaunch.startPoly != nullptr) {
        f32 planeY;
        f32 x = player->actor.world.pos.x;
        f32 z = player->actor.world.pos.z;
        if (CollisionPoly_CheckYIntersect(sLaunch.startPoly, sLaunch.startVtx, x, z, &planeY, 1.0f)) {
            f32 below = planeY - player->actor.world.pos.y;
            if (below > 5.0f) {
                sLaunch.clipped = true;
                if (below > sLaunch.deepestBelow) {
                    sLaunch.deepestBelow = below;
                }
            }
        }
    }

    if (sLaunch.framesLeft > 0) {
        sLaunch.framesLeft--; // velocity is being forced this frame by GroundClip_OnPlayerMove
        return;
    }
    if (sLaunch.settleLeft > 0) {
        sLaunch.settleLeft--;
        return;
    }

    // Settled -- horizontal slope-clip verdict (marked-wall crossing).
    if (sLaunch.horizontal) {
        if (!sLaunch.wallValid) {
            snprintf(sLaunch.status, sizeof(sLaunch.status), "Can't verify: no junction wall was marked.");
        } else if (sLaunch.crossedWall) {
            snprintf(sLaunch.status, sizeof(sLaunch.status),
                     "CLIPPED THROUGH: crossed %.1f behind the junction wall, inside its footprint (Y now %.1f).",
                     sLaunch.deepestOut, player->actor.world.pos.y);
        } else {
            snprintf(sLaunch.status, sizeof(sLaunch.status),
                     "No clip: the wall held -- Link never crossed to its OOB side within the footprint.");
        }
        sLaunch.active = false;
        return;
    }

    // Settled -- report the footprint-confirmed verdict.
    if (!sLaunch.startValid) {
        snprintf(sLaunch.status, sizeof(sLaunch.status),
                 "Can't verify: no floor poly identified under the launch point.");
    } else if (sLaunch.clipped) {
        snprintf(sLaunch.status, sizeof(sLaunch.status),
                 "CLIPPED THROUGH: went %.0f below the start floor while inside its footprint (Y now %.1f). Note: "
                 "the engine re-zeroes vy on the clip frame, so the post-clip fall restarted from 0.",
                 sLaunch.deepestBelow, player->actor.world.pos.y);
    } else {
        f32 drop = sLaunch.startFloorY - player->actor.world.pos.y;
        snprintf(sLaunch.status, sizeof(sLaunch.status),
                 "No clip: never passed under the start poly (slid off the edge or stayed on top; net drop %.1f).",
                 drop);
    }
    sLaunch.active = false;
}

// ============================================================================================
// Horizontal slope-clip validator: at the spot under Link, find the wall his slope runs into, then
// sweep (yaw x speed) and slide a few frames through the REAL wall+floor resolution
// (BgCheck_EntitySphVsWall3 each frame, floor-stick between) to find inputs that squeeze him past
// the wall -- the slope clip (Jabu compass). Horizontal analogue of the vertical Validate, same
// engine-truth discipline. Prefills the launcher (in horizontal mode) with the easiest squeeze.
// ============================================================================================

struct SlopeValidateConfig {
    int yawSteps = 36;
    f32 spdMin = 2.0f, spdMax = 30.0f, spdStep = 2.0f;
    f32 vy = -1.0f;      // gentle downward so Link hugs the slope instead of launching off it
    int frames = 10;     // slide length per combo (the squeeze is a multi-frame grind)
    f32 searchR = 80.0f; // how far to look for the junction wall
    f32 footMargin = 12.0f;
    int comboBudget = 1200;
};
static SlopeValidateConfig sSCfg;

struct SlopeValidateState {
    bool active = false;
    Vec3f posA;
    JunctionWall wall;
    f32 radius = 18.0f, checkHeight = 26.0f;
    int nYaw = 0, nSpd = 0;
    long total = 0, cursor = 0;
    int clips = 0;
    f32 bestSpeed = 1e9f;
    s16 bestYaw = 0;
    std::vector<uint8_t> yawHit;
    char status[256] = "No slope-clip validation yet.";
};
static SlopeValidateState sSVal;
static JunctionWall sMarkedWall; // last wall the slope validator/launcher targeted (drawn in overlay)

static int SSpdCount() {
    return std::max(1, (int)floorf((sSCfg.spdMax - sSCfg.spdMin) / std::max(0.1f, sSCfg.spdStep)) + 1);
}

// Slide one combo `frames` frames; return true if Link crosses to the wall's OOB side inside its
// footprint. Mirrors a single Link move: wall resolution, then a floor-stick raycast to stay on the
// slope (no stick once he's through -> he keeps going, which is what we want to detect).
static bool SlopeSlide(CollisionContext* colCtx, s16 yaw, f32 speed, Vec3f& endPos) {
    Vec3f pos = sSVal.posA;
    f32 sn = Math_SinS(yaw), cs = Math_CosS(yaw);
    for (int f = 0; f < sSCfg.frames; f++) {
        Vec3f prev = pos;
        Vec3f next = { prev.x + sn * speed * 1.5f, prev.y + sSCfg.vy * 1.5f, prev.z + cs * speed * 1.5f };
        Vec3f result;
        CollisionPoly* op = nullptr;
        s32 bg;
        BgCheck_EntitySphVsWall3(colCtx, &result, &next, &prev, sSVal.radius, &op, &bg, NULL, sSVal.checkHeight);
        // Floor-stick exactly as func_8002E2AC (z_actor.c): probe from prevPos.y + 50 and snap up ONLY
        // when the floor is at or above the post-wall position (floorHeightDiff >= 0). When the floor is
        // below (he's airborne) or absent, leave his Y -- so once he squeezes through he keeps going
        // instead of being yanked down to some lower floor (which would mask the crossing).
        Vec3f probe = { result.x, prev.y + 50.0f, result.z };
        CollisionPoly* fop = nullptr;
        s32 fbg;
        f32 fy = BgCheck_EntityRaycastFloor3(colCtx, &fop, &fbg, &probe);
        if (fy > BGCHECK_Y_MIN && fy >= result.y) {
            result.y = fy;
        }
        // Crossing test against the marked wall plane, bounded to its footprint.
        f32 fp = PlaneResidual(sSVal.wall.poly, prev);
        f32 fc = PlaneResidual(sSVal.wall.poly, result);
        if ((fp >= 0.0f) != (fc >= 0.0f) && (fc >= 0.0f ? 1.0f : -1.0f) != sSVal.wall.insideSign) {
            f32 denom = fp - fc;
            f32 t = (fabsf(denom) < 1e-6f) ? 0.5f : fp / denom;
            Vec3f cp = { prev.x + (result.x - prev.x) * t, prev.y + (result.y - prev.y) * t,
                         prev.z + (result.z - prev.z) * t };
            if (PointTriDist3D(cp, sSVal.wall.v[0], sSVal.wall.v[1], sSVal.wall.v[2]) <= sSCfg.footMargin) {
                endPos = result;
                return true;
            }
        }
        pos = result;
    }
    endPos = pos;
    return false;
}

static void SlopeValidate_Start() {
    if (gPlayState == nullptr) {
        return;
    }
    Player* player = GET_PLAYER(gPlayState);
    if (player == nullptr || player->actor.floorPoly == nullptr) {
        snprintf(sSVal.status, sizeof(sSVal.status), "Stand on a floor/slope poly first.");
        return;
    }
    sSVal.posA = { player->actor.world.pos.x, player->actor.floorHeight, player->actor.world.pos.z };
    sSVal.radius = (player->ageProperties != nullptr) ? player->ageProperties->wallCheckRadius : 18.0f;
    sSVal.checkHeight = 26.0f;
    sSVal.wall = FindJunctionWall(sSVal.posA, sSCfg.searchR);
    if (!sSVal.wall.valid) {
        snprintf(sSVal.status, sizeof(sSVal.status),
                 "No wall within %.0f units of this spot -- stand next to the slope/wall junction.", sSCfg.searchR);
        sSVal.active = false;
        return;
    }
    sMarkedWall = sSVal.wall;
    sSVal.nYaw = std::max(4, sSCfg.yawSteps);
    sSVal.nSpd = SSpdCount();
    sSVal.total = (long)sSVal.nYaw * sSVal.nSpd;
    sSVal.cursor = 0;
    sSVal.clips = 0;
    sSVal.bestSpeed = 1e9f;
    sSVal.yawHit.assign(sSVal.nYaw, 0);
    sSVal.active = true;
    snprintf(sSVal.status, sizeof(sSVal.status), "Validating %ld combos against a wall %.0f units away...",
             sSVal.total, sSVal.wall.dist3D);
}

static void SlopeValidate_Service() {
    if (!sSVal.active || gPlayState == nullptr) {
        return;
    }
    CollisionContext* colCtx = &gPlayState->colCtx;
    int budget = sSCfg.comboBudget;
    while (budget-- > 0 && sSVal.cursor < sSVal.total) {
        long c = sSVal.cursor++;
        int yi = (int)(c / sSVal.nSpd);
        int si = (int)(c % sSVal.nSpd);
        s16 yaw = (s16)((int)((int64_t)yi * 65536 / sSVal.nYaw));
        f32 speed = sSCfg.spdMin + si * sSCfg.spdStep;
        Vec3f endPos;
        if (SlopeSlide(colCtx, yaw, speed, endPos)) {
            sSVal.clips++;
            sSVal.yawHit[yi] = 1;
            if (speed < sSVal.bestSpeed) {
                sSVal.bestSpeed = speed;
                sSVal.bestYaw = yaw;
            }
        }
    }
    if (sSVal.cursor >= sSVal.total) {
        sSVal.active = false;
        int yawBins = 0;
        for (uint8_t h : sSVal.yawHit) {
            yawBins += h;
        }
        if (sSVal.clips > 0) {
            sLaunch.yaw = sSVal.bestYaw;
            sLaunch.speed = sSVal.bestSpeed;
            sLaunch.vy = sSCfg.vy;
            snprintf(sSVal.status, sizeof(sSVal.status),
                     "SQUEEZES THROUGH: %d/%ld combos. Easiest: speed %.0f, facing 0x%04X (works at %d/%d angles). "
                     "Use 'Launch slope clip' to watch it.",
                     sSVal.clips, sSVal.total, sSVal.bestSpeed, (uint16_t)sSVal.bestYaw, yawBins, sSVal.nYaw);
        } else {
            bool xPass, zPass, weak;
            WallAxisGuard(sSVal.wall.poly, xPass, zPass, weak);
            snprintf(sSVal.status, sizeof(sSVal.status),
                     "NO SQUEEZE: no (angle,speed) gets Link past this wall (guard %s%s%s%s). Try standing closer to "
                     "the junction, widen the speed range, or raise the slide frames.",
                     xPass ? "X" : "", (xPass && zPass) ? "+" : "", zPass ? "Z" : "", weak ? " weak" : "");
        }
    } else {
        snprintf(sSVal.status, sizeof(sSVal.status), "Validating %ld/%ld... (%d squeeze)", sSVal.cursor, sSVal.total,
                 sSVal.clips);
    }
}

// ============================================================================================
// In-world overlay (colViewer-style display-list injection)
// ============================================================================================

#define G_CC_PRIMITIVE_ENVA 0, 0, 0, PRIMITIVE, 0, 0, 0, ENVIRONMENT
#define qs105(n) ((int16_t)((n)*0x0020))
#define gdSPDefVtxN(x, y, z, s, t, nx, ny, nz, ca)                                            \
    {                                                                                         \
        .n = {.ob = { x, y, z }, .tc = { qs105(s), qs105(t) }, .n = { nx, ny, nz }, .a = ca } \
    }

static std::vector<Gfx> sXluDl;
static std::vector<Vtx> sVtxDl;

struct OverlayConfig {
    bool enabled = true;
    bool drawFlat = true;
    bool drawPoints = true;
    bool drawWall = true; // highlight the slope-clip junction wall the validator/launcher targeted
    f32 drawDist = 2500.0f;
    int alpha = 140;
    f32 pointSize = 4.0f;
};
static OverlayConfig sOv;

static short ClampS16(f32 v) {
    return (short)std::clamp(v, -32000.0f, 32000.0f);
}
static void PushVtx(const Vec3f& p) {
    sVtxDl.push_back(gdSPDefVtxN(ClampS16(p.x), ClampS16(p.y), ClampS16(p.z), 0, 0, 0, 127, 0, 0xFF));
}
static void SetPrim(uint8_t r, uint8_t g, uint8_t b) {
    sXluDl.push_back(gsDPSetPrimColor(0, 0, r, g, b, 255));
}
static void PushTri(const Vec3f& a, const Vec3f& b, const Vec3f& c) {
    PushVtx(a);
    PushVtx(b);
    PushVtx(c);
    sXluDl.push_back(gsSPVertex((uintptr_t)&sVtxDl.at(sVtxDl.size() - 3), 3, 0));
    sXluDl.push_back(gsSP1Triangle(0, 1, 2, 0));
}
static void PushOcta(const Vec3f& p, f32 r) {
    Vec3f v0 = { p.x, p.y + r, p.z }, v1 = { p.x + r, p.y, p.z }, v2 = { p.x, p.y, p.z + r };
    Vec3f v3 = { p.x - r, p.y, p.z }, v4 = { p.x, p.y, p.z - r }, v5 = { p.x, p.y - r, p.z };
    PushVtx(v0);
    PushVtx(v1);
    PushVtx(v2);
    PushVtx(v3);
    PushVtx(v4);
    PushVtx(v5);
    sXluDl.push_back(gsSPVertex((uintptr_t)&sVtxDl.at(sVtxDl.size() - 6), 6, 0));
    sXluDl.push_back(gsSP2Triangles(0, 1, 2, 0, 0, 2, 3, 0));
    sXluDl.push_back(gsSP2Triangles(0, 3, 4, 0, 0, 4, 1, 0));
    sXluDl.push_back(gsSP2Triangles(5, 2, 1, 0, 5, 3, 2, 0));
    sXluDl.push_back(gsSP2Triangles(5, 4, 3, 0, 5, 1, 4, 0));
}

static void InitGfx() {
    uint32_t rm = Z_CMP | IM_RD | CVG_DST_FULL | FORCE_BL | ZMODE_XLU;
    uint32_t blc1 = GBL_c1(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA);
    uint32_t blc2 = GBL_c2(G_BL_CLR_IN, G_BL_A_IN, G_BL_CLR_MEM, G_BL_1MA);
    sXluDl.push_back(gsSPTexture(0, 0, 0, G_TX_RENDERTILE, G_OFF));
    sXluDl.push_back(gsDPSetCycleType(G_CYC_1CYCLE));
    sXluDl.push_back(gsDPSetRenderMode(rm | blc1, rm | blc2));
    sXluDl.push_back(gsDPSetCombineMode(G_CC_PRIMITIVE_ENVA, G_CC_PRIMITIVE_ENVA));
    sXluDl.push_back(gsSPLoadGeometryMode(G_ZBUFFER)); // no culling: see floors from underneath too
    sXluDl.push_back(gsDPSetEnvColor(0xFF, 0xFF, 0xFF, (uint8_t)sOv.alpha));
}

// deeper-negative residual -> hotter color (toward white-hot); shallow -> deep red
static void ResidualColor(f32 r, uint8_t& cr, uint8_t& cg, uint8_t& cb) {
    f32 t = std::clamp(fabsf(r) / 0.0006f, 0.0f, 1.0f); // ~max single-poly residual in low octaves
    cr = 255;
    cg = (uint8_t)(40 + 180 * t);
    cb = (uint8_t)(20 + 120 * t);
}

static void BuildOverlay() {
    Player* player = (gPlayState != nullptr) ? GET_PLAYER(gPlayState) : nullptr;
    Vec3f eye = (player != nullptr) ? player->actor.world.pos : Vec3f{ 0, 0, 0 };
    // NB: name this 'inRange', not 'near' -- <windows.h> #defines `near` to nothing.
    auto inRange = [&](const Vec3f& p) {
        f32 dx = p.x - eye.x, dz = p.z - eye.z;
        return (dx * dx + dz * dz) <= sOv.drawDist * sOv.drawDist;
    };

    InitGfx();
    sXluDl.push_back(gsSPMatrix(&gMtxClear, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH));

    if (sOv.drawFlat) {
        for (const ClipTri& t : sFlatClipTris) {
            if (!inRange(t.v[0])) {
                continue;
            }
            uint8_t cr, cg, cb;
            ResidualColor(t.residual, cr, cg, cb);
            SetPrim(cr, cg, cb);
            PushTri(t.v[0], t.v[1], t.v[2]);
        }
    }
    if (sOv.drawPoints) {
        int drawn = 0;
        for (const auto& pr : sClipPts) {
            if (drawn >= 40000 || !inRange(pr.first)) {
                continue;
            }
            uint8_t cr, cg, cb;
            ResidualColor(pr.second, cr, cg, cb);
            SetPrim(cr, cg, cb);
            PushOcta(pr.first, sOv.pointSize);
            drawn++;
        }
    }
    // The slope-clip junction wall (blue), so you can see which wall the validator/launcher targets.
    if (sOv.drawWall && sMarkedWall.valid && inRange(sMarkedWall.v[0])) {
        SetPrim(60, 160, 255);
        PushTri(sMarkedWall.v[0], sMarkedWall.v[1], sMarkedWall.v[2]);
    }
}

} // namespace GroundClip

// extern "C" so the block-scope FrameInterpolation decl inside OPEN_DISPS gets C linkage.
extern "C" void GroundClip_DrawOverlay(void) {
    using namespace GroundClip;
    if (gPlayState == nullptr || !sOv.enabled || !CVarGetInteger(CVAR_DEVELOPER_TOOLS("GroundClip.Enabled"), 0)) {
        return;
    }
    size_t oldV = sVtxDl.size();
    sXluDl.clear();
    sVtxDl.clear();
    sVtxDl.reserve(oldV + oldV / 4 + 64);
    size_t cap = sVtxDl.capacity();
    BuildOverlay();
    if (sVtxDl.size() > cap) { // reallocated mid-build -> rebuild once with the grown capacity
        sXluDl.clear();
        sVtxDl.clear();
        sVtxDl.reserve(sVtxDl.size() + 64);
        cap = sVtxDl.capacity();
        BuildOverlay();
        if (sVtxDl.size() > cap) {
            return;
        }
    }
    OPEN_DISPS(gPlayState->state.gfxCtx);
    sXluDl.push_back(gsSPEndDisplayList());
    gSPDisplayList(POLY_XLU_DISP++, sXluDl.data());
    CLOSE_DISPS(gPlayState->state.gfxCtx);
}

// SOH [GroundClipFinder] called from z_player.c right before Actor_UpdatePos -- the action func has
// already run, so the velocity we set here is the one the position integration actually uses (and
// nothing overwrites it before that). THIS is what makes Link descend through the floor instead of
// the grounded action func zeroing the downward velocity and leaving only a sideways slide.
extern "C" void GroundClip_OnPlayerMove(Actor* actor) {
    using namespace GroundClip;
    if (!sLaunch.active || sLaunch.framesLeft <= 0 || actor == NULL) {
        return;
    }
    actor->velocity.x = sLaunch.speed * Math_SinS(sLaunch.yaw);
    actor->velocity.z = sLaunch.speed * Math_CosS(sLaunch.yaw);
    actor->velocity.y = sLaunch.vy; // forced descent the integration will apply
    // Vertical clip: un-ground so nothing re-zeroes the downward velocity. Horizontal slope clip:
    // stay grounded so the real floor-stick keeps Link on the slope as he grinds into the wall.
    if (!sLaunch.horizontal) {
        actor->bgCheckFlags &= ~1;
    }
}

extern "C" void GroundClip_PostFrame(void) {
    using namespace GroundClip;
    if (!CVarGetInteger(CVAR_DEVELOPER_TOOLS("GroundClip.Enabled"), 0) || gPlayState == nullptr) {
        return;
    }
    if (CheckSceneGen()) {
        // Drop wall/poly pointers into the old scene's collision tables before they go stale.
        sMarkedWall.valid = false;
        sSVal.active = false;
        sSVal.wall.valid = false;
        sLaunch.active = false;
        sLaunch.wallValid = false;
        sLaunch.wallPoly = nullptr;
    }
    if (sScanRequested) {
        sScanRequested = false;
        Scan_Begin();
    }
    Scan_Service();
    Validate_Service();
    SlopeValidate_Service();
    Launch_Service();
}

void GroundClipWindow::InitElement() {
    GameInteractor::Instance->RegisterGameHook<GameInteractor::OnPlayDrawEnd>(GroundClip_DrawOverlay);
}

void GroundClipWindow::DrawElement() {
    using namespace GroundClip;
    bool enabled = CVarGetInteger(CVAR_DEVELOPER_TOOLS("GroundClip.Enabled"), 0);
    if (ImGui::Checkbox("Ground Clip Finder enabled", &enabled)) {
        CVarSetInteger(CVAR_DEVELOPER_TOOLS("GroundClip.Enabled"), enabled);
    }
    if (!enabled) {
        ImGui::TextWrapped("Finds spots for the VERTICAL ground clip (flat AND sloped ground): you carry high "
                           "down+horizontal velocity and the float32 plane-distance test reads both your current and "
                           "next position as just below the floor, so you pass through it. Highlights where that "
                           "sign-flip is present, using the engine's own arithmetic (exact for this build).\n\n"
                           "Also includes the HORIZONTAL slope clip (squeeze through a slope/wall gap, e.g. Jabu "
                           "compass) -- a separate per-spot validator/launcher under the live readout.");
        return;
    }
    if (gPlayState == nullptr) {
        ImGui::TextWrapped("Load a scene.");
        return;
    }

    if (ImGui::Button("Scan scene", ImVec2(130, 0))) {
        sScanRequested = true;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Auto-scan on scene load", &sCfg.autoScan);
    ImGui::TextUnformatted(sStatus);

    if (ImGui::TreeNodeEx("Scan options", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Include dyna (moving) floors", &sCfg.includeDyna);
        ImGui::SetNextItemWidth(180.0f);
        ImGui::SliderFloat("Min normal.y", &sCfg.minNormalY, 0.1f, 1.0f, "%.2f");
        ImGui::SameLine();
        ImGui::TextDisabled("(lower = steeper slopes)");
        ImGui::SetNextItemWidth(180.0f);
        ImGui::SliderFloat("Slope sample spacing", &sCfg.sampleSpacing, 2.0f, 40.0f, "%.0f u");
        ImGui::SetNextItemWidth(180.0f);
        ImGui::SliderInt("Max samples / slope poly", &sCfg.maxSamplesPerPoly, 8, 400);
        ImGui::SetNextItemWidth(180.0f);
        ImGui::SliderInt("Polys / frame", &sCfg.polysPerFrame, 20, 1000);
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Overlay", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Show overlay", &sOv.enabled);
        ImGui::SameLine();
        ImGui::Checkbox("Flat-floor fills", &sOv.drawFlat);
        ImGui::SameLine();
        ImGui::Checkbox("Slope points", &sOv.drawPoints);
        ImGui::SameLine();
        ImGui::Checkbox("Junction wall", &sOv.drawWall);
        HelpTip("'Slope points' are sloped-GROUND-clip spots (vertical pass-through at specific coordinates), not "
                "the horizontal slope clip. Flat-floor fills mark whole flat polys whose height flips the sign. "
                "'Junction wall' (blue) is the wall the slope-clip validator/launcher last targeted.");
        ImGui::SetNextItemWidth(200.0f);
        ImGui::SliderFloat("Draw distance", &sOv.drawDist, 300.0f, 8000.0f, "%.0f u");
        ImGui::SetNextItemWidth(160.0f);
        ImGui::SliderInt("Opacity", &sOv.alpha, 40, 255);
        ImGui::SetNextItemWidth(160.0f);
        ImGui::SliderFloat("Point size", &sOv.pointSize, 1.0f, 12.0f, "%.1f");
        ImGui::TextDisabled("Color: deep red = shallow clip residual, hot/white = deep negative (wider clip window).");
        ImGui::TreePop();
    }

    // #3 live readout: is the spot Link is standing on a clip spot?
    ImGui::Separator();
    Player* player = GET_PLAYER(gPlayState);
    if (player != nullptr && player->actor.floorPoly != nullptr) {
        CollisionPoly* fp = player->actor.floorPoly;
        f32 r = PlaneResidual(fp, player->actor.world.pos);
        f32 ny = COLPOLY_GET_NORMAL(fp->normal.y);
        bool flat = (fp->normal.y == (s16)SHT_MAX);
        ImGui::Text("Under Link: floor Y %.2f  normal.y %d (%.3f)  dist %d  [%s]", player->actor.floorHeight,
                    fp->normal.y, ny, fp->dist, flat ? "flat floor" : "slope");
        if (r < 0.0f) {
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "residual = %.8f  < 0  => sign-flip present here", r);
            // Tighten the headline by reachability: a negative residual is necessary but not
            // sufficient. Flat floors need a vy you can't make while grounded; slopes are the
            // practical sloped-ground-clip case.
            if (flat) {
                ImGui::TextDisabled("Flat floor: flaw is real, but a flat ground clip needs vy < -14 WHILE prevPos\n"
                                    "rests on the plane -- not producible standing here. Takes a setup that injects\n"
                                    "downward speed (backflip/hover onto the spot, knockback, megaflip). Rarely walk-up.");
            } else {
                ImGui::TextDisabled("Slope: the practical sloped-ground-clip case -- reachable if you carry vy < -14\n"
                                    "along the surface. Only specific coordinates on a slope flip, and this is one.");
            }
        } else {
            ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.6f, 1.0f), "residual = %.8f  >= 0  (no sign flip here)", r);
        }
        ImGui::TextDisabled("residual = the exact planeDistA the line check computes for Link's position on this floor.");
        // Velocity thresholds (engine-derived for this build; checkHeight 26, displacement = vy*1.5).
        ImGui::TextDisabled("Thresholds (vy = velocity.y, as in the sliders below): floor catch arms at vy <= -14.0\n"
                            "( (5-26)/1.5 ) -- below this the floor enters the line test the rounding can defeat.\n"
                            "Wall pop-back clears at vy <= -17.33 ( -26/1.5 ). In-game locked-vy reads ~1 gentler\n"
                            "(~-13.66 floor / ~-16.33 wall) because the gravity tick is applied after you read it.\n"
                            "Post-clip: the frame the floor reads >11 below, the engine un-grounds and ZEROES vy\n"
                            "(func_8002E234, flag 0x10) -- the fall restarts from 0. Ending within 11 u under the\n"
                            "floor even keeps you 'grounded' beneath it.");

        // Per-spot validator: sweep angle/speed/vy and run the real wall+floor resolution.
        ImGui::BeginDisabled(sVal.active);
        if (ImGui::Button("Validate spot under Link", ImVec2(200, 0))) {
            Validate_Start();
        }
        ImGui::EndDisabled();
        HelpTip("Sweeps yaw x speed x downward-vy at this exact spot and runs the REAL two-stage resolution "
                "(BgCheck_EntitySphVsWall3, then the floor-stick raycast) on each. Two tiers: DEFEATED = the "
                "line test misses; SURVIVED = the endpoint column ALSO escapes this floor, so the same-frame "
                "floor snap-back can't undo it -- only survivors are real clips, and the headline/prefill uses "
                "the easiest one. The collision result is exact; whether a tech can produce that (angle,speed,vy) "
                "is on you (map it: |vy|>=~13 + speed>=~12 is megaflip/jumpslash/knockback territory, not a walk).");
        if (sVal.active || sVal.status[0] != '\0') {
            ImGui::TextWrapped("%s", sVal.status);
        }
        // Orient Link to the headline facing (easiest SURVIVOR when any; else defeated best).
        if (sVal.defeated > 0 && !sVal.active) {
            char ob[72];
            snprintf(ob, sizeof(ob), "Orient Link to easiest facing (0x%04X, %.1f deg)", (uint16_t)sVal.headYaw,
                     (f32)sVal.headYaw * 360.0f / 65536.0f);
            if (ImGui::Button(ob)) {
                player->actor.shape.rot.y = sVal.headYaw;
                player->actor.world.rot.y = sVal.headYaw;
                player->yaw = sVal.headYaw;
            }
            HelpTip("Turns Link to face the headline direction from the last Validate -- the easiest combo that "
                    "SURVIVES the same-frame floor snap-back (or the easiest line-test defeat if nothing survived). "
                    "Rotation only -- no velocity injected (that's what Launch does).");
        }
        if (ImGui::TreeNode("Validate sweep range")) {
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderInt("Yaw steps", &sVCfg.yawSteps, 8, 72);
            float spd[3] = { sVCfg.spdMin, sVCfg.spdMax, sVCfg.spdStep };
            ImGui::SetNextItemWidth(240.0f);
            if (ImGui::DragFloat3("Speed min/max/step", spd, 0.5f, 1.0f, 127.0f, "%.0f")) {
                sVCfg.spdMin = spd[0];
                sVCfg.spdMax = std::max(spd[0], spd[1]);
                sVCfg.spdStep = std::max(0.5f, spd[2]);
            }
            float vyr[3] = { sVCfg.vyMin, sVCfg.vyMax, sVCfg.vyStep };
            ImGui::SetNextItemWidth(240.0f);
            if (ImGui::DragFloat3("vy near/far/step (down)", vyr, 0.5f, -127.0f, 0.0f, "%.0f")) {
                sVCfg.vyMin = vyr[0];
                sVCfg.vyMax = std::min(vyr[0], vyr[1]);
                sVCfg.vyStep = std::min(-0.5f, vyr[2]);
            }
            ImGui::TreePop();
        }

        // ---- Horizontal slope clip: squeeze past the wall a slope runs into (Jabu compass) ----
        ImGui::Separator();
        ImGui::TextDisabled("Slope clip (horizontal) -- squeeze between a slope and the wall it meets:");

        // Live per-spot clip intel for the nearest wall -- the escape conditions read straight off
        // BgCheck_SphVsStaticWall, no sweep needed. Walk around and watch these change.
        {
            Vec3f spot = { player->actor.world.pos.x, player->actor.floorHeight, player->actor.world.pos.z };
            JunctionWall jw = FindJunctionWall(spot, sSCfg.searchR);
            if (jw.valid) {
                f32 pd = fabsf(PlaneResidual(jw.poly, spot)); // perpendicular distance to the wall plane
                f32 radius = (player->ageProperties != nullptr) ? player->ageProperties->wallCheckRadius : 18.0f;
                bool xPass, zPass, weak;
                WallAxisGuard(jw.poly, xPass, zPass, weak);
                f32 wallMinY = std::min({ jw.v[0].y, jw.v[1].y, jw.v[2].y });
                f32 sphereY = player->actor.floorHeight + 26.0f; // y-cull compares sphere center (y+checkHeight)
                ImGui::Text("Nearest wall: %.0f u | guard %s%s%s%s | perp %.1f / radius %.0f", jw.dist3D,
                            xPass ? "X" : "", (xPass && zPass) ? "+" : "", zPass ? "Z" : "",
                            weak ? " (weak)" : "", pd, radius);
                if (pd >= radius) {
                    ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.6f, 1.0f),
                                       "  perp >= radius: outside the suction zone -- this wall won't pop you here.");
                }
                if (sphereY < wallMinY) {
                    ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.6f, 1.0f),
                                       "  Y-CULL: sphere top %.0f below wall base %.0f -- wall skipped (free pass).",
                                       sphereY, wallMinY);
                }
                HelpTip("Read straight off BgCheck_SphVsStaticWall's escape gates: (1) perp distance >= radius (18) "
                        "skips the wall; (2) sphere center (floor+26) below the wall's lowest vertex y-culls it; (3) a "
                        "wall guarded by only ONE axis pass (|nx|/xz or |nz|/xz < 0.4) is half-blind, widest catch "
                        "window when that ratio is just over 0.4 ('weak'). The targeted wall draws blue in the overlay.");
            } else {
                ImGui::TextDisabled("No wall within %.0f u (raise 'Wall search radius' in the sweep range).",
                                    sSCfg.searchR);
            }
        }

        ImGui::BeginDisabled(sSVal.active);
        if (ImGui::Button("Validate slope clip under Link", ImVec2(230, 0))) {
            SlopeValidate_Start();
        }
        ImGui::EndDisabled();
        HelpTip("Finds the nearest wall to this spot, then sweeps yaw x speed and slides Link a few frames through the "
                "REAL wall+floor resolution each combo, flagging the ones that squeeze him to the wall's OOB side "
                "inside its footprint. This is the Jabu-compass mechanism: a slope's quantized plane leaves a "
                "sub-radius gap at the wall that the axis-aligned sphere passes can't close. Horizontal movement, "
                "vy near 0. The targeted wall is drawn blue in the overlay.");
        if (sSVal.active || sSVal.status[0] != '\0') {
            ImGui::TextWrapped("%s", sSVal.status);
        }
        if (sSVal.clips > 0 && !sSVal.active) {
            char ob[80];
            snprintf(ob, sizeof(ob), "Orient to easiest squeeze (0x%04X)##slope", (uint16_t)sSVal.bestYaw);
            if (ImGui::Button(ob)) {
                player->actor.shape.rot.y = sSVal.bestYaw;
                player->actor.world.rot.y = sSVal.bestYaw;
                player->yaw = sSVal.bestYaw;
            }
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.4f, 0.5f, 1.0f));
            if (ImGui::Button("Launch slope clip##slope")) {
                sLaunch.horizontal = true;
                sLaunch.wallValid = sMarkedWall.valid;
                sLaunch.wallPoly = sMarkedWall.poly;
                sLaunch.wallV[0] = sMarkedWall.v[0];
                sLaunch.wallV[1] = sMarkedWall.v[1];
                sLaunch.wallV[2] = sMarkedWall.v[2];
                sLaunch.wallInsideSign = sMarkedWall.insideSign;
                sLaunch.wallFootMargin = sSCfg.footMargin;
                sLaunch.haveSpot = true;
                sLaunch.spot = sSVal.posA;
                Launch_Begin();
            }
            ImGui::PopStyleColor();
            HelpTip("Drives the real Link horizontally at the easiest validated squeeze and confirms he crossed to the "
                    "OOB side of the junction wall. Uses the speed/vy/facing below, prefilled by Validate.");
        }
        if (ImGui::TreeNode("Slope-clip sweep range")) {
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderInt("Yaw steps##slope", &sSCfg.yawSteps, 8, 72);
            float spd[3] = { sSCfg.spdMin, sSCfg.spdMax, sSCfg.spdStep };
            ImGui::SetNextItemWidth(240.0f);
            if (ImGui::DragFloat3("Speed min/max/step##slope", spd, 0.5f, 0.5f, 60.0f, "%.0f")) {
                sSCfg.spdMin = spd[0];
                sSCfg.spdMax = std::max(spd[0], spd[1]);
                sSCfg.spdStep = std::max(0.5f, spd[2]);
            }
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderFloat("Down vy##slope", &sSCfg.vy, -8.0f, 0.0f, "%.1f");
            ImGui::SameLine();
            ImGui::TextDisabled("(near 0 = pure horizontal)");
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderInt("Slide frames##slope", &sSCfg.frames, 2, 30);
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderFloat("Wall search radius##slope", &sSCfg.searchR, 20.0f, 300.0f, "%.0f u");
            ImGui::SetNextItemWidth(160.0f);
            ImGui::SliderFloat("Footprint margin##slope", &sSCfg.footMargin, 1.0f, 30.0f, "%.0f u");
            ImGui::TreePop();
        }

        // ---- Launch: actually drive Link and watch the model clip ----
        ImGui::Separator();
        ImGui::TextDisabled("Launch -- drive the real Link at a chosen velocity and watch it clip:");
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.4f, 0.5f, 1.0f));
        if (ImGui::Button("Launch on Link", ImVec2(150, 0))) {
            sLaunch.horizontal = false; // vertical clip: descend through the floor
            sLaunch.haveSpot = true;
            sLaunch.spot = { player->actor.world.pos.x, player->actor.floorHeight, player->actor.world.pos.z };
            Launch_Begin();
        }
        ImGui::PopStyleColor();
        HelpTip("Places Link on this spot and injects the velocity below, re-asserting it for the sustain frames so "
                "the action state doesn't decay it. Watch him pass through. 'Validate' prefills these with the "
                "easiest clipping combo; or set them by hand to experiment.");
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            sLaunch.active = false;
        }
        ImGui::SameLine();
        ImGui::Checkbox("Place at spot first", &sLaunch.placeAtSpot);

        f32 spd1 = sLaunch.speed, vy1 = sLaunch.vy;
        uint16_t yaw1 = (uint16_t)sLaunch.yaw;
        ImGui::SetNextItemWidth(150.0f);
        if (ImGui::DragFloat("Horizontal speed", &spd1, 0.5f, 0.0f, 127.0f, "%.1f")) {
            sLaunch.speed = spd1;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(150.0f);
        if (ImGui::DragFloat("Down vy", &vy1, 0.5f, -127.0f, 0.0f, "%.1f")) {
            sLaunch.vy = vy1;
        }
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputScalar("Facing", ImGuiDataType_U16, &yaw1, nullptr, nullptr, "%04X",
                               ImGuiInputTextFlags_CharsHexadecimal)) {
            sLaunch.yaw = (s16)yaw1;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("face = Link")) {
            sLaunch.yaw = player->actor.shape.rot.y;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::SliderInt("Sustain frames", &sLaunch.sustain, 1, 20);
        if (sLaunch.status[0] != '\0') {
            ImGui::TextDisabled("%s%s", sLaunch.status, sLaunch.active ? "  [running]" : "");
        }
    } else {
        ImGui::TextDisabled("Link is not on a floor poly right now.");
    }
}
