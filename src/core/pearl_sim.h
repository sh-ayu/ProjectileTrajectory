// ProjectileTrajectory core: game-independent ender-pearl trajectory prediction.
//
// This header has NO LeviLamina/game dependencies so it can be unit-tested
// standalone. The mod layer (src/mod) converts game types to/from these.
//
// Physics model (vanilla 1.26.60 ender_pearl values, confirmed by research
// against the 1.26.60 data — NOT independently re-verified in-game):
//   gravity 0.025 per tick^2, "power" 1.5 (initial speed multiplier),
//   inertia/liquid_inertia 1.0 (no air drag), radius 0.125 (not modeled:
//   the sim casts a ray, see below). Integration order per tick:
//     pos += vel; vel.y -= gravity;
// The exact vanilla tick order is still documented as UNVERIFIED (see README).
// Deliberately NOT modeled (unproven, would be guessing):
//   * thrower movement velocity inheritance (inferred from
//     ProjectileComponent::shoot baseSpeed, not proven for pearls),
//   * entity collisions (no trustworthy hitbox data wired here),
//   * water slowdown, pearl radius (ray vs ShapeType::Collision).

#pragma once

#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pearl {

struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;

    constexpr Vec3() noexcept = default;
    constexpr Vec3(double x_, double y_, double z_) noexcept : x(x_), y(y_), z(z_) {}

    constexpr Vec3 operator+(Vec3 const& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(Vec3 const& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(double s) const noexcept { return {x * s, y * s, z * s}; }
    constexpr Vec3& operator+=(Vec3 const& o) noexcept {
        x += o.x;
        y += o.y;
        z += o.z;
        return *this;
    }

    double length() const noexcept { return std::sqrt(x * x + y * y + z * z); }
    Vec3   normalized() const noexcept {
        double l = length();
        if (l < 1e-12) return {};
        return {x / l, y / l, z / l};
    }
};

inline double dot(Vec3 const& a, Vec3 const& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline Vec3 cross(Vec3 const& a, Vec3 const& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

struct SimConfig {
    double gravity      = 0.025; // per tick^2 (vanilla ender_pearl value, unverified)
    double initialSpeed = 1.5;   // "power" (vanilla ender_pearl value, unverified)
    // Caps exist only to bound per-frame cost; they are set well past any
    // plausible throw so real arcs are never truncated: a straight-up throw
    // (1.5 b/tick) peaks at +45 blocks after 60 ticks and lands ~168 ticks
    // later; a 384-block drop takes ~125 ticks; a flat throw from y=320 to
    // y=-64 travels ~264 blocks sideways (~466 blocks 3D displacement) and
    // lands on tick ~176. All verified by unit tests. maxDistance is 3D
    // displacement from the start; 1024 keeps ~2x headroom over the
    // realistic worst case (~530 blocks) without changing the 300-tick
    // per-frame cost bound.
    int    maxTicks     = 300;    // hard cap on simulated ticks
    double maxDistance  = 1024.0; // stop when farther than this from start (blocks)
    double minY         = -128.0; // stop when below this Y (blocks)
};

// Returns true when the segment [from, to] hits a known block; hitPosOut is
// the collision point. The mod layer implements this with BlockSource::clip;
// tests use analytic predicates.
using SegmentHitFn = std::function<bool(Vec3 const& from, Vec3 const& to, Vec3& hitPosOut)>;

struct SimResult {
    // points[0] is the start; each further entry is a tick endpoint, except
    // the last entry which is the exact hit position when hit == true.
    std::vector<Vec3> points;
    bool              hit      = false;
    Vec3              hitPos   = {};
    double            hitTicks = 0.0; // sub-tick flight duration until hit (0 when !hit)
};

inline constexpr double kTicksPerSecond = 20.0;

inline double hitSeconds(SimResult const& r) noexcept {
    return (r.hit && std::isfinite(r.hitTicks) && r.hitTicks >= 0.0)
        ? (r.hitTicks / kTicksPerSecond)
        : 0.0;
}

// Build the initial velocity from a view direction (need not be normalized).
inline Vec3 initialVelocity(Vec3 dir, double speed) { return dir.normalized() * speed; }

SimResult simulateTrajectory(Vec3 start, Vec3 velocity, SimConfig const& cfg, SegmentHitFn const& segmentHit);

// Display gating: the overlay shows only when ALL of these hold. Pure logic
// so the mod layer and tests share it.
struct DisplayGate {
    bool hasPlayer    = false; // a local player object exists
    bool inWorld      = false; // client is in a world/level (not menus)
    bool holdingPearl = false; // main hand holds an ender pearl
};

inline bool shouldShow(DisplayGate g) noexcept { return g.hasPlayer && g.inWorld && g.holdingPearl; }

// Bow gating: kept SEPARATE from DisplayGate/shouldShow so pearl behavior is
// untouched (regression-proof). The bow path shows only while the main hand
// holds a bow AND the player is actively drawing it (Player::mItemInUse holds
// a bow, i.e. the use key is down). Releasing the arrow ends the use, so the
// overlay hides exactly when there is nothing left to predict.
struct BowDisplayGate {
    bool hasPlayer  = false; // a local player object exists
    bool inWorld    = false; // client is in a world/level (not menus)
    bool holdingBow = false; // main hand holds a bow
    bool drawingBow = false; // actively drawing (in-use item is a bow)
};

inline bool shouldShowBow(BowDisplayGate g) noexcept {
    return g.hasPlayer && g.inWorld && g.holdingBow && g.drawingBow;
}

// Bow/arrow model (Bedrock 1.26.60 research values — NOT in-game verified):
//   active arrow JSON: gravity .05; player_arrow power 3.0;
//   spawn at eye + (0, -0.1, 0); air drag ("inertia") .99, liquid drag .6.
// Tick integration order per tick (chosen for Java parity; Bedrock tick order
// is UNVERIFIED, see README):
//     vel *= drag; vel.y -= gravity; pos += vel;
// where drag is liquidDrag when isInLiquid(pos) holds, else airDrag.
// Deliberately NOT modeled: enchantments (Power/Punch/Flame change damage,
// not the flight path — Punch changes knockback only), critical-hit flag,
// thrower movement velocity (same reasoning as pearls), entity collisions
// (Tile only), arrow radius/shape.
struct ArrowConfig {
    double gravity     = 0.05;  // per tick^2 (active arrow JSON, unverified)
    double basePower   = 3.0;   // "player_arrow power" (unverified)
    double airDrag     = 0.99;  // default air inertia (unverified)
    double liquidDrag  = 0.6;   // liquid inertia (unverified)
    double eyeOffsetY  = -0.1;  // spawn eye_height offset (unverified)
    int    maxTicks    = 300;    // hard cap on simulated ticks
    // 3D displacement from the start. 1024 mirrors SimConfig: it keeps ~2x
    // headroom over the realistic worst case (a flat full-charge shot from
    // y=320 to y=-64 travels ~234 blocks sideways, ~450 blocks 3D, ~155
    // ticks) without changing the 300-tick per-frame cost bound.
    double maxDistance = 1024.0; // stop when farther than this from start
    double minY        = -128.0; // stop when below this Y (blocks)
};

// Draw charge from bow-use duration (ticks). Formula (x = clamp(used/20, 0, 1);
// power = (x*x + 2*x) / 3) matches Java-edition parity; whether Bedrock
// 1.26.60 uses exactly this curve is UNVERIFIED (see README). The 0.1 minimum
// power is likewise inferred from Java parity (a just-started draw still fires
// weakly) and is NOT proven for Bedrock — documented uncertainty, not fact.
double bowChargePower(int usedTicks) noexcept;

// Scale a view direction into an arrow launch velocity.
inline Vec3 arrowInitialVelocity(Vec3 dir, double chargePower, double basePower = 3.0) {
    return dir.normalized() * (basePower * chargePower);
}

// True when the sampled point is inside liquid (mod layer implements this via
// BlockSource material sampling; tests use analytic predicates). Null means
// "never liquid" (always air drag).
using LiquidCheckFn = std::function<bool(Vec3 const& pos)>;

SimResult simulateArrowTrajectory(
    Vec3               start,
    Vec3               velocity,
    ArrowConfig const& cfg,
    SegmentHitFn const& segmentHit,
    LiquidCheckFn const& isInLiquid = {}
);

// Projectile branches share the same flight simulation shape but differ in
// launch speed/drag/gravity: ender pearl (thrown item), bow arrow (charge-
// scaled), and thrown trident (Bedrock thrown_trident: power 4, gravity 0.10,
// inertia/liquid_inertia 0.99, offset (0, -0.1, 0); research values, not
// game-verified).
enum class ProjectileKind { Pearl, Arrow, Trident };

struct TridentConfig {
    double gravity     = 0.10; // per tick^2 (thrown_trident JSON, unverified)
    double basePower   = 4.0;  // blocks/tick (thrown_trident JSON, unverified)
    double airDrag     = 0.99; // projectile default inertia (unverified)
    double liquidDrag  = 0.99; // thrown_trident liquid_inertia (no water slowdown)
    double eyeOffsetY  = -0.1; // projectile offset [0, -0.1, 0]
    int    maxTicks    = 300;
    double maxDistance = 1024.0;
    double minY        = -128.0;
};

inline Vec3 tridentInitialVelocity(Vec3 dir, double basePower = 4.0) {
    return dir.normalized() * basePower;
}

SimResult simulateTridentTrajectory(
    Vec3                 start,
    Vec3                 velocity,
    TridentConfig const& cfg,
    SegmentHitFn const&  segmentHit,
    LiquidCheckFn const& isInLiquid = {}
);

// Unobstructed render-time aim preview (pure, no block queries): rebuilds the
// first flight ticks from the current render-frame eye/view direction between
// game ticks so the line stays anchored to the crosshair while the mouse moves.
// maxTicks <= 0 uses the full config cap; a positive value caps the flight
// (for example to the last tick-predicted hit time).
SimResult simulateAimPreview(ProjectileKind kind, int usedTicks, Vec3 start, Vec3 dir, int maxTicks);

// FOV handling. The preferred source is the live effective render FOV from
// LevelRendererPlayer::getFov (MCAPI, same prelink family as the other actor
// reads) — it tracks hold-zoom magnifications the UI slider never reports.
// The fallback is the user's FieldOfView option (read generically through
// Option::save, so Int or Float storage both work). Slider values outside
// [kMinSaneFovY, kMaxSaneFovY] are rejected; live readings use the wider
// zoom-aware [kMinZoomFovYDeg, kMaxSaneFovY] range so legitimate 3-10 degree
// magnifications are not silently rejected.
inline constexpr double kDefaultFovYDeg = 60.0;
inline constexpr double kMinSaneFovY    = 10.0;
inline constexpr double kMaxSaneFovY    = 170.0;
// Lowest legitimate hold-zoom magnification (below the UI slider range).
// Only the live getFov path is validated against this; the slider path
// keeps the original [kMinSaneFovY, kMaxSaneFovY] validation unchanged.
inline constexpr double kMinZoomFovYDeg = 3.0;
// Viewport aspect (width/height) sanity range for the engine camera's
// mAspectRatio. Anything outside falls back to the GUI rect aspect.
inline constexpr double kMinSaneAspect = 0.25;
inline constexpr double kMaxSaneAspect = 4.0;

// Pinhole projection result in UI pixel space.
// Returns behind=true when the point is behind (or on) the camera plane, in
// which case x/y are meaningless. offscreen=true when outside [0,w]x[0,h].
struct ScreenPoint {
    double x         = 0.0;
    double y         = 0.0;
    bool   behind    = true;
    bool   offscreen = true;
};

// Render-camera frame used by the mod layer for BOTH the trajectory path and
// the hit-face highlight so they can never disagree.
//   aspect <= 0 means "unknown": the GUI rect aspect is assumed instead.
struct CameraBasis {
    Vec3   pos{};
    Vec3   right{1.0, 0.0, 0.0};
    Vec3   up{0.0, 1.0, 0.0};
    Vec3   forward{0.0, 0.0, -1.0};
    double fovYDeg    = kDefaultFovYDeg;
    double aspect     = 0.0;
    // setupCamera interpolation alpha of the captured render pass (0.0 when
    // unknown, e.g. legacy fallback frames). Read live only; validated
    // ([0, 1], finite, plus launch matching) before any use.
    float  setupAlpha = 0.0f;
};

// True when right/up/forward are finite, unit-scale, and mutually
// perpendicular (handedness is NOT assumed: the axes are used directly as
// screen-right/screen-up/view-depth, so either handedness projects
// consistently). Used by the mod layer to decide whether the engine camera
// may be trusted; anything invalid falls back to projectPoint().
bool isValidCameraBasis(Vec3 right, Vec3 up, Vec3 forward) noexcept;

// FOV in degrees: v when finite and within [kMinSaneFovY, kMaxSaneFovY],
// otherwise fallback. (Guards the user option slider; its units are assumed
// to be degrees — a radian value fails the range check and safely falls
// back. The live zoom path uses sanitizeZoomFovDegrees instead.)
double sanitizeFovDegrees(double v, double fallback) noexcept;

// Live effective FOV in degrees (LevelRendererPlayer::getFov, which tracks
// hold-zoom): v when finite and within [kMinZoomFovYDeg, kMaxSaneFovY],
// otherwise fallback (normally the already-sanitized option FOV).
double sanitizeZoomFovDegrees(double v, double fallback) noexcept;

// Effective FOV selection: the live reading when haveLive holds and it
// passes the zoom-aware guard, otherwise the option FOV. Pure logic so the
// mod layer and tests share it; both the path and the hit face consume the
// single returned scalar via one CameraBasis.
double selectEffectiveFov(bool haveLive, double liveFov, double optionFov) noexcept;

// Partial-block hit-face fit (pure, unit-tested).
// The sim still stops at the exact clip hit point (never shifted); only the
// highlight quad's tangential span may shrink from the full cell to the
// collision shape actually hit (slab tops/sides, stair steps, fence posts).
// A candidate shape is trusted only when ALL hold:
//   * not from an unloaded chunk, and its owning block cell (mBlockPos)
//     equals the reported hit cell (never a neighbouring shape);
//   * finite, non-inverted extents within 1 block of that cell on every axis
//     (catches wrong-space boxes, e.g. local 0..1 AABBs paired with a world
//     block pos);
//   * non-degenerate tangential span (else there is no face to draw);
//   * the shape's face plane on the entry axis (min face for sign<0, max face
//     for sign>0) matches the hit point within a float-ULP-aware tolerance,
//     and the hit point lies within the shape on both tangential axes
//     (never the union of several boxes);
//   * deterministic tie-break among several matches: smallest tangential
//     area, then lexicographically smallest span (order-independent).
// Anything else (no shapes, ambiguous/untrusted data) returns use=false and
// the caller falls back to the full-cell span. Tolerances scale with the
// coordinate magnitude because engine values are float32: tol =
// max(0.002, |coord| * 8 float-ULPs); near the origin this is 2mm, well
// below a voxel (1/16 block), while far-out coordinates degrade to the safe
// fallback instead of a wrong match.
struct ShapeBox {
    double minX = 0.0, minY = 0.0, minZ = 0.0;
    double maxX = 0.0, maxY = 0.0, maxZ = 0.0;
    int    bx = 0, by = 0, bz = 0; // owning block cell (shape's mBlockPos)
    bool   unloaded = true;        // shape's mIsUnloadedChunk
};
struct FaceSpan {
    bool   use = false; // a trusted shape fit was selected
    double u0 = 0.0, u1 = 0.0; // tangential span on axis (entry+1)%3, world coords
    double v0 = 0.0, v1 = 0.0; // tangential span on axis (entry+2)%3, world coords
};
FaceSpan selectHitFaceSpan(
    Vec3                         hit,
    int                          axis,
    int                          sign,
    int                          cellX,
    int                          cellY,
    int                          cellZ,
    std::vector<ShapeBox> const& shapes
) noexcept;

// Render-alpha preview launch selection (pure, unit-tested).
// When the mod layer holds a fresh world-render snapshot it also holds that
// pass's interpolation alpha (LevelRendererPlayer::setupCamera's alpha).
// The gameplay aim (tick-state eye + view direction) is then replaced by the
// same-alpha preview aim ONLY when every check passes:
//   * alpha finite within [0, 1];
//   * tickDir and interpDir finite with length >= 1e-6;
//   * eye offset (|tickEye - tickPos|) finite and sane (< 5 blocks: a normal
//     standing eye height is ~1.62, so anything bigger means the accessor
//     semantics don't match this actor state, e.g. riding);
//   * interpolated launch matches tick-state gameplay aim: the interpolated
//     eye (interpPos + eye offset) is within 1.0 block of the tick eye
//     (sub-tick motion bound) and the interpolated direction agrees with the
//     tick direction to a dot product > 0.998.
// Otherwise returns false and the caller keeps tick-state launch. Both
// candidates come from the player's own view — the gameplay direction is
// never replaced by a camera/freecam direction. Never touches game state.
inline constexpr double kMaxSaneEyeOffsetBlocks  = 5.0;
inline constexpr double kMaxPreviewEyeDriftBlocks = 1.0;
inline constexpr double kMinPreviewDirAgreeDot   = 0.998;
bool selectPreviewLaunch(
    float renderAlpha,
    Vec3  tickEye,
    Vec3  tickDir,
    Vec3  tickPos,
    Vec3  interpPos,
    Vec3  interpDir,
    Vec3& outStart,
    Vec3& outDir
) noexcept;

// First-person preview-origin alignment (pure, unit-tested).
// The 1F758C8E diagnostic session showed a systematic near-start screen
// offset (p0off ~ -8,-11 UI with |camLat/camVert| ~ 0.06-0.08 blocks) while
// the affine matrix residual was exactly zero — i.e. the offset is NOT a
// dropped view-matrix translation but eye-vs-render-camera parallax: the
// sim starts at the gameplay eye while the accepted render frame sits at a
// slightly different camera origin on (nearly) the same view direction.
// This helper projects the verified preview eye E onto the accepted
// rendered aim ray (origin C, direction F) as E' = C + F*d, preserving the
// axial depth d = (E-C).F and shifting only the lateral/vertical parallax
// o = (E-C) - F*d. Applied ONLY when every check passes:
//   * eye, dir, camPos, camFwd finite; dir and camFwd non-degenerate;
//   * dot(dir, camFwd) >= kMinRenderAimAgreeDot (0.9995, ~1.8 deg): the
//     prepared render forward is used as the ray ONLY when effectively the
//     same aim, otherwise the caller keeps the prior sim (and its gameplay
//     direction is never replaced — only the origin moves, never the dir);
//   * |o| <= kMaxFirstPersonParallaxBlocks (0.25) and |d| <=
//     kMaxFirstPersonAxialBlocks (0.25): the eye must sit within a quarter
//     block of the render camera both laterally and axially, which only a
//     first-person camera satisfies (a third-person camera sits blocks
//     away); small, finite, no NaN.
// Otherwise returns false and the caller keeps the prior sim origin.
// APPROXIMATION (read before deploying): E' is a reticle-centered preview
// origin, NOT a confirmed exact throw origin — the true vanilla spawn is
// unverified. Moving the origin can move the landing marker for hits near
// block edges/corners (documented tradeoff, same class as the existing
// radius limitation). Pearl-branch only; the bow branch is untouched.
// The caller additionally guards near-wall shifts (displacement-segment
// clip via the existing sim clip) before adopting E'.
// Displacement invariant: |E' - E| == |o| <= 0.25, so the guard segment is
// always sub-block and the overlay can never jump farther than that.
inline constexpr double kMaxFirstPersonParallaxBlocks = 0.25;
inline constexpr double kMaxFirstPersonAxialBlocks    = 0.25;
inline constexpr double kMinRenderAimAgreeDot         = 0.9995;
bool selectFirstPersonPreviewOrigin(
    Vec3 eye,
    Vec3 dir,
    Vec3 camPos,
    Vec3 camFwd,
    Vec3& out
) noexcept;

// Fast-turn rendered-aim fallback (pure, unit-tested).
// During a fast turn the HUD-time tick aim lags the fresh render pass, so
// the confirmed-alpha preview rejects (interp-vs-tick agreement fails, e.g.
// measured fwdDot .985-.992) while the accepted snapshot itself still shows
// the crosshair ray. When — and ONLY when — every check below passes, the
// sim adopts the ACTUAL rendered aim for this frame: origin E' (same
// ray-projection as above, same sub-block displacement bounds) AND
// direction F (the snapshot forward). Gates, all required:
//   * |camPos - eye| <= kMaxFastTurnCamEyeBlocks (1.0): the render camera
//     sits on the tick/alpha eye, i.e. verified first-person; a detached
//     third-person/stale camera (blocks away) is excluded;
//   * dot(dir, camFwd) >= kMinFastTurnAimAgreeDot (0.98, ~11 deg): covers the
//     measured .985 fast-turn disagreement but still excludes flipped or
//     unrelated orientations; tighter than the snapshot pre-check (0.5) but
//     deliberately NOT the tier-1 0.9995 — the relaxation is ONLY this
//     angular gate, displacement bounds stay sub-block;
//   * the same E' ray-projection bounds as tier 1 (axial/lateral kept
//     separate, depth preserved); direction is never blended, only adopted
//     whole when the gate passes.
// The caller additionally requires a fresh same-renderer accepted snapshot
// (250 ms pairing + pre-sim agreement, enforced mod-side) and runs the same
// near-wall displacement guard; a guard exception keeps the old origin
// (never greenlights unknown). Pearl AND bow share this tier; charge,
// physics, spawn offsets and the direction convention are untouched.
// LIMITATION: rendered aim is a same-frame preview of where the crosshair
// points, not the server-authoritative throw direction at release; during a
// fast turn the two can genuinely differ, so a marker placed mid-turn is an
// estimate. If in-game evidence shows mid-turn markers misleading, narrow
// this tier (raise the dot bound or drop direction adoption) rather than
// widening it.
inline constexpr double kMaxFastTurnCamEyeBlocks = 1.0;
inline constexpr double kMinFastTurnAimAgreeDot = 0.98;
bool selectFastTurnRenderAim(
    Vec3 eye,
    Vec3 dir,
    Vec3 camPos,
    Vec3 camFwd,
    Vec3& outOrigin,
    Vec3& outDir
) noexcept;

// Tick-prediction vs current render-frame aim alignment (pure, unit-tested).
// A tick snapshot may be reused for drawing only when its simulated direction
// still matches the current render camera ray; in first person the simulated
// start must also sit on that ray (small lateral offset). Otherwise the caller
// rebuilds an unobstructed aim preview from the current render frame so the
// path starts on the crosshair while the crosshair is moving.
inline constexpr double kRenderAimPathMinDot      = 0.99999; // ~0.26 degrees
inline constexpr double kRenderAimPathMaxLateral  = 0.015;  // blocks
inline constexpr double kRenderAimMarkerMinDot    = 0.995;  // ~5.7 degrees
inline constexpr double kRenderAimMarkerMaxLateral = 0.25;  // blocks
// Display only: point 1 is the first projected sample. Preserve the hit.
inline void alignPearlLine(std::vector<Vec3>& line, Vec3 camera, Vec3 forward) {
    if (line.size() < 3 || !(forward.length() > 0.0)) return;
    Vec3 const delta = camera + forward.normalized() * (line[1] - line[0]).length() - line[1];
    // Ease back onto the physical path over at most eight segments.
    size_t const end = line.size() > 10 ? 9 : line.size() - 1;
    for (size_t i = 1; i < end; ++i) {
        double const t = static_cast<double>(i - 1) / static_cast<double>(end - 1);
        line[i] += delta * ((1.0 - t) * (1.0 - t) * (1.0 + 2.0 * t));
    }
}

bool renderAimAligned(
    Vec3   simStart,
    Vec3   simDir,
    Vec3   renderStart,
    Vec3   renderDir,
    bool   firstPerson,
    double minDot,
    double maxLateral
) noexcept;

// Visible path runs (pure, unit-tested).
// The sim starts at the eye, which in first person sits almost ON the
// render camera: the first tick(s) can sit behind the camera plane or so
// close to it that the pinhole projection blows up. Only the unsafe
// near-camera PREFIX may be skipped — never reordered, never bridged.
// Membership for sim index i: projectable in front (same rule as
// projectPointWithBasis: depth > 1e-6) AND depth >=
// kMinPathPointDepthBlocks (0.05: below this the 1/depth magnification
// dominates and the point carries no drawable information; the downstream
// blowup guard would drop its segments anyway). Returns maximal runs of
// adjacent visible indices [begin, end) with begin >= skipFrom (the caller
// passes 1 to skip the eye origin). The caller emits segments ONLY between
// adjacent indices inside one run, so a gap (behind/shallow point) never
// invents a connection across it, and later visible runs are still drawn.
// Empty result means nothing projects in front: the caller falls back
// frames (never draws mirrored points). Identical to the old
// break-at-first-behind behavior whenever the whole path is visible.
inline constexpr double kMinPathPointDepthBlocks = 0.05;
struct IndexRun {
    size_t begin = 0;
    size_t end   = 0; // exclusive; end > begin always
};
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
);

// Overlay switches (master, pearl, pearlTime, bow) are loaded from
// config/config.json (optionally edited through ModMenuBE); there are no
// toggle hotkeys or in-game settings panel. Missing keys default to true.
//
// Effective branch visibility (pure, unit-tested): the master gates both
// branches WITHOUT touching per-item prefs, so a per-item OFF survives a
// master off/on cycle (preference restore); each branch additionally needs
// its own gate item held. Trajectory path AND landing marker of a branch
// share the same single gate in the mod layer.
struct OverlayPrefs {
    bool master    = true;
    bool pearl     = true;
    bool pearlTime = true;
    bool bow       = true;
    bool trident   = true;
};
inline bool pearlBranchOn(OverlayPrefs p, bool holdingPearl) noexcept {
    return holdingPearl && p.master && p.pearl;
}
inline bool pearlTimeOn(OverlayPrefs p, bool holdingPearl) noexcept {
    return holdingPearl && p.master && p.pearl && p.pearlTime;
}
inline bool activePearlTimeOn(OverlayPrefs p) noexcept {
    return p.master && p.pearl && p.pearlTime;
}
inline bool bowBranchOn(OverlayPrefs p, bool holdingBowDrawing) noexcept {
    return holdingBowDrawing && p.master && p.bow;
}
inline bool tridentBranchOn(OverlayPrefs p, bool holdingTrident) noexcept {
    return holdingTrident && p.master && p.trident;
}

// Viewport aspect (width/height): a when finite and within [0.25, 4.0],
// otherwise 0.0 ("unknown", so the GUI rect aspect is assumed).
double sanitizeAspect(double a) noexcept;

// Fallback frame when the world-render snapshot is unavailable: pos + forward
// with right/up derived from world-up (world-up cannot represent camera roll).
// fovYDeg is used as-is (the caller passes the already-sanitized FOV).
CameraBasis makeFallbackFrame(Vec3 pos, Vec3 forward, double fovYDeg) noexcept;

// Projection with an explicit camera basis (handles rolled cameras; honors
// the real viewport aspect). Returns behind=true (x/y meaningless) when ANY
// input is invalid — never mirrors or outputs NaN. aspect <= 0 selects the
// GUI rect aspect.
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
);

// Held-item matching. ItemStackBase::getTypeName() is implemented (in the SDK
// sources) as Item::getSerializedName(), i.e. the namespaced id
// ("minecraft:ender_pearl", "minecraft:bow") — verified, not assumed. The
// matchers still tolerate a bare or differently-namespaced id so a future
// serialization change degrades to visible rather than silently hidden.
bool isEnderPearlItem(std::string_view typeName) noexcept;
bool isBowItem(std::string_view typeName) noexcept;
bool isTridentItem(std::string_view typeName) noexcept;

double parseFovDegrees(
    std::vector<std::pair<std::string, std::string>> const& savedProperties,
    double fallback
) noexcept;

} // namespace pearl
