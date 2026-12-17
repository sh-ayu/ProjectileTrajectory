// ProjectileTrajectory core implementation (game-independent).

#include "core/pearl_sim.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace pearl {

bool isEnderPearlItem(std::string_view typeName) noexcept {
    if (typeName == "minecraft:ender_pearl" || typeName == "ender_pearl") return true;
    // Differently-namespaced "ender_pearl" (tolerated, not expected).
    constexpr std::string_view suffix = ":ender_pearl";
    return typeName.size() > suffix.size()
        && typeName.substr(typeName.size() - suffix.size()) == suffix;
}

bool isBowItem(std::string_view typeName) noexcept {
    if (typeName == "minecraft:bow" || typeName == "bow") return true;
    // Differently-namespaced "bow" (tolerated, not expected).
    constexpr std::string_view suffix = ":bow";
    return typeName.size() > suffix.size()
        && typeName.substr(typeName.size() - suffix.size()) == suffix;
}

bool isTridentItem(std::string_view typeName) noexcept {
    if (typeName == "minecraft:trident" || typeName == "trident") return true;
    constexpr std::string_view suffix = ":trident";
    return typeName.size() > suffix.size()
        && typeName.substr(typeName.size() - suffix.size()) == suffix;
}

SimResult simulateTridentTrajectory(
    Vec3                 start,
    Vec3                 velocity,
    TridentConfig const& cfg,
    SegmentHitFn const&  segmentHit,
    LiquidCheckFn const& isInLiquid
) {
    ArrowConfig arrow;
    arrow.gravity     = cfg.gravity;
    arrow.basePower   = cfg.basePower;
    arrow.airDrag     = cfg.airDrag;
    arrow.liquidDrag  = cfg.liquidDrag;
    arrow.eyeOffsetY  = cfg.eyeOffsetY;
    arrow.maxTicks    = cfg.maxTicks;
    arrow.maxDistance = cfg.maxDistance;
    arrow.minY        = cfg.minY;
    return simulateArrowTrajectory(start, velocity, arrow, segmentHit, isInLiquid);
}

double parseFovDegrees(
    std::vector<std::pair<std::string, std::string>> const& savedProperties,
    double fallback
) noexcept {
    for (auto const& kv : savedProperties) {
        try {
            size_t used = 0;
            double v    = std::stod(kv.second, &used);
            if (used == 0 || !std::isfinite(v)) continue;
            if (v >= kMinSaneFovY && v <= kMaxSaneFovY) return v;
        } catch (...) {
            continue;
        }
    }
    return fallback;
}

SimResult simulateTrajectory(Vec3 start, Vec3 velocity, SimConfig const& cfg, SegmentHitFn const& segmentHit) {
    SimResult out;
    if (cfg.maxTicks > 0) {
        out.points.reserve(static_cast<size_t>(cfg.maxTicks) + 1);
    }
    out.points.push_back(start);
    if (cfg.maxTicks <= 0) return out;

    Vec3 pos = start;
    Vec3 vel = velocity;

    for (int tick = 0; tick < cfg.maxTicks; ++tick) {
        Vec3 prev = pos;
        pos += vel;
        vel.y -= cfg.gravity;

        bool const outOfRange = (pos.y < cfg.minY) || ((pos - start).length() > cfg.maxDistance);

        if (segmentHit) {
            Vec3 hitPos{};
            bool hit = false;
            try {
                hit = segmentHit(prev, pos, hitPos);
            } catch (...) {
                hit = false; // a predicate failure must not fake a landing
            }
            if (hit) {
                bool const hitInRange =
                    (hitPos.y >= cfg.minY) && ((hitPos - start).length() <= cfg.maxDistance);
                if (hitInRange) {
                    double       frac   = 1.0;
                    Vec3 const   seg    = pos - prev;
                    double const segLen = seg.length();
                    if (segLen > 1e-12) {
                        double const along = dot(hitPos - prev, seg) / (segLen * segLen);
                        if (std::isfinite(along)) {
                            frac = along < 0.0 ? 0.0 : (along > 1.0 ? 1.0 : along);
                        }
                    }
                    out.hit      = true;
                    out.hitPos   = hitPos;
                    out.hitTicks = static_cast<double>(tick) + frac;
                    out.points.push_back(hitPos);
                }
                break;
            }
        }
        // Out-of-range stops: no known block was intersected within range, so
        // no landing marker is produced (callers check `hit`).
        if (outOfRange) break;
        out.points.push_back(pos);
    }
    return out;
}

double bowChargePower(int usedTicks) noexcept {
    // x = clamp(elapsed / 20, 0, 1); power = (x*x + 2*x) / 3.
    // The curve is Java-parity inference, NOT proven Bedrock (see header);
    // the 0.1 floor is likewise inferred, not measured.
    double x = static_cast<double>(usedTicks) / 20.0;
    if (!(x > 0.0)) x = 0.0; // also maps NaN (impossible here) to 0
    if (x > 1.0) x = 1.0;
    double p = (x * x + 2.0 * x) / 3.0;
    if (p < 0.1) p = 0.1;
    return p;
}

SimResult simulateArrowTrajectory(
    Vec3                start,
    Vec3                velocity,
    ArrowConfig const&  cfg,
    SegmentHitFn const& segmentHit,
    LiquidCheckFn const& isInLiquid
) {
    SimResult out;
    if (cfg.maxTicks > 0) {
        out.points.reserve(static_cast<size_t>(cfg.maxTicks) + 1);
    }
    out.points.push_back(start);
    if (cfg.maxTicks <= 0) return out;

    Vec3 pos = start;
    Vec3 vel = velocity;

    for (int tick = 0; tick < cfg.maxTicks; ++tick) {
        // Drag first (Java-parity order; Bedrock tick order UNVERIFIED).
        double drag = cfg.airDrag;
        if (isInLiquid) {
            bool liquid = false;
            try {
                liquid = isInLiquid(pos);
            } catch (...) {
                liquid = false; // a predicate failure must not fake drag
            }
            if (liquid) drag = cfg.liquidDrag;
        }
        vel     = vel * drag;
        vel.y  -= cfg.gravity;

        Vec3 prev = pos;
        pos       = pos + vel;

        bool const outOfRange = (pos.y < cfg.minY) || ((pos - start).length() > cfg.maxDistance);

        if (segmentHit) {
            Vec3 hitPos{};
            bool hit = false;
            try {
                hit = segmentHit(prev, pos, hitPos);
            } catch (...) {
                hit = false; // a predicate failure must not fake a landing
            }
            if (hit) {
                bool const hitInRange =
                    (hitPos.y >= cfg.minY) && ((hitPos - start).length() <= cfg.maxDistance);
                if (hitInRange) {
                    double       frac   = 1.0;
                    Vec3 const   seg    = pos - prev;
                    double const segLen = seg.length();
                    if (segLen > 1e-12) {
                        double const along = dot(hitPos - prev, seg) / (segLen * segLen);
                        if (std::isfinite(along)) {
                            frac = along < 0.0 ? 0.0 : (along > 1.0 ? 1.0 : along);
                        }
                    }
                    out.hit      = true;
                    out.hitPos   = hitPos;
                    out.hitTicks = static_cast<double>(tick) + frac;
                    out.points.push_back(hitPos);
                }
                break;
            }
        }
        // Out-of-range stops: no known block was intersected within range, so
        // no landing marker is produced (callers check `hit`).
        if (outOfRange) break;
        out.points.push_back(pos);
    }
    return out;
}

namespace {
bool finiteVec(Vec3 const& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Eye = camPos + fn*axial + lat. Returns camPos + fn*axial (depth preserved,
// only lateral/vertical parallax removed) when |axial| <= maxAxial and
// |lat| <= maxLat. fn must be unit-scale; r = eye - camPos.
bool projectEyeOntoRay(Vec3 const& r, Vec3 const& camPos, Vec3 const& fn, double maxAxial, double maxLat, Vec3& out) noexcept {
    if (!finiteVec(r) || !finiteVec(camPos) || !finiteVec(fn)) return false;
    double const axial = dot(r, fn);
    if (!std::isfinite(axial)) return false;
    if (!(std::fabs(axial) <= maxAxial)) return false;
    Vec3 const lat{r.x - fn.x * axial, r.y - fn.y * axial, r.z - fn.z * axial};
    if (!finiteVec(lat)) return false;
    if (!(lat.length() <= maxLat)) return false;
    out = Vec3{camPos.x + fn.x * axial, camPos.y + fn.y * axial, camPos.z + fn.z * axial};
    return finiteVec(out);
}
} // namespace

bool isValidCameraBasis(Vec3 right, Vec3 up, Vec3 forward) noexcept {
    if (!finiteVec(right) || !finiteVec(up) || !finiteVec(forward)) return false;
    double rl = right.length(), ul = up.length(), fl = forward.length();
    // Unit-scale (tolerant: allows unnormalized-but-sane engine vectors).
    if (!(rl >= 0.5 && rl <= 2.0)) return false;
    if (!(ul >= 0.5 && ul <= 2.0)) return false;
    if (!(fl >= 0.5 && fl <= 2.0)) return false;
    // Mutually perpendicular (handedness deliberately NOT checked: the axes
    // are used directly as screen-right / screen-up / view-depth, so either
    // handedness projects consistently).
    if (std::fabs(dot(right, up) / (rl * ul)) > 0.05) return false;
    if (std::fabs(dot(right, forward) / (rl * fl)) > 0.05) return false;
    if (std::fabs(dot(up, forward) / (ul * fl)) > 0.05) return false;
    return true;
}

double sanitizeFovDegrees(double v, double fallback) noexcept {
    if (std::isfinite(v) && v >= kMinSaneFovY && v <= kMaxSaneFovY) return v;
    return fallback;
}

double sanitizeZoomFovDegrees(double v, double fallback) noexcept {
    if (std::isfinite(v) && v >= kMinZoomFovYDeg && v <= kMaxSaneFovY) return v;
    return fallback;
}

double selectEffectiveFov(bool haveLive, double liveFov, double optionFov) noexcept {
    if (!haveLive) return optionFov;
    return sanitizeZoomFovDegrees(liveFov, optionFov);
}

namespace {
// Float-ULP-aware tolerance for one world coordinate: engine AABBs and hit
// points are float32, so exact equality is meaningless. 0.002 covers
// rounding near the origin (well below a 1/16-block voxel); the relative
// term (~8 ULPs) takes over at large coordinates, degrading to the safe
// full-cell fallback instead of a wrong match.
double faceFitTol(double c) noexcept {
    double t = std::fabs(c) * 9.537e-7;
    return t > 0.002 ? t : 0.002;
}
} // namespace

FaceSpan selectHitFaceSpan(
    Vec3                         hit,
    int                          axis,
    int                          sign,
    int                          cellX,
    int                          cellY,
    int                          cellZ,
    std::vector<ShapeBox> const& shapes
) noexcept {
    FaceSpan best; // use=false: caller falls back to the full-cell span
    if (axis < 0 || axis > 2 || (sign != 1 && sign != -1)) return best;
    double const h[3]    = {hit.x, hit.y, hit.z};
    int const    cell[3] = {cellX, cellY, cellZ};
    for (int a = 0; a < 3; ++a)
        if (!std::isfinite(h[a])) return best;
    int const u = (axis + 1) % 3, v = (axis + 2) % 3;
    bool have = false;
    // Lexicographic best tuple (area, minU, minV, maxU, maxV) with exact
    // comparisons: deterministic for any input order (bit-identical boxes
    // compare equal and yield the same span either way).
    double bestKey[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
    for (auto const& s : shapes) {
        if (s.unloaded) continue;
        if (s.bx != cell[0] || s.by != cell[1] || s.bz != cell[2]) continue;
        double const mn[3] = {s.minX, s.minY, s.minZ};
        double const mx[3] = {s.maxX, s.maxY, s.maxZ};
        bool ok = true;
        for (int a = 0; a < 3 && ok; ++a) {
            if (!std::isfinite(mn[a]) || !std::isfinite(mx[a])) ok = false;
            else if (mx[a] < mn[a]) ok = false; // inverted: corrupt
            else if (mn[a] < cell[a] - 1.0 || mx[a] > cell[a] + 2.0) ok = false; // not near this cell
        }
        if (!ok) continue;
        double const spanU = mx[u] - mn[u], spanV = mx[v] - mn[v];
        if (!(spanU >= 1e-6) || !(spanV >= 1e-6)) continue; // degenerate face
        double const plane = (sign > 0) ? mx[axis] : mn[axis];
        if (!(std::fabs(plane - h[axis]) <= faceFitTol(h[axis]))) continue;
        if (h[u] < mn[u] - faceFitTol(h[u]) || h[u] > mx[u] + faceFitTol(h[u])) continue;
        if (h[v] < mn[v] - faceFitTol(h[v]) || h[v] > mx[v] + faceFitTol(h[v])) continue;
        double const key[5] = {spanU * spanV, mn[u], mn[v], mx[u], mx[v]};
        bool better = !have;
        if (have) {
            better = false;
            for (int k = 0; k < 5; ++k) {
                if (key[k] < bestKey[k]) { better = true; break; }
                if (bestKey[k] < key[k]) break;
            }
        }
        if (better) {
            have           = true;
            best.use       = true;
            best.u0        = mn[u];
            best.u1        = mx[u];
            best.v0        = mn[v];
            best.v1        = mx[v];
            for (int k = 0; k < 5; ++k) bestKey[k] = key[k];
        }
    }
    return best;
}

bool selectPreviewLaunch(
    float renderAlpha,
    Vec3  tickEye,
    Vec3  tickDir,
    Vec3  tickPos,
    Vec3  interpPos,
    Vec3  interpDir,
    Vec3& outStart,
    Vec3& outDir
) noexcept {
    // Alpha must be a genuine interpolation factor. NaN comparisons are
    // false, so every check below also safely rejects NaN inputs.
    if (!(renderAlpha >= 0.0f) || !(renderAlpha <= 1.0f)) return false;
    if (!finiteVec(tickEye) || !finiteVec(tickDir) || !finiteVec(tickPos)) return false;
    if (!finiteVec(interpPos) || !finiteVec(interpDir)) return false;
    if (!(tickDir.length() >= 1e-6) || !(interpDir.length() >= 1e-6)) return false;
    // Eye offset (getEyePos minus tick position) must look like a real eye
    // height. getEyePos() has no alpha overload, so the interpolated eye is
    // the interpolated position plus this same tick-state offset.
    Vec3 const eyeOffset{tickEye.x - tickPos.x, tickEye.y - tickPos.y, tickEye.z - tickPos.z};
    if (!(eyeOffset.length() < kMaxSaneEyeOffsetBlocks)) return false;
    Vec3 const candStart{interpPos.x + eyeOffset.x, interpPos.y + eyeOffset.y, interpPos.z + eyeOffset.z};
    Vec3 const drift{candStart.x - tickEye.x, candStart.y - tickEye.y, candStart.z - tickEye.z};
    if (!(drift.length() <= kMaxPreviewEyeDriftBlocks)) return false;
    double const agree = dot(tickDir.normalized(), interpDir.normalized());
    if (!(agree > kMinPreviewDirAgreeDot)) return false;
    outStart = candStart;
    outDir   = interpDir;
    return true;
}

bool selectFirstPersonPreviewOrigin(
    Vec3 eye,
    Vec3 dir,
    Vec3 camPos,
    Vec3 camFwd,
    Vec3& out
) noexcept {
    if (!finiteVec(eye) || !finiteVec(dir) || !finiteVec(camPos) || !finiteVec(camFwd)) return false;
    if (!(dir.length() >= 1e-6) || !(camFwd.length() >= 1e-6)) return false;
    Vec3 const dn = dir.normalized();
    Vec3 const fn = camFwd.normalized();
    if (!(dn.length() > 1e-12) || !(fn.length() > 1e-12)) return false;
    // Render forward is the aim ray ONLY when effectively the same aim;
    // otherwise the caller keeps the prior sim (never a freecam flip).
    double const agree = dot(dn, fn);
    if (!(agree >= kMinRenderAimAgreeDot)) return false;
    Vec3 const r{eye.x - camPos.x, eye.y - camPos.y, eye.z - camPos.z};
    return projectEyeOntoRay(r, camPos, fn, kMaxFirstPersonAxialBlocks, kMaxFirstPersonParallaxBlocks, out);
}

bool selectFastTurnRenderAim(
    Vec3 eye,
    Vec3 dir,
    Vec3 camPos,
    Vec3 camFwd,
    Vec3& outOrigin,
    Vec3& outDir
) noexcept {
    if (!finiteVec(eye) || !finiteVec(dir) || !finiteVec(camPos) || !finiteVec(camFwd)) return false;
    if (!(dir.length() >= 1e-6) || !(camFwd.length() >= 1e-6)) return false;
    Vec3 const dn = dir.normalized();
    Vec3 const fn = camFwd.normalized();
    if (!(dn.length() > 1e-12) || !(fn.length() > 1e-12)) return false;
    // Bounded fast-turn disagreement only: covers the measured .985 case,
    // still excludes flipped/unrelated orientations.
    double const agree = dot(dn, fn);
    if (!(agree >= kMinFastTurnAimAgreeDot)) return false;
    // Verified first-person: the render camera sits on the tick/alpha eye.
    // A detached (third-person or stale-pass) camera is blocks away and can
    // never pass here.
    Vec3 const eyeDelta{camPos.x - eye.x, camPos.y - eye.y, camPos.z - eye.z};
    if (!finiteVec(eyeDelta)) return false;
    if (!(eyeDelta.length() <= kMaxFastTurnCamEyeBlocks)) return false;
    Vec3 const r{eye.x - camPos.x, eye.y - camPos.y, eye.z - camPos.z};
    // Displacement bounds stay as tight as tier 1: only the angular gate is
    // relaxed, never the shift size, and depth stays preserved.
    if (!projectEyeOntoRay(r, camPos, fn, kMaxFirstPersonAxialBlocks, kMaxFirstPersonParallaxBlocks, outOrigin)) {
        return false;
    }
    outDir = fn;
    return true;
}

SimResult simulateAimPreview(ProjectileKind kind, int usedTicks, Vec3 start, Vec3 dir, int maxTicks) {
    if (!finiteVec(start) || !finiteVec(dir) || !(dir.length() >= 1e-6)) return {};
    SegmentHitFn noHit = [](Vec3 const&, Vec3 const&, Vec3&) { return false; };
    if (kind == ProjectileKind::Pearl) {
        SimConfig cfg;
        if (maxTicks > 0) cfg.maxTicks = std::min(maxTicks, cfg.maxTicks);
        return simulateTrajectory(start, initialVelocity(dir, cfg.initialSpeed), cfg, noHit);
    }
    if (kind == ProjectileKind::Trident) {
        TridentConfig cfg;
        if (maxTicks > 0) cfg.maxTicks = std::min(maxTicks, cfg.maxTicks);
        Vec3 const launch{start.x, start.y + cfg.eyeOffsetY, start.z};
        return simulateTridentTrajectory(launch, tridentInitialVelocity(dir, cfg.basePower), cfg, noHit);
    }
    ArrowConfig cfg;
    if (maxTicks > 0) cfg.maxTicks = std::min(maxTicks, cfg.maxTicks);
    Vec3 const launch{start.x, start.y + cfg.eyeOffsetY, start.z};
    Vec3 const vel = arrowInitialVelocity(dir, bowChargePower(usedTicks), cfg.basePower);
    return simulateArrowTrajectory(launch, vel, cfg, noHit);
}

bool renderAimAligned(
    Vec3   simStart,
    Vec3   simDir,
    Vec3   renderStart,
    Vec3   renderDir,
    bool   firstPerson,
    double minDot,
    double maxLateral
) noexcept {
    if (!finiteVec(simStart) || !finiteVec(simDir) || !finiteVec(renderStart) || !finiteVec(renderDir)) return false;
    if (!(simDir.length() >= 1e-6) || !(renderDir.length() >= 1e-6)) return false;
    Vec3 const sn = simDir.normalized();
    Vec3 const rn = renderDir.normalized();
    if (!(sn.length() > 1e-12) || !(rn.length() > 1e-12)) return false;
    if (!(dot(sn, rn) >= minDot)) return false;
    if (!firstPerson) return true;
    Vec3 const d{simStart.x - renderStart.x, simStart.y - renderStart.y, simStart.z - renderStart.z};
    double const along = dot(d, rn);
    Vec3 const lateral{d.x - rn.x * along, d.y - rn.y * along, d.z - rn.z * along};
    return finiteVec(lateral) && lateral.length() <= maxLateral;
}

std::vector<IndexRun> visiblePathRuns(
    Vec3 const* pts,
    size_t      count,
    size_t      skipFrom,
    Vec3        camPos,
    Vec3        right,
    Vec3        up,
    Vec3        forward,
    double      fovYDeg,
    double      aspect,
    double      screenW,
    double      screenH
) {
    std::vector<IndexRun> runs;
    if (pts == nullptr || count == 0) return runs;
    Vec3 const fn = forward.normalized();
    if (!(fn.length() > 1e-12)) return runs; // degenerate view: nothing visible
    size_t runBegin = 0;
    bool   inRun    = false;
    for (size_t i = skipFrom; i < count; ++i) {
        if (!std::isfinite(pts[i].x) || !std::isfinite(pts[i].y) || !std::isfinite(pts[i].z)) {
            if (inRun) { runs.push_back({runBegin, i}); inRun = false; }
            continue;
        }
        // Same front test as the projector (depth > 1e-6, never mirrored)
        // plus the near-plane floor: below it the point is unsafe to draw
        // through and its segments would be blowup-dropped anyway.
        Vec3 const v{pts[i].x - camPos.x, pts[i].y - camPos.y, pts[i].z - camPos.z};
        double const dep = dot(v, fn);
        ScreenPoint const sp = projectPointWithBasis(
            pts[i], camPos, right, up, forward, fovYDeg, aspect, screenW, screenH
        );
        bool const visible = !sp.behind && dep >= kMinPathPointDepthBlocks;
        if (visible) {
            if (!inRun) { runBegin = i; inRun = true; }
        } else if (inRun) {
            runs.push_back({runBegin, i});
            inRun = false;
        }
    }
    if (inRun) runs.push_back({runBegin, count});
    return runs;
}

double sanitizeAspect(double a) noexcept {
    if (std::isfinite(a) && a >= kMinSaneAspect && a <= kMaxSaneAspect) return a;
    return 0.0; // unknown -> caller assumes the GUI rect aspect
}

CameraBasis makeFallbackFrame(Vec3 pos, Vec3 forward, double fovYDeg) noexcept {
    CameraBasis b;
    b.pos     = pos;
    b.fovYDeg = fovYDeg;
    b.aspect  = 0.0;
    Vec3 f = forward.normalized();
    if (f.length() < 1e-12) return b; // keep the default -Z basis, moved to pos
    b.forward = f;
    Vec3 right = cross(f, Vec3{0.0, 1.0, 0.0});
    if (right.length() < 1e-6) {
        right = Vec3{1.0, 0.0, 0.0}; // looking straight up/down
    } else {
        right = right.normalized();
    }
    b.right = right;
    b.up    = cross(right, f);
    return b;
}

ScreenPoint projectPointWithBasis(
    Vec3   world,
    Vec3   camPos,
    Vec3   right,
    Vec3   up,
    Vec3   forward,
    double fovYDeg,
    double aspect,
    double screenW,
    double screenH
) {
    ScreenPoint sp; // behind=true by default
    if (!(screenW > 0.0) || !(screenH > 0.0)) return sp;
    if (!std::isfinite(screenW) || !std::isfinite(screenH)) return sp;
    if (!finiteVec(world) || !finiteVec(camPos)) return sp;
    if (!std::isfinite(fovYDeg) || !std::isfinite(aspect)) return sp;
    if (!isValidCameraBasis(right, up, forward)) return sp;
    // Zoom-aware lower bound: hold-zoom can legitimately narrow the effective
    // FOV to a few degrees. The UI slider path keeps its own [10, 170]
    // validation (sanitizeFovDegrees); this projector must not blank those
    // magnifications.
    if (fovYDeg < kMinZoomFovYDeg || fovYDeg > kMaxSaneFovY) return sp;

    Vec3 rn = right.normalized();
    Vec3 un = up.normalized();
    Vec3 fn = forward.normalized();

    double halfFovRad = (fovYDeg * std::numbers::pi / 180.0) * 0.5;
    double tanHalf    = std::tan(halfFovRad);
    if (!(tanHalf > 1e-9)) return sp; // degenerate FOV
    // Horizontal focal length honors the real viewport aspect; when unknown
    // (aspect <= 0) the GUI rect aspect is assumed, which reproduces the
    // legacy projectPoint() mapping exactly.
    double viewAspect = aspect > 0.0 ? aspect : screenW / screenH;
    if (!(viewAspect > 0.0) || !std::isfinite(viewAspect)) return sp;
    double focalY = (screenH * 0.5) / tanHalf;
    double focalX = (screenW * 0.5) / (tanHalf * viewAspect);

    Vec3   v   = world - camPos;
    double dep = dot(v, fn);
    if (!(dep > 1e-6)) return sp; // behind (or on) the camera plane: never mirrored

    double sx = screenW * 0.5 + dot(v, rn) / dep * focalX;
    double sy = screenH * 0.5 - dot(v, un) / dep * focalY;
    if (!std::isfinite(sx) || !std::isfinite(sy)) return sp;

    sp.x         = sx;
    sp.y         = sy;
    sp.behind    = false;
    sp.offscreen = (sx < 0.0 || sy < 0.0 || sx > screenW || sy > screenH);
    return sp;
}

} // namespace pearl
