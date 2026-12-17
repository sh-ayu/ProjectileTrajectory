// Standalone unit tests for pearl core (no LeviLamina/game dependency).
// Build: xmake build pearl_tests ; run: xmake run pearl_tests (or the exe).
// Exit code: 0 = all pass, 1 = any failure.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

#include "core/pearl_sim.h"
#include "core/pearl_tracker.h"
#include "mod/BplOverlay.h" // header-only, LeviLamina-free
#include "mod/ConfigPanel.h" // header-only, LeviLamina-free
#include "mod/OverlayRaster.h" // header-only, LeviLamina-free

namespace {

int gFail = 0;
int gPass = 0;

void check(bool cond, char const* name, char const* detail = "") {
    if (cond) {
        ++gPass;
        std::printf("PASS %s\n", name);
    } else {
        ++gFail;
        std::printf("FAIL %s %s\n", name, detail);
    }
}

bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) <= eps; }

// No blocks: pure gravity integration must be exact.
// Order per tick: pos += vel; vel.y -= g.
// After N ticks: x = vx*N, y = vy*N - g*N*(N-1)/2.
void testGravityIntegration() {
    pearl::SimConfig cfg;
    cfg.maxTicks = 40;
    auto res     = pearl::simulateTrajectory(
        {0, 0, 0},
        {1.5, 0.0, 0.0},
        cfg,
        nullptr // no collision predicate
    );
    check(!res.hit, "gravity: no hit without blocks");
    check(res.points.size() == 41, "gravity: maxTicks+1 points");
    if (res.points.size() == 41) {
        auto const& p = res.points[40];
        check(near(p.x, 1.5 * 40), "gravity: x after 40 ticks");
        check(near(p.z, 0.0), "gravity: z stays 0");
        check(near(p.y, -0.025 * 40 * 39 / 2.0), "gravity: y drop matches g*N*(N-1)/2");
    }
}

void testInitialSpeedScaling() {
    pearl::Vec3 v = pearl::initialVelocity({0, 1, 0}, 1.5);
    check(near(v.x, 0.0) && near(v.y, 1.5) && near(v.z, 0.0), "velocity: dir*speed");
    pearl::Vec3 w = pearl::initialVelocity({0, 0, 10}, 1.5); // unnormalized input
    check(near(w.length(), 1.5), "velocity: unnormalized dir normalized");
    pearl::Vec3 z = pearl::initialVelocity({0, 0, 0}, 1.5); // degenerate
    check(near(z.length(), 0.0), "velocity: zero dir gives zero velocity");
}

void testCollisionStopsAtBlock() {
    // Wall plane at x=5: any segment crossing it reports the crossing point.
    auto wall = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if ((a.x < 5.0) != (b.x < 5.0)) {
            double t = (5.0 - a.x) / (b.x - a.x);
            hit      = {5.0, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            return true;
        }
        return false;
    };
    pearl::SimConfig cfg;
    auto res = pearl::simulateTrajectory({0, 1.7, 0}, {1.5, 0.2, 0.0}, cfg, wall);
    check(res.hit, "collision: hit reported");
    if (res.hit) {
        check(near(res.hitPos.x, 5.0, 1e-6), "collision: hitPos on the wall plane");
        check(!res.points.empty() && near(res.points.back().x, 5.0, 1e-6), "collision: last point is hit pos");
        // Points must never go past the wall.
        bool past = false;
        for (auto const& p : res.points)
            if (p.x > 5.0 + 1e-9) past = true;
        check(!past, "collision: no points past the wall");
    }
}

void testNoHitNoMarker() {
    pearl::SimConfig cfg;
    cfg.maxTicks = 10;
    auto res     = pearl::simulateTrajectory(
        {0, 100.0, 0},
        {0.0, 0.0, 1.5},
        cfg,
        [](pearl::Vec3 const&, pearl::Vec3 const&, pearl::Vec3&) { return false; }
    );
    check(!res.hit, "nohit: hit=false means caller must NOT draw a landing marker");
    check(res.points.size() == 11, "nohit: full flight sampled");
}

void testMaxTicksCap() {
    pearl::SimConfig cfg;
    cfg.maxTicks = 7;
    auto res     = pearl::simulateTrajectory(
        {0, 1000.0, 0}, // high up: minY never triggers
        {0.0, 0.0, 0.0}, // zero velocity: only gravity acts
        cfg,
        nullptr
    );
    check(!res.hit, "maxticks: no hit on capped free fall");
    check(res.points.size() == 8, "maxticks: capped at maxTicks+1");
}

void testMinYStopIsNotAHit() {
    pearl::SimConfig cfg;
    cfg.minY     = 0.0;
    cfg.maxTicks = 10000;
    auto res     = pearl::simulateTrajectory({0, 5.0, 0}, {0.0, 0.0, 0.0}, cfg, nullptr);
    check(!res.hit, "miny: falling out of range is not a landing");
    check(!res.points.empty() && res.points.back().y >= 0.0, "miny: stops at/above minY");
}

void testNonPositiveMaxTicksAndBoundaryHit() {
    // Non-positive maxTicks must never underflow reserve() or loop.
    {
        pearl::SimConfig cfg;
        cfg.maxTicks = -5;
        auto res     = pearl::simulateTrajectory({1, 2, 3}, {1.5, 0.0, 0.0}, cfg, nullptr);
        check(!res.hit && res.points.size() == 1, "sim: negative maxTicks returns start point safely");
        cfg.maxTicks = 0;
        auto res0    = pearl::simulateTrajectory({1, 2, 3}, {1.5, 0.0, 0.0}, cfg, nullptr);
        check(!res0.hit && res0.points.size() == 1, "sim: zero maxTicks returns start point safely");
    }
    {
        pearl::ArrowConfig cfg;
        cfg.maxTicks = -5;
        auto res     = pearl::simulateArrowTrajectory({1, 2, 3}, {3.0, 0.0, 0.0}, cfg, nullptr, nullptr);
        check(!res.hit && res.points.size() == 1, "arrow: negative maxTicks returns start point safely");
    }
    // Boundary-crossing tick: a floor right at minY (crossed when pos dips
    // below minY) must still register as a hit, whereas a hit below minY is
    // rejected as out-of-range.
    {
        pearl::SimConfig cfg;
        cfg.minY = 0.0;
        auto floorAtZero = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
            if (a.y >= 0.0 && b.y < 0.0) {
                double t = (0.0 - a.y) / (b.y - a.y);
                hit      = {a.x + (b.x - a.x) * t, 0.0, a.z + (b.z - a.z) * t};
                return true;
            }
            return false;
        };
        auto res = pearl::simulateTrajectory({0, 0.5, 0}, {0.0, -1.5, 0.0}, cfg, floorAtZero);
        check(res.hit && near(res.hitPos.y, 0.0, 1e-9), "sim: boundary-crossing tick still detects in-range hit");
        auto floorBelowMinY = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
            if (a.y >= -0.5 && b.y < -0.5) {
                hit = {0.0, -0.5, 0.0};
                return true;
            }
            return false;
        };
        auto resOut = pearl::simulateTrajectory({0, 0.5, 0}, {0.0, -1.5, 0.0}, cfg, floorBelowMinY);
        check(!resOut.hit, "sim: hit past minY boundary is rejected");
    }
}

void testMaxDistanceStopIsNotAHit() {
    pearl::SimConfig cfg;
    cfg.maxDistance = 5.0;
    cfg.minY        = -100000.0;
    auto res        = pearl::simulateTrajectory({0, 100.0, 0}, {1.5, 0.0, 0.0}, cfg, nullptr);
    check(!res.hit, "maxdist: range cap is not a landing");
}

void testPredicateThrowIsNotAHit() {
    pearl::SimConfig cfg;
    cfg.maxTicks = 5;
    auto res     = pearl::simulateTrajectory(
        {0, 100.0, 0},
        {1.5, 0.0, 0.0},
        cfg,
        [](pearl::Vec3 const&, pearl::Vec3 const&, pearl::Vec3&) -> bool { throw 1; }
    );
    check(!res.hit, "predicate: throwing predicate never fakes a landing");
    check(res.points.size() == 6, "predicate: flight continues after predicate failure");
}

void testDisplayGate() {
    using G = pearl::DisplayGate;
    check(!pearl::shouldShow(G{false, false, false}), "gate: nothing -> hidden");
    check(!pearl::shouldShow(G{true, false, false}), "gate: no world -> hidden");
    check(!pearl::shouldShow(G{true, true, false}), "gate: no pearl (empty/off hand) -> hidden");
    check(!pearl::shouldShow(G{false, true, true}), "gate: no player (menus/loading) -> hidden");
    check(pearl::shouldShow(G{true, true, true}), "gate: player+world+pearl -> shown");
}

pearl::ScreenPoint projectViaFallback(
    pearl::Vec3 world,
    pearl::Vec3 camPos,
    pearl::Vec3 forward,
    double      fovYDeg,
    double      screenW,
    double      screenH
) {
    if (forward.length() < 1e-12) return {};
    pearl::CameraBasis b = pearl::makeFallbackFrame(camPos, forward, fovYDeg);
    return pearl::projectPointWithBasis(world, b.pos, b.right, b.up, b.forward, b.fovYDeg, b.aspect, screenW, screenH);
}

void testProjectionCenter() {
    // Looking down -Z: a point straight ahead projects to screen center.
    auto sp = projectViaFallback({0, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    check(!sp.behind, "project: ahead is not behind");
    check(near(sp.x, 400.0, 1e-6) && near(sp.y, 300.0, 1e-6), "project: ahead maps to center");
    check(!sp.offscreen, "project: center is on screen");
}

void testProjectionBehind() {
    auto sp = projectViaFallback({0, 1.7, 5}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    check(sp.behind, "project: point behind camera flagged (must be skipped, never mirrored)");
}

void testProjectionSides() {
    // Looking down -Z, camera at origin: +X world should appear on +x screen.
    auto r = projectViaFallback({5, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    auto l = projectViaFallback({-5, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    check(!r.behind && !l.behind, "project: side points visible");
    check(r.x > 400.0 && l.x < 400.0, "project: left/right not mirrored");
    // Higher world point appears higher on screen (smaller y).
    auto hi = projectViaFallback({0, 10.0, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    check(hi.y < 300.0, "project: up is up");
}

void testProjectionFovScaling() {
    // Narrower FOV pushes an off-center point farther from center.
    auto wide   = projectViaFallback({5, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 90.0, 800.0, 600.0);
    auto narrow = projectViaFallback({5, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 30.0, 800.0, 600.0);
    check(
        !wide.behind && !narrow.behind && (narrow.x - 400.0) > (wide.x - 400.0),
        "project: narrower FOV magnifies offset"
    );
}

void testProjectionDegenerate() {
    auto a = projectViaFallback({0, 0, 0}, {0, 0, 0}, {0, 0, 0}, 60.0, 800.0, 600.0);
    check(a.behind, "project: zero view dir is behind (hidden)");
    auto b = projectViaFallback({0, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 0.0, 0.0);
    check(b.behind, "project: zero screen size is behind (hidden)");
}

void testLookingStraightUp() {
    // Degenerate basis (forward parallel to world up) must not NaN.
    auto sp = projectViaFallback({0, 10.0, 0.01}, {0, 1.7, 0}, {0, 1, 0}, 60.0, 800.0, 600.0);
    check(!sp.behind, "project: looking straight up still projects");
    check(std::isfinite(sp.x) && std::isfinite(sp.y), "project: no NaN looking straight up");
}

void testIsEnderPearlItem() {
    check(pearl::isEnderPearlItem("minecraft:ender_pearl"), "item: namespaced id matches");
    check(pearl::isEnderPearlItem("ender_pearl"), "item: bare id tolerated");
    check(pearl::isEnderPearlItem("custom:ender_pearl"), "item: other namespace tolerated");
    check(!pearl::isEnderPearlItem("minecraft:snowball"), "item: snowball rejected");
    check(!pearl::isEnderPearlItem(""), "item: empty rejected");
    check(!pearl::isEnderPearlItem("minecraft:ender_pearl_block"), "item: suffix lookalike rejected");
    check(!pearl::isEnderPearlItem("minecraft:ENDER_PEARL"), "item: case-sensitive");
}

void testParseFov() {
    using P = std::pair<std::string, std::string>;
    check(
        near(pearl::parseFovDegrees({P{"fov", "70"}}, 60.0), 70.0),
        "fov: plain integer value"
    );
    check(
        near(pearl::parseFovDegrees({P{"fov", "90.5"}}, 60.0), 90.5),
        "fov: float value"
    );
    check(
        near(pearl::parseFovDegrees({P{"a", "abc"}, P{"b", "80"}}, 60.0), 80.0),
        "fov: skips non-numeric, takes first valid"
    );
    check(
        near(pearl::parseFovDegrees({}, 60.0), 60.0),
        "fov: empty falls back"
    );
    check(
        near(pearl::parseFovDegrees({P{"fov", "5"}}, 60.0), 60.0),
        "fov: too small rejected"
    );
    check(
        near(pearl::parseFovDegrees({P{"fov", "200"}}, 60.0), 60.0),
        "fov: too large rejected"
    );
    check(
        near(pearl::parseFovDegrees({P{"fov", "nan"}}, 60.0), 60.0),
        "fov: NaN rejected"
    );
}

void testVerticalArcNotTruncated() {
    // Straight-up throw from y=100 over a ground plane at y=0: apex +45 at
    // 60 ticks, lands ~168 ticks later. Default caps must not truncate it.
    auto ground = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if ((a.y > 0.0) != (b.y > 0.0) && b.y <= a.y) {
            double t = (0.0 - a.y) / (b.y - a.y);
            hit      = {a.x + (b.x - a.x) * t, 0.0, a.z + (b.z - a.z) * t};
            return true;
        }
        return false;
    };
    pearl::SimConfig cfg; // defaults: 300 ticks, 400 blocks
    auto res = pearl::simulateTrajectory({0, 100.0, 0}, {0.0, 1.5, 0.0}, cfg, ground);
    check(res.hit, "arc: vertical throw lands (not truncated)");
    if (res.hit) {
        check(near(res.hitPos.y, 0.0, 1e-6), "arc: landing on the ground plane");
        check(near(res.hitPos.x, 0.0, 1e-6), "arc: no horizontal drift");
    }
    check(res.points.size() > 101, "arc: flight exceeds the old 100-tick cap");

    // Same arc under the OLD caps truncates mid-air: documents why they grew.
    pearl::SimConfig old;
    old.maxTicks    = 100;
    old.maxDistance = 160.0;
    auto truncated  = pearl::simulateTrajectory({0, 100.0, 0}, {0.0, 1.5, 0.0}, old, ground);
    check(!truncated.hit, "arc: old caps truncate the same throw (no bogus marker)");
}

void testFlatHighThrowNotTruncated() {
    // REGRESSION: a flat throw from build limit (y=320) to the floor
    // (y=-64) travels ~264 blocks sideways (~466 blocks 3D displacement)
    // and lands on tick ~176 — inside the 300-tick cap but past the old
    // 400-block distance ceiling, which cut it mid-air before any ground
    // contact (no marker). The 1024-block ceiling keeps it.
    auto ground = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if (a.y > -64.0 && b.y <= -64.0) {
            double t = (-64.0 - a.y) / (b.y - a.y);
            hit      = {a.x + (b.x - a.x) * t, -64.0, a.z + (b.z - a.z) * t};
            return true;
        }
        return false;
    };
    pearl::SimConfig cfg; // defaults: 300 ticks, 1024 blocks
    auto res = pearl::simulateTrajectory({0, 320.0, 0}, {1.5, 0.0, 0.0}, cfg, ground);
    check(res.hit, "flathigh: flat throw from y=320 lands on y=-64 (not truncated)");
    if (res.hit) {
        check(near(res.hitPos.y, -64.0, 1e-6), "flathigh: landing at the floor");
        // Exact crossing between tick 175 (262.5, -60.625) and tick 176
        // (264.0, -65.0): t = 3.375/4.375, x = 262.5 + 1.5*t.
        check(near(res.hitPos.x, 263.657142857, 1e-6), "flathigh: landing x matches tick-175/176 crossing");
        double dx   = res.hitPos.x - 0.0;
        double dy   = res.hitPos.y - 320.0;
        double disp = std::sqrt(dx * dx + dy * dy);
        check(disp > 400.0, "flathigh: 3D displacement exceeds the old 400-block ceiling");
        check(near(disp, 465.8, 0.5), "flathigh: 3D displacement is ~466 blocks");
        check(disp < 1024.0, "flathigh: 3D displacement fits the new ceiling");
    }
    check(res.points.size() > 162, "flathigh: flight survives past tick 161 (old distance cut)");
    check(res.points.size() <= 301, "flathigh: flight still within the unchanged 300-tick cap");

    // Same throw under the prior distance limit truncates mid-air: the
    // tick cap alone (300) would have been enough, the distance cap cut it.
    pearl::SimConfig old;
    old.maxTicks    = 300;
    old.maxDistance = 400.0;
    auto truncated  = pearl::simulateTrajectory({0, 320.0, 0}, {1.5, 0.0, 0.0}, old, ground);
    check(!truncated.hit, "flathigh: old 400-block ceiling truncates the same throw (no bogus marker)");
}

void testFlatHighArrowShotNotTruncated() {
    // Bow companion: a flat full-charge arrow (speed 3.0) from y=320 to
    // y=-64. Air drag shortens the sideways travel (~234 blocks, ~450
    // blocks 3D, ~155 ticks) but it still clears the old 400-block
    // ceiling, so the same truncation applied to arrows.
    auto ground = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if (a.y > -64.0 && b.y <= -64.0) {
            double t = (-64.0 - a.y) / (b.y - a.y);
            hit      = {a.x + (b.x - a.x) * t, -64.0, a.z + (b.z - a.z) * t};
            return true;
        }
        return false;
    };
    pearl::ArrowConfig cfg; // defaults: 300 ticks, 1024 blocks
    auto res = pearl::simulateArrowTrajectory({0, 320.0, 0}, {3.0, 0.0, 0.0}, cfg, ground, nullptr);
    check(res.hit, "flathigh-arrow: flat full-charge arrow from y=320 lands (not truncated)");
    if (res.hit) {
        check(near(res.hitPos.y, -64.0, 1e-6), "flathigh-arrow: landing at the floor");
        double dx   = res.hitPos.x - 0.0;
        double dy   = res.hitPos.y - 320.0;
        double disp = std::sqrt(dx * dx + dy * dy);
        check(disp > 400.0, "flathigh-arrow: 3D displacement exceeds the old 400-block ceiling");
        check(disp < 1024.0, "flathigh-arrow: 3D displacement fits the new ceiling");
    }
    check(res.points.size() <= 301, "flathigh-arrow: flight still within the unchanged 300-tick cap");

    pearl::ArrowConfig old;
    old.maxTicks    = 300;
    old.maxDistance = 400.0;
    auto truncated  = pearl::simulateArrowTrajectory({0, 320.0, 0}, {3.0, 0.0, 0.0}, old, ground, nullptr);
    check(!truncated.hit, "flathigh-arrow: old 400-block ceiling truncates the same shot");
}

void testTallDropNotTruncated() {
    // 384-block drop (y=320 to y=-64) with initial downward speed: ~125
    // ticks, within the new caps but far past the old ones.
    auto ground = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if (a.y > -64.0 && b.y <= -64.0) {
            double t = (-64.0 - a.y) / (b.y - a.y);
            hit      = {a.x + (b.x - a.x) * t, -64.0, a.z + (b.z - a.z) * t};
            return true;
        }
        return false;
    };
    pearl::SimConfig cfg;
    auto res = pearl::simulateTrajectory({0, 320.0, 0}, {0.0, -1.5, 0.0}, cfg, ground);
    check(res.hit, "drop: tall drop lands (not truncated)");
    if (res.hit) check(near(res.hitPos.y, -64.0, 1e-6), "drop: landing at the floor");

    pearl::SimConfig old;
    old.maxTicks    = 100;
    old.maxDistance = 160.0;
    auto truncated  = pearl::simulateTrajectory({0, 320.0, 0}, {0.0, -1.5, 0.0}, old, ground);
    check(!truncated.hit, "drop: old caps truncate the same drop (no bogus marker)");
}

void testTrident() {
    check(pearl::isTridentItem("minecraft:trident"), "tridentitem: namespaced id matches");
    check(pearl::isTridentItem("trident"), "tridentitem: bare id tolerated");
    check(pearl::isTridentItem("custom:trident"), "tridentitem: other namespace tolerated");
    check(!pearl::isTridentItem("minecraft:trident_block"), "tridentitem: suffix lookalike rejected");
    check(!pearl::isTridentItem("minecraft:bow"), "tridentitem: bow rejected");
    check(!pearl::isTridentItem(""), "tridentitem: empty rejected");

    pearl::TridentConfig cfg;
    check(near(cfg.gravity, 0.10) && near(cfg.basePower, 4.0) && near(cfg.airDrag, 0.99)
              && near(cfg.liquidDrag, 0.99) && near(cfg.eyeOffsetY, -0.1),
          "tridentcfg: research values pinned");
    auto const vel = pearl::tridentInitialVelocity({0.0, 0.0, -1.0}, cfg.basePower);
    check(near(vel.length(), 4.0), "tridentvel: full power 4.0");

    cfg.maxTicks = 2;
    auto const air = pearl::simulateTridentTrajectory({0, 0, 0}, {4.0, 0.0, 0.0}, cfg, nullptr, nullptr);
    auto const liquid = pearl::simulateTridentTrajectory({0, 0, 0}, {4.0, 0.0, 0.0}, cfg, nullptr,
                                                         [](pearl::Vec3 const&) { return true; });
    check(air.points.size() == 3, "tridentdrag: start + 2 ticks");
    if (air.points.size() == 3) {
        check(near(air.points[1].x, 4.0 * 0.99) && near(air.points[1].y, -0.10),
              "tridentdrag: tick 1 drag, gravity 0.10, move");
        check(near(air.points[2].y, -0.10 + (-0.10 * 0.99 - 0.10), 1e-9),
              "tridentdrag: tick 2 compounds gravity");
    }
    // thrown_trident liquid_inertia is 0.99 like air inertia: no water slowdown.
    check(liquid.points.size() == air.points.size()
              && near(liquid.points.back().x, air.points.back().x)
              && near(liquid.points.back().y, air.points.back().y),
          "tridentdrag: liquid drag matches air drag (no slowdown)");

    auto const wall = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if (a.z > -10.0 && b.z <= -10.0) {
            double const t = (-10.0 - a.z) / (b.z - a.z);
            hit = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, -10.0};
            return true;
        }
        return false;
    };
    pearl::TridentConfig wallCfg;
    auto const hit = pearl::simulateTridentTrajectory({0, 2, 0}, {0.0, 0.0, -4.0}, wallCfg, wall);
    check(hit.hit && near(hit.hitPos.z, -10.0) && hit.hitTicks > 0.0,
          "trident: wall hit reports hit point and sub-tick time");
}

void testIsBowItem() {
    check(pearl::isBowItem("minecraft:bow"), "bowitem: namespaced id matches");
    check(pearl::isBowItem("bow"), "bowitem: bare id tolerated");
    check(pearl::isBowItem("custom:bow"), "bowitem: other namespace tolerated");
    check(!pearl::isBowItem("minecraft:crossbow"), "bowitem: crossbow rejected");
    check(!pearl::isBowItem("minecraft:arrow"), "bowitem: arrow rejected");
    check(!pearl::isBowItem("minecraft:ender_pearl"), "bowitem: pearl rejected");
    check(!pearl::isBowItem(""), "bowitem: empty rejected");
    check(!pearl::isBowItem("minecraft:bow_puller"), "bowitem: suffix lookalike rejected");
}

void testBowGate() {
    using G = pearl::BowDisplayGate;
    check(!pearl::shouldShowBow(G{false, false, false, false}), "bowgate: nothing -> hidden");
    check(!pearl::shouldShowBow(G{true, false, true, true}), "bowgate: no world -> hidden");
    check(!pearl::shouldShowBow(G{true, true, false, false}), "bowgate: empty hand -> hidden");
    check(!pearl::shouldShowBow(G{true, true, true, false}), "bowgate: bow held but NOT drawing -> hidden");
    check(!pearl::shouldShowBow(G{true, true, false, true}), "bowgate: drawing flag without bow held -> hidden");
    check(!pearl::shouldShowBow(G{false, true, true, true}), "bowgate: no player -> hidden");
    check(pearl::shouldShowBow(G{true, true, true, true}), "bowgate: player+world+bow+drawing -> shown");
}

void testBowGatePearlRegression() {
    // Bow gating must not leak into the pearl gate (and vice versa).
    using G = pearl::DisplayGate;
    check(pearl::shouldShow(G{true, true, true}), "pearl-regression: pearl gate still shows");
    check(!pearl::shouldShow(G{true, true, false}), "pearl-regression: no pearl still hidden (bow state irrelevant)");
    using B = pearl::BowDisplayGate;
    check(!pearl::shouldShowBow(B{true, true, false, false}), "pearl-regression: pearl held is not a bow draw");
}

void testBowChargePower() {
    // x = clamp(used/20, 0, 1); power = (x*x + 2*x)/3, floored at 0.1
    // (floor is Java-parity inference, NOT proven Bedrock — pinned here so a
    // future correction updates this test knowingly).
    check(near(pearl::bowChargePower(0), 0.1), "charge: 0 ticks -> min 0.1 (inferred)");
    check(near(pearl::bowChargePower(-5), 0.1), "charge: negative -> min 0.1");
    check(near(pearl::bowChargePower(1), 0.1), "charge: 1 tick still at min 0.1");
    check(near(pearl::bowChargePower(10), (0.25 + 1.0) / 3.0), "charge: 10 ticks -> (0.25+1)/3");
    check(near(pearl::bowChargePower(20), 1.0), "charge: 20 ticks -> full 1.0");
    check(near(pearl::bowChargePower(40), 1.0), "charge: overdraw clamps at 1.0");
    check(near(pearl::bowChargePower(5), (0.0625 + 0.5) / 3.0), "charge: 5 ticks -> (0.0625+0.5)/3");
}

void testArrowInitialVelocity() {
    pearl::ArrowConfig cfg; // basePower 3.0
    pearl::Vec3 v = pearl::arrowInitialVelocity({0, 0, -1}, 1.0, cfg.basePower);
    check(near(v.length(), 3.0), "arrowvel: full charge -> speed 3.0");
    pearl::Vec3 w = pearl::arrowInitialVelocity({0, 0, -1}, 0.5, cfg.basePower);
    check(near(w.length(), 1.5), "arrowvel: half charge -> speed 1.5");
    pearl::Vec3 m = pearl::arrowInitialVelocity({0, 0, -1}, 0.1, cfg.basePower);
    check(near(m.length(), 0.3), "arrowvel: min charge -> speed 0.3");
    pearl::Vec3 z = pearl::arrowInitialVelocity({0, 0, 0}, 1.0, cfg.basePower);
    check(near(z.length(), 0.0), "arrowvel: zero dir gives zero velocity");
}

void testArrowDragSteps() {
    // Exact tick order under test: vel *= drag; vel.y -= g; pos += vel.
    // v0 = (3, 0, 0), drag .99, g .05:
    //   tick 1: vel = (2.97, -0.05, 0), pos = start + vel.
    //   tick 2: vel = (2.9403, -0.0995, 0), pos accumulates.
    pearl::ArrowConfig cfg;
    cfg.maxTicks = 2;
    auto res     = pearl::simulateArrowTrajectory(
        {0, 0, 0},
        {3.0, 0.0, 0.0},
        cfg,
        nullptr,
        nullptr
    );
    check(!res.hit, "arrowdrag: no hit without blocks");
    check(res.points.size() == 3, "arrowdrag: start + 2 ticks");
    if (res.points.size() == 3) {
        check(
            near(res.points[1].x, 3.0 * 0.99) && near(res.points[1].y, -0.05),
            "arrowdrag: tick 1 applies drag then gravity then moves"
        );
        check(
            near(res.points[2].x, 3.0 * 0.99 + 3.0 * 0.99 * 0.99, 1e-9)
                && near(res.points[2].y, -0.05 + (-0.05 * 0.99 - 0.05), 1e-9),
            "arrowdrag: tick 2 compounds drag on all axes"
        );
    }
}

void testArrowLiquidDrag() {
    // Same launch, always-liquid vs never-liquid: liquid (.6) must decay
    // horizontal speed far faster than air (.99).
    pearl::ArrowConfig cfg;
    cfg.maxTicks = 5;
    auto air    = pearl::simulateArrowTrajectory({0, 50.0, 0}, {3.0, 0.5, 0.0}, cfg, nullptr, nullptr);
    auto liquid = pearl::simulateArrowTrajectory(
        {0, 50.0, 0},
        {3.0, 0.5, 0.0},
        cfg,
        nullptr,
        [](pearl::Vec3 const&) { return true; }
    );
    check(air.points.size() == 6 && liquid.points.size() == 6, "arrowliquid: both flights fully sampled");
    if (air.points.size() == 6 && liquid.points.size() == 6) {
        check(liquid.points.back().x < air.points.back().x, "arrowliquid: liquid drag shortens flight");
        // Exact: tick1 liquid vel.x = 3*.6 = 1.8 vs air 2.97.
        check(near(liquid.points[1].x, 1.8) && near(air.points[1].x, 2.97), "arrowliquid: tick-1 drag values exact");
    }
}

void testArrowLiquidPredicateThrow() {
    pearl::ArrowConfig cfg;
    cfg.maxTicks = 3;
    auto res     = pearl::simulateArrowTrajectory(
        {0, 50.0, 0},
        {3.0, 0.0, 0.0},
        cfg,
        nullptr,
        [](pearl::Vec3 const&) -> bool { throw 1; }
    );
    check(!res.hit, "arrowliquid-throw: throwing predicate never fakes a landing");
    check(res.points.size() == 4, "arrowliquid-throw: flight continues on air drag after predicate failure");
}

void testArrowNoHitNoMarker() {
    pearl::ArrowConfig cfg;
    cfg.maxTicks = 10;
    auto res     = pearl::simulateArrowTrajectory(
        {0, 100.0, 0},
        {0.0, 0.0, 3.0},
        cfg,
        [](pearl::Vec3 const&, pearl::Vec3 const&, pearl::Vec3&) { return false; }
    );
    check(!res.hit, "arrownohit: hit=false means caller must NOT draw a landing marker");
}

void testArrowWallHit() {
    auto wall = [](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
        if ((a.x < 5.0) != (b.x < 5.0)) {
            double t = (5.0 - a.x) / (b.x - a.x);
            hit      = {5.0, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            return true;
        }
        return false;
    };
    pearl::ArrowConfig cfg;
    auto res = pearl::simulateArrowTrajectory({0, 10.0, 0}, {3.0, 0.0, 0.0}, cfg, wall);
    check(res.hit, "arrowhit: wall stops the arrow");
    if (res.hit) check(near(res.hitPos.x, 5.0, 1e-6), "arrowhit: hitPos on the wall plane");
}

void testArrowEyeOffset() {
    // The mod layer spawns arrows at eye + eyeOffsetY; the constant itself is
    // pinned here (Bedrock research value, unverified in-game).
    pearl::ArrowConfig cfg;
    check(near(cfg.eyeOffsetY, -0.1), "arroweye: default eye offset is -0.1");
    check(near(cfg.gravity, 0.05), "arrowcfg: default gravity is 0.05");
    check(near(cfg.basePower, 3.0), "arrowcfg: default base power is 3.0");
    check(near(cfg.airDrag, 0.99), "arrowcfg: default air drag is 0.99");
    check(near(cfg.liquidDrag, 0.6), "arrowcfg: default liquid drag is 0.6");
}

// ---- Overlay rasteriser (mod/OverlayRaster.h): geometry + cost bounds ----
// Screen size is a typical GUI-scaled HUD (UI units).
constexpr double kSW = 480.0, kSH = 270.0;

// Rects from ONE segment, in emission order: consecutive runs must abut along
// the major axis (no gap, no overlap) and overlap/touch across it.
bool runsContinuous(std::vector<pearloverlay::Rect> const& r) {
    for (size_t i = 1; i < r.size(); ++i) {
        auto const& a = r[i - 1];
        auto const& b = r[i];
        if (a.horiz != b.horiz) return false;
        float const e = 1e-3f;
        if (a.horiz) {
            bool abut = std::fabs(a.x1 - b.x0) < e || std::fabs(a.x0 - b.x1) < e;
            if (!abut || std::max(a.y0, b.y0) > std::min(a.y1, b.y1) + e) return false;
        } else {
            bool abut = std::fabs(a.y1 - b.y0) < e || std::fabs(a.y0 - b.y1) < e;
            if (!abut || std::max(a.x0, b.x0) > std::min(a.x1, b.x1) + e) return false;
        }
    }
    return true;
}

void testRasterAxisAlignedIsOneRect() {
    std::vector<pearloverlay::Rect> out;
    auto st = pearloverlay::rasterSegments({{10, 100, 0.5, 400, 100, 0.5}}, kSW, kSH, 400, false, out);
    check(st.emitted == 1 && out.size() == 1, "raster: horizontal edge is one rect");
    check(near(out[0].x0, 10, 1e-4) && near(out[0].x1, 400, 1e-4) && near(out[0].y0, 99.5, 1e-4)
              && near(out[0].y1, 100.5, 1e-4),
          "raster: horizontal rect spans exactly the edge, 1 unit thick");
    out.clear();
    st = pearloverlay::rasterSegments({{200, 5, 0.5, 200, 260, 0.5}}, kSW, kSH, 400, false, out);
    check(st.emitted == 1 && !out[0].horiz, "raster: vertical edge is one rect");
}

void testRasterOffscreenCostsNothing() {
    std::vector<pearloverlay::Rect> out;
    auto st = pearloverlay::rasterSegments({{-2000, -500, 0.5, -1000, -50, 0.5}}, kSW, kSH, 400, false, out);
    check(st.emitted == 0 && st.loopIterations == 0, "raster: offscreen segment: 0 rects, 0 iterations");
    // Long horizontal segment through the screen: clipped before iterating.
    out.clear();
    st = pearloverlay::rasterSegments({{-1400, 135, 0.5, 1880, 135, 0.5}}, kSW, kSH, 400, false, out);
    check(st.emitted == 1 && out[0].x0 > -3.0f && out[0].x1 < 483.0f,
          "raster: long segment clipped to screen margin, one rect");
}

void testRasterNearTargetHugeFace() {
    // Aiming close: the hit face's corners project far off screen, the face
    // encloses the whole screen and no edge crosses it.
    double const quad[4][2] = {{-1e6, -3e5}, {1e6, -2e5}, {9e5, 8e5}, {-1e6, 7e5}};
    std::vector<pearloverlay::Seg> edges;
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        edges.push_back({quad[i][0], quad[i][1], 0.5, quad[j][0], quad[j][1], 0.5});
    }
    std::vector<pearloverlay::Rect> out;
    auto st = pearloverlay::rasterSegments(edges, kSW, kSH, 400, false, out);
    check(st.emitted == 0 && st.loopIterations == 0, "raster: huge offscreen face edges cost 0 iterations");
    std::vector<pearloverlay::Rect> fill;
    int n = pearloverlay::scanFillConvex(fill, quad, 4, kSW, kSH, 120);
    bool full = n > 0 && n <= 120;
    for (auto const& r : fill) full = full && near(r.x0, 0, 1e-4) && near(r.x1, kSW, 1e-4);
    check(full, "raster: face enclosing screen fills full width in <= 120 strips");

    // Huge face whose edges DO cross the screen diagonally: bounded by budget.
    // Edges 1 and 3 run at 45 degrees through the screen (y = x+50, y = x-150).
    double const q2[4][2] = {{-5e4, -5e4 + 50}, {5e4, 5e4 + 50}, {5e4 + 100, 5e4 - 50}, {-5e4 + 100, -5e4 - 50}};
    edges.clear();
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        edges.push_back({q2[i][0], q2[i][1], 0.5, q2[j][0], q2[j][1], 0.5});
    }
    out.clear();
    st = pearloverlay::rasterSegments(edges, kSW, kSH, 400, false, out);
    check(st.emitted <= 400 && st.loopIterations <= 400 && st.emitted > 0,
          "raster: huge diagonal near-target edges stay within the 400 budget");
}

void testRasterShallowDiagonalUsesRuns() {
    std::vector<pearloverlay::Rect> out;
    auto st = pearloverlay::rasterSegments({{0, 100, 0.5, 400, 120, 0.5}}, kSW, kSH, 400, false, out);
    check(st.emitted <= 41 && st.emitted >= 2, "raster: shallow diagonal uses long runs (<=41 vs 400 steps)");
    check(runsContinuous(out), "raster: shallow diagonal runs are continuous");
    bool thin = true;
    for (auto const& r : out) thin = thin && near(r.y1 - r.y0, 1.0, 1e-3);
    check(thin, "raster: shallow diagonal keeps its 1-unit thickness");
}

void testRasterBudgetKeepsContinuity() {
    std::vector<pearloverlay::Rect> out;
    auto st = pearloverlay::rasterSegments({{0, 0, 0.5, 260, 260, 0.5}}, kSW, kSH, 50, false, out);
    check(st.idealRuns > 50 && st.emitted == 50, "raster: over-budget segment coarsened to exactly the budget");
    check(runsContinuous(out), "raster: coarsened runs remain continuous (no gaps)");
    // Many segments, small budget: hard cap holds.
    std::vector<pearloverlay::Seg> many;
    for (int i = 0; i < 300; ++i) many.push_back({0.0 + i, 0.0, 1.0, 1.0 + i, 260.0, 1.0});
    out.clear();
    st = pearloverlay::rasterSegments(many, kSW, kSH, 120, true, out);
    check(st.emitted <= 120 && st.loopIterations <= 120, "raster: 300 segments never exceed a 120 budget");
}

void testRasterBlowupGuardPreserved() {
    std::vector<pearloverlay::Rect> out;
    // Unclipped major length > 4*(sw+sh): path segments are dropped (guard),
    // face edges (guard off) are clipped and drawn.
    pearloverlay::Seg s{-2000, 135, 1.0, 2000, 135, 1.0};
    auto st = pearloverlay::rasterSegments({s}, kSW, kSH, 500, true, out);
    check(st.emitted == 0, "raster: near-plane blow-up segment dropped for the path");
    st = pearloverlay::rasterSegments({s}, kSW, kSH, 500, false, out);
    check(st.emitted == 1, "raster: same segment drawn (clipped) for a face edge");
}

void testRasterTaperPreserved() {
    // Path half width interpolates along the segment (depth taper).
    std::vector<pearloverlay::Rect> out;
    pearloverlay::rasterSegments({{100, 100, 2.0, 100, 200, 0.6}}, kSW, kSH, 500, true, out);
    check(out.size() == 1 && near(out[0].x1 - out[0].x0, 2.6, 1e-3),
          "raster: axis-aligned run uses mid-run half width (taper kept)");
}

void testScanFillStaysInsideFace() {
    // Diamond: half width at y is 160 * (1 - |y - 135| / 125).
    double const d[4][2] = {{240, 10}, {400, 135}, {240, 260}, {80, 135}};
    std::vector<pearloverlay::Rect> fill;
    int  n      = pearloverlay::scanFillConvex(fill, d, 4, kSW, kSH, 120);
    bool inside = n > 0 && n <= 120;
    for (auto const& r : fill) {
        for (double y : {static_cast<double>(r.y0), static_cast<double>(r.y1)}) {
            double hw = 160.0 * (1.0 - std::fabs(y - 135.0) / 125.0);
            inside    = inside && r.x0 >= 240.0 - hw - 1e-3 && r.x1 <= 240.0 + hw + 1e-3;
        }
    }
    check(inside, "scanfill: every strip lies inside the face (no spill onto neighbours)");
    bool abut = true;
    for (size_t i = 1; i < fill.size(); ++i) abut = abut && fill[i].y0 >= fill[i - 1].y1 - 1e-3f;
    check(abut, "scanfill: strips never overlap vertically (even translucency)");
}

void testBasisCenter() {
    // Orthonormal basis, looking down -Z: straight-ahead maps to center.
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto sp = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(!sp.behind, "basis: ahead is not behind");
    check(near(sp.x, 400.0, 1e-6) && near(sp.y, 300.0, 1e-6), "basis: ahead maps to center");
    check(!sp.offscreen, "basis: center is on screen");
}

void testBasisRightUp() {
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto right = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    auto left  = pearl::projectPointWithBasis({-5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(!right.behind && !left.behind, "basis: side points visible");
    check(right.x > 400.0 && left.x < 400.0, "basis: +right vector appears on +x screen");
    auto hi = pearl::projectPointWithBasis({0, 10.0, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(hi.y < 300.0, "basis: +up vector appears higher (smaller y)");
    auto lo = pearl::projectPointWithBasis({0, -6.0, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(lo.y > 300.0, "basis: -up vector appears lower (larger y)");
}

void testBasisFovScaling() {
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto wide   = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 90.0, 0.0, 800.0, 600.0);
    auto narrow = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 30.0, 0.0, 800.0, 600.0);
    check(
        !wide.behind && !narrow.behind && (narrow.x - 400.0) > (wide.x - 400.0),
        "basis: narrower FOV magnifies offset"
    );
}

void testBasisAspect() {
    // Same off-axis point, GUI 800x600 (aspect 1.333). A wider real viewport
    // (aspect 2.0) compresses the horizontal offset; an unknown aspect (<= 0)
    // reproduces the legacy mapping exactly.
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto gui   = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    auto wide  = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 2.0, 800.0, 600.0);
    auto tall  = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 1.0, 800.0, 600.0);
    check(!gui.behind && !wide.behind && !tall.behind, "basis: aspect variants visible");
    check((wide.x - 400.0) < (gui.x - 400.0) && (gui.x - 400.0) < (tall.x - 400.0),
          "basis: wider viewport aspect compresses horizontal offset");
    check(near(wide.y, gui.y, 1e-9), "basis: aspect never affects the vertical mapping");
    auto legacy = projectViaFallback({5, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    check(near(gui.x, legacy.x, 1e-9) && near(gui.y, legacy.y, 1e-9),
          "basis: unknown aspect matches the fallback frame");
}

void testBasisRoll() {
    // 90-degree camera roll about the view axis: screen-right is world-up,
    // screen-up is world -X. A world +X point must appear BELOW center
    // (fallback world-up frame would put it to the RIGHT of center).
    pearl::Vec3 r{0, 1, 0}, u{-1, 0, 0}, f{0, 0, -1};
    check(pearl::isValidCameraBasis(r, u, f), "basis: rolled frame is valid");
    auto sp = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(!sp.behind, "basis: rolled projection visible");
    check(near(sp.x, 400.0, 1e-6) && sp.y > 300.0, "basis: roll rotates the mapping (world +X appears below center)");
    auto legacy = projectViaFallback({5, 1.7, -10}, {0, 1.7, 0}, {0, 0, -1}, 60.0, 800.0, 600.0);
    check(legacy.x > 400.0 && near(legacy.y, 300.0, 1e-6), "basis: fallback world-up frame cannot represent roll (control)");
}

void testBasisInvalid() {
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto z = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, {0, 0, 0}, u, f, 60.0, 0.0, 800.0, 600.0);
    check(z.behind, "basis: zero right vector is behind (caller must fall back)");
    auto p = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, r, r, f, 60.0, 0.0, 800.0, 600.0);
    check(p.behind, "basis: right parallel to up is behind (not a frame)");
    auto skewed = pearl::projectPointWithBasis(
        {0, 1.7, -10}, {0, 1.7, 0}, r, pearl::Vec3{0.5, 0.5, 0.0}.normalized(), f, 60.0, 0.0, 800.0, 600.0
    );
    check(skewed.behind, "basis: non-perpendicular up is behind");
    auto nan = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, pearl::Vec3{1, 0, std::nan("")}, u, f, 60.0, 0.0, 800.0, 600.0);
    check(nan.behind, "basis: NaN component is behind");
    auto fov = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 2.0, 0.0, 800.0, 600.0);
    check(fov.behind, "basis: insane FOV is behind (below the zoom range)");
    auto scr = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 0.0, 0.0);
    check(scr.behind, "basis: zero screen size is behind");
    auto asp = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, std::nan(""), 800.0, 600.0);
    check(asp.behind, "basis: NaN aspect is behind");
    check(!pearl::isValidCameraBasis({0, 0, 0}, u, f), "basis-valid: zero right rejected");
    check(!pearl::isValidCameraBasis(r, u, {0, 0, -10}), "basis-valid: far-from-unit forward rejected");
    check(pearl::isValidCameraBasis(r * 1.5, u, f), "basis-valid: mildly unnormalized axes tolerated");
}

void testBasisBehindAndOffscreen() {
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto back = pearl::projectPointWithBasis({0, 1.7, 5}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(back.behind, "basis: point behind camera flagged (must be skipped, never mirrored)");
    auto far = pearl::projectPointWithBasis({500, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(!far.behind && far.offscreen && far.x > 800.0, "basis: far-side point flagged offscreen");
}

void testSanitizeFovAspect() {
    check(near(pearl::sanitizeFovDegrees(70.0, 60.0), 70.0), "sanitize: sane FOV kept");
    check(near(pearl::sanitizeFovDegrees(5.0, 60.0), 60.0), "sanitize: too-small FOV falls back");
    check(near(pearl::sanitizeFovDegrees(200.0, 60.0), 60.0), "sanitize: too-large FOV falls back");
    check(near(pearl::sanitizeFovDegrees(std::nan(""), 60.0), 60.0), "sanitize: NaN FOV falls back");
    check(near(pearl::sanitizeFovDegrees(1.2, 60.0), 60.0), "sanitize: radian-scale value falls back (degrees assumed)");
    check(near(pearl::sanitizeAspect(1.777), 1.777), "sanitize: sane aspect kept");
    check(near(pearl::sanitizeAspect(0.0), 0.0), "sanitize: zero aspect means unknown");
    check(near(pearl::sanitizeAspect(-1.0), 0.0), "sanitize: negative aspect means unknown");
    check(near(pearl::sanitizeAspect(100.0), 0.0), "sanitize: absurd aspect means unknown");
    check(near(pearl::sanitizeAspect(std::nan("")), 0.0), "sanitize: NaN aspect means unknown");
}

void testSanitizeZoomFov() {
    // Live hold-zoom path: 3-10 degree magnifications are legitimate and must
    // be kept; garbage still falls back to the option FOV. The UI slider path
    // (sanitizeFovDegrees, [10, 170]) is unchanged — see testSanitizeFovAspect.
    check(near(pearl::sanitizeZoomFovDegrees(9.0, 60.0), 9.0), "zoomsanitize: hold-zoom 9 deg kept");
    check(near(pearl::sanitizeZoomFovDegrees(3.0, 60.0), 3.0), "zoomsanitize: 3 deg lower bound kept");
    check(near(pearl::sanitizeZoomFovDegrees(60.0, 70.0), 60.0), "zoomsanitize: normal FOV kept");
    check(near(pearl::sanitizeZoomFovDegrees(2.9, 60.0), 60.0), "zoomsanitize: below 3 deg falls back");
    check(near(pearl::sanitizeZoomFovDegrees(200.0, 60.0), 60.0), "zoomsanitize: too-large FOV falls back");
    check(near(pearl::sanitizeZoomFovDegrees(std::nan(""), 60.0), 60.0), "zoomsanitize: NaN falls back");
}

void testSelectEffectiveFov() {
    // Single scalar for path AND face: live zoom when usable, else the
    // already-sanitized option FOV (which is also the no-reading fallback).
    check(near(pearl::selectEffectiveFov(false, 9.0, 70.0), 70.0), "zoomselect: no reading keeps the option FOV");
    check(near(pearl::selectEffectiveFov(true, 9.0, 70.0), 9.0), "zoomselect: usable hold-zoom wins over the option");
    check(near(pearl::selectEffectiveFov(true, 2.0, 70.0), 70.0), "zoomselect: sub-zoom live reading falls back to option");
    check(near(pearl::selectEffectiveFov(true, std::nan(""), 70.0), 70.0), "zoomselect: NaN live reading falls back to option");
    check(near(pearl::selectEffectiveFov(true, 200.0, 70.0), 70.0), "zoomselect: wild live reading falls back to option");
}

void testSelectPreviewLaunch() {
    // Render-alpha preview launch: tick-state gameplay aim is replaced by
    // the interpolated aim only when alpha/offset/drift/agreement all check
    // out; otherwise the caller keeps tick-state launch.
    pearl::Vec3 outStart{}, outDir{};
    pearl::Vec3 tickEye{0.0, 1.62, 0.0}, tickDir{0.0, 0.0, -1.0}, tickPos{0.0, 0.0, 0.0};
    pearl::Vec3 interpPos{0.05, 0.01, 0.02}, interpDir{0.001, 0.0, -1.0};
    check(
        pearl::selectPreviewLaunch(0.5f, tickEye, tickDir, tickPos, interpPos, interpDir, outStart, outDir),
        "preview: matching interpolated aim is adopted"
    );
    check(
        near(outStart.x, 0.05, 1e-9) && near(outStart.y, 1.63, 1e-9) && near(outStart.z, 0.02, 1e-9)
            && near(outDir.x, 0.001, 1e-9) && near(outDir.z, -1.0, 1e-9),
        "preview: start is interpPos + tick eye offset, direction passes through"
    );
    // Exact tick state (alpha 1.0 at rest) is the identity case.
    check(
        pearl::selectPreviewLaunch(1.0f, tickEye, tickDir, tickPos, tickPos, tickDir, outStart, outDir),
        "preview: alpha 1.0 at rest keeps working (identity)"
    );
    check(
        !pearl::selectPreviewLaunch(std::nanf(""), tickEye, tickDir, tickPos, interpPos, interpDir, outStart, outDir),
        "preview: NaN alpha rejected"
    );
    check(
        !pearl::selectPreviewLaunch(1.5f, tickEye, tickDir, tickPos, interpPos, interpDir, outStart, outDir),
        "preview: out-of-range alpha rejected"
    );
    check(
        !pearl::selectPreviewLaunch(0.5f, tickEye, tickDir, tickPos, interpPos, pearl::Vec3{}, outStart, outDir),
        "preview: degenerate interpolated direction rejected"
    );
    check(
        !pearl::selectPreviewLaunch(0.5f, {0.0, 100.0, 0.0}, tickDir, tickPos, interpPos, interpDir, outStart, outDir),
        "preview: insane eye offset (accessor mismatch, e.g. riding) rejected"
    );
    check(
        !pearl::selectPreviewLaunch(0.5f, tickEye, tickDir, tickPos, {5.0, 0.0, 0.0}, interpDir, outStart, outDir),
        "preview: far-drift interpolated eye (teleport/stale alpha) rejected"
    );
    check(
        !pearl::selectPreviewLaunch(0.5f, tickEye, tickDir, tickPos, interpPos, {0.0, 0.0, 1.0}, outStart, outDir),
        "preview: opposing interpolated direction rejected (never a freecam flip)"
    );
    // Pearl origin anchor: callers pass tickPos as both tick anchor and tick
    // position, so the interpolated start stays at the interpolated feet
    // position without adding the ~1.62-block eye offset.
    check(
        pearl::selectPreviewLaunch(0.5f, tickPos, tickDir, tickPos, interpPos, interpDir, outStart, outDir),
        "preview: pearl feet-anchor interpolation accepted"
    );
    check(
        near(outStart.x, interpPos.x, 1e-9) && near(outStart.y, interpPos.y, 1e-9)
            && near(outStart.z, interpPos.z, 1e-9),
        "preview: pearl feet anchor adds no eye offset"
    );
    check(
        pearl::simulateAimPreview(pearl::ProjectileKind::Pearl, 0, tickPos, tickDir, 4).points.size() >= 2
            && near(pearl::simulateAimPreview(pearl::ProjectileKind::Pearl, 0, tickPos, tickDir, 4).points[0].y,
                    tickPos.y, 1e-9),
        "preview: live pearl re-aim starts at the supplied feet anchor"
    );
}

void testFirstPersonPreviewOrigin() {
    // Accepted: eye ~0.1 lateral + 0.14 axial off a first-person camera on
    // the same aim (the 1F758 session shape: camLat -.06, camVert .08,
    // camDep -.14). Origin lands exactly on the ray, depth preserved.
    {
        pearl::Vec3 c{100.0, 64.0, 100.0};
        pearl::Vec3 f{0.0, 0.0, -1.0};
        pearl::Vec3 e{99.94, 64.08, 99.86};
        pearl::Vec3 out{};
        check(pearl::selectFirstPersonPreviewOrigin(e, f, c, f, out), "fporg: first-person parallax is accepted");
        check(
            near(out.x, 100.0, 1e-9) && near(out.y, 64.0, 1e-9) && near(out.z, 99.86, 1e-9),
            "fporg: lateral removed, axial depth preserved"
        );
        pearl::Vec3 rel{out.x - e.x, out.y - e.y, out.z - e.z};
        check(rel.length() <= 0.25, "fporg: displacement is sub-block (collision invariant)");
        check(near(rel.length(), 0.1, 1e-9), "fporg: displacement equals the lateral parallax exactly");
    }
    // Axial depth itself is preserved bit-for-bit along the ray.
    {
        pearl::Vec3 c{10.0, 64.0, -30.0};
        pearl::Vec3 f{0.0, 0.0, -1.0};
        pearl::Vec3 e{10.1, 63.95, -29.8}; // r=(0.1,-0.05,0.2), axial=-0.2
        pearl::Vec3 out{};
        check(pearl::selectFirstPersonPreviewOrigin(e, f, c, f, out), "fporg: second geometry accepted");
        pearl::Vec3 ro{out.x - c.x, out.y - c.y, out.z - c.z};
        pearl::Vec3 cr{ro.y * f.z - ro.z * f.y, ro.z * f.x - ro.x * f.z, ro.x * f.y - ro.y * f.x};
        check(cr.length() < 1e-9, "fporg: corrected origin lies exactly on the aim ray");
        check(near(pearl::dot(ro, f), -0.2, 1e-9), "fporg: axial depth preserved");
    }
    // Agreement boundary: ~0.5 deg off still aligns, ~2 deg does not.
    {
        pearl::Vec3 c{0.0, 1.7, 0.0}, f{0.0, 0.0, -1.0}, e{0.05, 1.72, -0.1};
        pearl::Vec3 out{};
        pearl::Vec3 near2{0.0087, 0.0, -1.0}; // ~0.5 deg
        check(pearl::selectFirstPersonPreviewOrigin(e, near2, c, f, out), "fporg: half-degree disagreement still aligns");
        pearl::Vec3 far2{0.035, 0.0, -1.0}; // ~2 deg, dot ~= .99939
        check(!pearl::selectFirstPersonPreviewOrigin(e, far2, c, f, out), "fporg: two-degree disagreement keeps prior sim");
    }
    // Fallbacks: third-person distance, oversized parallax, bad inputs.
    {
        pearl::Vec3 out{};
        pearl::Vec3 c{0.0, 1.7, 0.0}, f{0.0, 0.0, -1.0};
        check(!pearl::selectFirstPersonPreviewOrigin({0.0, 2.7, 4.0}, f, c, f, out),
              "fporg: third-person eye (blocks away) rejected");
        check(!pearl::selectFirstPersonPreviewOrigin({0.3, 1.7, -0.1}, f, c, f, out),
              "fporg: oversized lateral parallax rejected");
        check(!pearl::selectFirstPersonPreviewOrigin({0.05, 1.72, -0.1}, {}, c, f, out),
              "fporg: degenerate direction rejected");
        check(!pearl::selectFirstPersonPreviewOrigin({0.05, 1.72, -0.1}, f, c, {0.0, 0.0, 0.0}, out),
              "fporg: degenerate camera forward rejected");
        check(!pearl::selectFirstPersonPreviewOrigin({std::nan(""), 1.72, -0.1}, f, c, f, out),
              "fporg: NaN eye rejected");
        check(!pearl::selectFirstPersonPreviewOrigin({0.05, 1.72, -0.1}, {0.0, 0.0, 1.0}, c, f, out),
              "fporg: opposing direction rejected (never a freecam flip)");
    }
}

void testOverlayPrefs() {
    // Master precedence + preference restore (user scenario: pearl on, bow off).
    {
        pearl::OverlayPrefs p; // all on
        check(pearl::pearlBranchOn(p, true) && pearl::bowBranchOn(p, true) && pearl::tridentBranchOn(p, true),
              "prefs: all on shows all branches");
        check(pearl::pearlTimeOn(p, true), "prefs: pearl time on by default");
        p.pearlTime = false;
        check(pearl::pearlBranchOn(p, true) && !pearl::pearlTimeOn(p, true), "prefs: pearl time can be disabled independently");
        p.pearlTime = true;
        p.bow = false; // bow off while pearl stays on
        check(pearl::pearlBranchOn(p, true) && !pearl::bowBranchOn(p, true), "prefs: bow off, pearl on");
        p.master = false; // master gates both, prefs untouched
        check(!pearl::pearlBranchOn(p, true) && !pearl::bowBranchOn(p, true), "prefs: master off hides both");
        check(!pearl::pearlTimeOn(p, true), "prefs: master off hides pearl time");
        check(p.pearl && p.pearlTime && !p.bow, "prefs: master off resets nothing");
        p.master = true; // per-item prefs restored as they were
        check(pearl::pearlBranchOn(p, true) && pearl::pearlTimeOn(p, true) && !pearl::bowBranchOn(p, true),
              "prefs: master on restores bow-off/pearl-on");
        p.master = false;
        p.pearl = !p.pearl; // per-item rows flip regardless of the master
        check(!p.pearl, "prefs: pearl pref flips while master off");
        p.master = true;
        check(!pearl::pearlBranchOn(p, true) && !pearl::pearlTimeOn(p, true) && !pearl::bowBranchOn(p, true),
              "prefs: pearl off also gates pearl time");
        check(!pearl::pearlBranchOn(p, false) && !pearl::pearlTimeOn(p, false) && !pearl::bowBranchOn(p, false),
              "prefs: empty hand shows nothing");
        pearl::OverlayPrefs t;
        t.trident = false;
        check(!pearl::tridentBranchOn(t, true) && pearl::pearlBranchOn(t, true),
              "prefs: trident off only hides trident");
        t.master = false;
        check(!pearl::tridentBranchOn(t, true), "prefs: master off hides trident");
        t.master = true;
        t.trident = true;
        check(pearl::tridentBranchOn(t, true) && !pearl::tridentBranchOn(t, false),
              "prefs: trident on requires trident held");
    }
}

void testPearlHitSecondsAndEtaBadge() {
    // Sub-tick hit time calculation: horizontal speed 1.5 blocks/tick hitting
    // wall at x=0.75 (0.5 ticks = 0.025s) and x=5.0 (3.333... ticks = 1/6s).
    auto wallAt = [](double wx) {
        return [wx](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
            if (a.x < wx && b.x >= wx) {
                double const t = (wx - a.x) / (b.x - a.x);
                hit            = {wx, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
                return true;
            }
            return false;
        };
    };
    pearl::SimConfig cfg;
    auto             halfTick = pearl::simulateTrajectory({0, 10, 0}, {1.5, 0.0, 0.0}, cfg, wallAt(0.75));
    check(halfTick.hit && near(halfTick.hitTicks, 0.5, 1e-6), "eta: half-tick wall hit reports 0.5 ticks");
    check(near(pearl::hitSeconds(halfTick), 0.025, 1e-6), "eta: 0.5 ticks equals 0.025s");
    auto multiTick = pearl::simulateTrajectory({0, 10, 0}, {1.5, 0.0, 0.0}, cfg, wallAt(5.0));
    check(multiTick.hit && near(multiTick.hitTicks, 5.0 / 1.5, 1e-6), "eta: multi-tick wall hit reports sub-tick duration");
    check(near(pearl::hitSeconds(multiTick), (5.0 / 1.5) / 20.0, 1e-6), "eta: seconds divides ticks by 20");
    auto miss = pearl::simulateTrajectory({0, 100, 0}, {1.5, 0.0, 0.0}, cfg, nullptr);
    check(!miss.hit && near(miss.hitTicks, 0.0) && near(pearl::hitSeconds(miss), 0.0), "eta: no hit has 0s");

    // Formatting (2 decimal places, locale-independent).
    using namespace pearlpanel;
    check(formatPearlEta(0.0) == "0.00s", "eta-fmt: zero");
    check(formatPearlEta(0.05) == "0.05s", "eta-fmt: 1 tick");
    check(formatPearlEta(1.35) == "1.35s", "eta-fmt: two decimals");
    check(formatPearlEta(1.999) == "2.00s", "eta-fmt: rounding carry");
    check(formatPearlEta(15.0) == "15.00s", "eta-fmt: max ticks");
    check(formatPearlEta(120.0) == "99.99s", "eta-fmt: upper clamp");
    check(formatPearlEta(-0.1).empty() && formatPearlEta(std::nan("")).empty(), "eta-fmt: invalid rejected");

    // Badge layout: anchored below-right of screen center, inside bounds.
    float const ox = 10.0f, oy = 20.0f, sw = 427.0f, sh = 240.0f;
    auto const  badge = buildPearlEtaBadge(1.35, ox, oy, sw, sh);
    check(!badge.empty() && badge.size() <= kMaxEtaRects, "eta-badge: bounded non-empty rect list");
    bool inside = true, sane = true;
    for (auto const& r : badge) {
        if (r.x0 < ox || r.x1 > ox + sw || r.y0 < oy || r.y1 > oy + sh) inside = false;
        if (!(r.x1 > r.x0) || !(r.y1 > r.y0)) sane = false;
    }
    check(inside && sane, "eta-badge: rects inside screen and non-empty");
    check(
        !badge.empty() && badge.front().x0 >= ox + sw * 0.5f && badge.front().y0 >= oy + sh * 0.5f,
        "eta-badge: anchored below-right of crosshair"
    );
    check(buildPearlEtaBadge(-1.0, ox, oy, sw, sh).empty(), "eta-badge: negative seconds draws nothing");
    check(buildPearlEtaBadge(1.35, ox, oy, 20.0f, 10.0f).empty(), "eta-badge: tiny viewport draws nothing");

    // Stacked badges: preview + 4 in-flight countdowns, plus cap at 4 flight rows.
    {
        auto const stack = buildPearlEtaStack(1.35, {0.42, 1.10, 2.50, 3.80, 9.99}, ox, oy, sw, sh);
        check(!stack.empty() && stack.size() <= kMaxEtaStackRects, "eta-stack: bounded non-empty stack");
        bool stackInside = true, stackSane = true;
        int  borderCount = 0;
        for (auto const& r : stack) {
            if (r.x0 < ox || r.x1 > ox + sw || r.y0 < oy || r.y1 > oy + sh) stackInside = false;
            if (!(r.x1 > r.x0) || !(r.y1 > r.y0)) stackSane = false;
            if (r.color.r == kColBorder.r && r.color.g == kColBorder.g && r.color.b == kColBorder.b) ++borderCount;
        }
        check(stackInside && stackSane, "eta-stack: all stacked rects inside screen and valid");
        check(borderCount == 5, "eta-stack: 1 preview + capped 4 flight rows = 5 badges");

        auto const flightOnly = buildPearlEtaStack(std::nullopt, {0.85, 1.90}, ox, oy, sw, sh);
        int        fBorders   = 0;
        for (auto const& r : flightOnly) {
            if (r.color.r == kColBorder.r && r.color.g == kColBorder.g && r.color.b == kColBorder.b) ++fBorders;
        }
        check(fBorders == 2, "eta-stack: flight-only renders 2 badges after switching hotbar slot");
        check(buildPearlEtaStack(std::nullopt, {}, ox, oy, sw, sh).empty(), "eta-stack: empty inputs draw nothing");
    }
}

void testActivePearlTracker() {
    auto wallAt = [](double wx) {
        return [wx](pearl::Vec3 const& p, pearl::Vec3 const& v) {
            pearl::SimConfig cfg;
            return pearl::simulateTrajectory(p, v, cfg, [wx](pearl::Vec3 const& a, pearl::Vec3 const& b, pearl::Vec3& hit) {
                if (a.x < wx && b.x >= wx) {
                    double const t = (wx - a.x) / (b.x - a.x);
                    hit            = {wx, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
                    return true;
                }
                return false;
            });
        };
    };

    // 1) Owner-matched pearl counts down smoothly and persists after switching off pearls.
    {
        pearl::ActivePearlTracker tracker;
        pearl::TrackerPlayerContext ctx{42, {0, 10, 0}, {1, 0, 0}, true, 1000};
        // Wall at x=30, speed 1.5 blocks/tick -> 20 ticks = 1.00s.
        pearl::ObservedPearl mine{101, {0, 10, 0}, {1.5, 0, 0}, true, 42};
        pearl::ObservedPearl other{202, {0, 10, 0}, {1.5, 0, 0}, true, 99};
        tracker.update(ctx, {mine, other}, wallAt(30.0));
        check(tracker.trackedCount() == 1, "tracker: tracks own pearl and ignores other owner's pearl");
        auto cd0 = tracker.getCountdowns(1000);
        check(cd0.size() == 1 && cd0[0].id == 101 && near(cd0[0].remainingS, 1.0, 1e-6),
              "tracker: initial remaining time is 1.00s");

        // Switch away to a sword: countdown continues smoothly between ticks.
        ctx.holdingPearl = false;
        ctx.nowMs        = 1250;
        auto cdMid       = tracker.getCountdowns(1250);
        check(cdMid.size() == 1 && near(cdMid[0].remainingS, 0.75, 1e-6),
              "tracker: smooth countdown continues after switching away from pearl");

        // Next server tick updates position: resim recalculates remaining from new pos.
        mine.pos  = {7.5, 10, 0}; // 5 ticks in -> 15 ticks left = 0.75s
        ctx.nowMs = 1260;
        tracker.update(ctx, {mine, other}, wallAt(30.0));
        auto cdTick = tracker.getCountdowns(1260);
        check(cdTick.size() == 1 && near(cdTick[0].remainingS, 0.75, 1e-6),
              "tracker: tick movement refreshes remaining countdown");

        // Past predicted impact while entity still alive -> clamps at 0.00s until removed.
        auto cdZero = tracker.getCountdowns(5000);
        check(cdZero.size() == 1 && near(cdZero[0].remainingS, 0.0, 1e-9),
              "tracker: clamps at 0.00s while entity still exists");

        // Entity disappears on impact -> immediately removed from countdowns.
        ctx.nowMs = 5050;
        tracker.update(ctx, {other}, wallAt(30.0));
        check(tracker.trackedCount() == 0 && tracker.getCountdowns(5050).empty(),
              "tracker: stops immediately when pearl entity disappears");
    }

    // 2) Multiplayer fallback: no ownerId + zero reported vel -> matched by recent hold + proximity,
    //    then velocity estimated from position delta on the next tick.
    {
        pearl::ActivePearlTracker tracker;
        pearl::TrackerPlayerContext ctx{42, {0, 10, 0}, {1, 0, 0}, true, 2000};
        tracker.update(ctx, {}, wallAt(30.0)); // record holding pearl at t=2000

        // Switched immediately to sword; pearl spawns 200ms later without ownerId/vel.
        ctx.holdingPearl = false;
        ctx.nowMs        = 2200;
        pearl::ObservedPearl noOwnerNear{301, {0.5, 10, 0}, {0, 0, 0}, false, -1};
        pearl::ObservedPearl noOwnerFar{302, {20.0, 10, 0}, {0, 0, 0}, false, -1};
        tracker.update(ctx, {noOwnerNear, noOwnerFar}, wallAt(30.0));
        check(tracker.trackedCount() == 1, "tracker-mp: fallback accepts near recent-hold pearl, rejects far pearl");
        auto cd = tracker.getCountdowns(2200);
        check(cd.size() == 1 && cd[0].id == 301 && cd[0].remainingS > 0.9,
              "tracker-mp: initial fallback view velocity yields immediate countdown");

        // Next tick 50ms later moves +1.5 blocks with still-zero reported vel -> estimated vel=1.5.
        noOwnerNear.pos = {2.0, 10, 0};
        ctx.nowMs       = 2250;
        tracker.update(ctx, {noOwnerNear, noOwnerFar}, wallAt(30.0));
        auto cd2 = tracker.getCountdowns(2250);
        // 28 blocks left at 1.5 blocks/tick = 18.6667 ticks = 0.9333s.
        check(cd2.size() == 1 && near(cd2[0].remainingS, (28.0 / 1.5) / 20.0, 1e-4),
              "tracker-mp: estimates velocity from position delta when reported vel is zero");
    }

    // 3) Multiple simultaneous pearls sorted soonest-first and capped at 4.
    {
        pearl::ActivePearlTracker   tracker;
        pearl::TrackerPlayerContext ctx{42, {0, 10, 0}, {1, 0, 0}, true, 3000};
        std::vector<pearl::ObservedPearl> five = {
            {1, {0.0, 10, 0}, {1.5, 0, 0}, true, 42},  // 20 ticks = 1.00s
            {2, {22.5, 10, 0}, {1.5, 0, 0}, true, 42}, // 5 ticks  = 0.25s
            {3, {15.0, 10, 0}, {1.5, 0, 0}, true, 42}, // 10 ticks = 0.50s
            {4, {7.5, 10, 0}, {1.5, 0, 0}, true, 42},  // 15 ticks = 0.75s
            {5, {27.0, 10, 0}, {1.5, 0, 0}, true, 42}, // 2 ticks  = 0.10s
        };
        tracker.update(ctx, five, wallAt(30.0));
        auto cds = tracker.getCountdowns(3000, 4);
        check(cds.size() == 4, "tracker-multi: caps displayed countdowns at 4");
        check(
            cds.size() == 4 && cds[0].id == 5 && cds[1].id == 2 && cds[2].id == 3 && cds[3].id == 4,
            "tracker-multi: sorted soonest-impact first"
        );
        tracker.clear();
        check(tracker.trackedCount() == 0 && tracker.getCountdowns(3000).empty(), "tracker-multi: clear resets all");
    }

    // 4) Unloaded chunk / no-hit clears remaining estimate instead of sticking at 0.00s,
    //    and resumes countdown once a valid hit is found again.
    {
        pearl::ActivePearlTracker   tracker;
        pearl::TrackerPlayerContext ctx{42, {0, 10, 0}, {1, 0, 0}, true, 4000};
        pearl::ObservedPearl        mine{401, {0, 10, 0}, {1.5, 0, 0}, true, 42};
        tracker.update(ctx, {mine}, wallAt(30.0));
        check(tracker.getCountdowns(4000).size() == 1, "tracker-unloaded: initially has countdown");

        auto alwaysMiss = [](pearl::Vec3 const&, pearl::Vec3 const&) {
            pearl::SimResult r;
            r.hit = false;
            return r;
        };
        mine.pos  = {3.0, 10, 0};
        ctx.nowMs = 4100;
        tracker.update(ctx, {mine}, alwaysMiss);
        check(tracker.trackedCount() == 1 && tracker.getCountdowns(4100).empty(),
              "tracker-unloaded: res.hit==false clears badge instead of sticking at 0.00s");
        check(tracker.getCountdowns(9000).empty(),
              "tracker-unloaded: stays hidden long past old ETA while no hit");

        mine.pos  = {15.0, 10, 0};
        ctx.nowMs = 4200;
        tracker.update(ctx, {mine}, wallAt(30.0));
        auto cdBack = tracker.getCountdowns(4200);
        check(cdBack.size() == 1 && near(cdBack[0].remainingS, 0.5, 1e-6),
              "tracker-unloaded: resumes countdown when hit is found again");
    }

    // 5) Delayed owner sync: entity first seen with no owner far from player is
    //    NOT permanently ignored; once ownerId syncs, it is tracked immediately.
    {
        pearl::ActivePearlTracker   tracker;
        pearl::TrackerPlayerContext ctx{42, {0, 10, 0}, {1, 0, 0}, false, 5000};
        pearl::ObservedPearl        delayed{501, {25.0, 10, 0}, {1.5, 0, 0}, false, -1};
        tracker.update(ctx, {delayed}, wallAt(40.0));
        check(tracker.trackedCount() == 0, "tracker-sync: unsynced far pearl not tracked on tick 1");

        // Owner syncs on tick 2 -> re-evaluated and tracked!
        delayed.hasOwner = true;
        delayed.ownerId  = 42;
        delayed.pos      = {26.5, 10, 0};
        ctx.nowMs        = 5050;
        tracker.update(ctx, {delayed}, wallAt(40.0));
        check(tracker.trackedCount() == 1 && tracker.getCountdowns(5050).size() == 1,
              "tracker-sync: tracked once ownerId syncs on later tick");

        // Definite other owner is ignored and stays ignored.
        pearl::ObservedPearl enemy{502, {0.5, 10, 0}, {1.5, 0, 0}, true, 99};
        ctx.holdingPearl = true;
        ctx.nowMs        = 5100;
        tracker.update(ctx, {delayed, enemy}, wallAt(40.0));
        check(tracker.trackedCount() == 1, "tracker-sync: enemy owner still ignored");
    }
}

void testRenderAimContinuity() {
    {
        pearl::Vec3 const camera{0.24, 1.62, -0.1};
        auto forward = pearl::Vec3{0.6, 0.3, -0.8}.normalized();
        auto sim = pearl::simulateAimPreview(pearl::ProjectileKind::Pearl, 0, {}, {0,0,-1}, 15);
        auto line = sim.points;
        check((line.at(1) - camera - forward * 1.5).length() > 1.0, "aim: reproduce offset");
        pearl::alignPearlLine(line, camera, forward);
        check((line[1] - camera - forward * 1.5).length() < 1e-9, "aim: moving camera crosshair");
        check((line.back() - sim.points.back()).length() == 0 && (line.at(9) - sim.points.at(9)).length() == 0,
              "aim: distant path and hit intact");
        line.resize(2);
        auto hit = line.back();
        pearl::alignPearlLine(line, {}, {1,0,0});
        check((line.back() - hit).length() == 0, "aim: immediate hit intact");
    }
    pearl::Vec3 const dir{0.0, 0.0, -1.0};
    pearl::Vec3 const eye{0.0, 2.0, 0.0};
    check(pearl::renderAimAligned(eye, dir, eye, dir, true, pearl::kRenderAimPathMinDot,
                                  pearl::kRenderAimPathMaxLateral),
          "aim-align: identical first-person aim reuses tick path");
    check(pearl::renderAimAligned({0.01, 2.0, 0.0}, dir, eye, dir, true, pearl::kRenderAimPathMinDot,
                                  pearl::kRenderAimPathMaxLateral),
          "aim-align: small lateral offset within tolerance");
    check(!pearl::renderAimAligned({0.04, 2.0, 0.0}, dir, eye, dir, true, pearl::kRenderAimPathMinDot,
                                   pearl::kRenderAimPathMaxLateral),
          "aim-align: larger lateral offset rebuilds render path");
    pearl::Vec3 const turned{0.05, 0.0, -1.0};
    check(!pearl::renderAimAligned(eye, dir, eye, turned.normalized(), true, pearl::kRenderAimPathMinDot,
                                   pearl::kRenderAimPathMaxLateral),
          "aim-align: turned aim rebuilds render path");
    check(pearl::renderAimAligned({5.0, 2.0, 0.0}, dir, eye, dir, false, pearl::kRenderAimPathMinDot,
                                  pearl::kRenderAimPathMaxLateral),
          "aim-align: third person ignores camera-eye lateral offset");
    check(!pearl::renderAimAligned(eye, dir, eye, {1.0, 0.0, 0.0}, true, pearl::kRenderAimPathMinDot,
                                   pearl::kRenderAimPathMaxLateral),
          "aim-align: invalid direction rejected");

    using K = pearl::ProjectileKind;
    auto const preview = pearl::simulateAimPreview(K::Pearl, 0, eye, dir, 40);
    check(!preview.hit && preview.points.size() == 41, "aim-preview: unobstructed pearl path");
    if (preview.points.size() > 1) {
        check(near(preview.points[1].y, 2.0) && near(preview.points[1].z, -1.5),
              "aim-preview: pearl starts at eye along current view");
    }
    auto const capped = pearl::simulateAimPreview(K::Pearl, 0, eye, dir, 2);
    check(capped.points.size() == 3, "aim-preview: positive cap limits flight ticks");
    auto const arrow = pearl::simulateAimPreview(K::Arrow, 20, eye, dir, 2);
    check(arrow.points.size() == 3 && near(arrow.points[0].y, 1.9),
          "aim-preview: arrow keeps eye offset and draw charge");
    auto const trident = pearl::simulateAimPreview(K::Trident, 0, eye, dir, 1);
    check(trident.points.size() == 2 && near(trident.points[0].y, 1.9)
              && near(trident.points[1].z, -4.0 * 0.99),
          "aim-preview: trident uses throw offset, power 4 and 0.99 drag");
    check(pearl::simulateAimPreview(K::Pearl, 0, eye, {}, 10).points.empty(),
          "aim-preview: degenerate direction rejected");
}

void testFastTurnRenderAim() {
    // Reproduced 15:57 fast-turn case: tick-vs-render agreement .985-.992
    // (tier 1's 0.9995 rejects), camera on the eye, same aim ray.
    pearl::Vec3 c{0.0, 1.7, 0.0}, f{0, 0, -1}, e{0.05, 1.72, -0.1};
    {
        pearl::Vec3 dir985{0.175, 0.0, -1.0}; // dot ~= .98503
        pearl::Vec3 dummy{};
        check(!pearl::selectFirstPersonPreviewOrigin(e, dir985, c, f, dummy),
              "fastturn: tier 1 still rejects .985 (guards not relaxed)");
        pearl::Vec3 o{}, d{};
        check(pearl::selectFastTurnRenderAim(e, dir985, c, f, o, d), "fastturn: measured .985 accepted in tier 2");
        check(near(d.x, 0.0, 1e-9) && near(d.y, 0.0, 1e-9) && near(d.z, -1.0, 1e-9),
              "fastturn: tier 2 adopts the rendered direction whole (never blended)");
        check(near(o.x, 0.0, 1e-9) && near(o.y, 1.7, 1e-9) && near(o.z, -0.1, 1e-9),
              "fastturn: origin projected onto the ray, depth preserved");
        pearl::Vec3 shift985{o.x - e.x, o.y - e.y, o.z - e.z};
        check(near(pearl::dot(shift985, d), 0.0, 1e-9), "fastturn: tier-2 shift is purely lateral (axial preserved)");
    }
    {
        pearl::Vec3 dir992{0.127, 0.0, -1.0}; // dot ~= .99203
        pearl::Vec3 o{}, d{};
        check(pearl::selectFastTurnRenderAim(e, dir992, c, f, o, d), "fastturn: measured .992 accepted in tier 2");
        pearl::Vec3 shift{o.x - e.x, o.y - e.y, o.z - e.z};
        check(shift.length() <= 0.25 + 1e-9, "fastturn: tier-2 displacement stays sub-block");
        check(near(pearl::dot(shift, d), 0.0, 1e-9), "fastturn: shift is purely lateral (axial preserved)");
    }
    {
        pearl::Vec3 o{}, d{};
        pearl::Vec3 dirBad{0.21, 0.0, -1.0}; // dot ~= .97865 < .98
        check(!pearl::selectFastTurnRenderAim(e, dirBad, c, f, o, d),
              "fastturn: below-bound disagreement keeps the prior sim");
        check(!pearl::selectFastTurnRenderAim(e, pearl::Vec3{0, 0, 1}, c, f, o, d),
              "fastturn: opposing direction rejected (never a freecam flip)");
        check(!pearl::selectFastTurnRenderAim({0.0, 2.7, 4.0}, f, c, f, o, d),
              "fastturn: detached third-person eye rejected");
        check(!pearl::selectFastTurnRenderAim({0.3, 1.7, -0.1}, f, c, f, o, d),
              "fastturn: oversized lateral rejected (no oversized shifts)");
        check(!pearl::selectFastTurnRenderAim({std::nan(""), 1.72, -0.1}, f, c, f, o, d),
              "fastturn: NaN eye rejected");
        check(!pearl::selectFastTurnRenderAim(e, {}, c, f, o, d),
              "fastturn: degenerate direction rejected");
    }
}

void testVisiblePathRuns() {
    pearl::Vec3 c{0.0, 1.7, 0.0};
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto runs = [&](std::vector<pearl::Vec3> const& pts, size_t skip) {
        return pearl::visiblePathRuns(pts.data(), pts.size(), skip, c, r, u, f, 60.0, 0.0, 800.0, 600.0);
    };
    // Fully visible path (eye origin skipped): one run, identical to the
    // old break-at-first-behind behavior.
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, -1}, {0, 1.7, -2}, {0, 1.7, -3}, {0, 1.7, -4}};
        auto rr = runs(pts, 1);
        check(rr.size() == 1 && rr[0].begin == 1 && rr[0].end == 5, "runs: visible path is one run from skipFrom");
    }
    // Reproduced guard issue: first tick behind, later ticks in front (fast
    // turn / near-plane prefix). The frame must be KEPT (runs non-empty),
    // not switched merely for the initial behind point.
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, 1}, {0, 1.7, -1}, {0, 1.7, -2}};
        auto rr = runs(pts, 1);
        check(rr.size() == 1 && rr[0].begin == 2 && rr[0].end == 4, "runs: leading behind-camera prefix skipped, later path kept");
    }
    // Nothing in front: empty, so the caller falls back frames.
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, 1}, {0, 1.7, 2}};
        check(runs(pts, 1).empty(), "runs: all-behind path yields no runs (fallback)");
    }
    // Middle gap: two runs with the gap index in NEITHER (no bridging).
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, -1}, {0, 1.7, -2}, {0, 1.7, 1}, {0, 1.7, -3}};
        auto rr = runs(pts, 1);
        check(rr.size() == 2, "runs: mid-path gap splits into two runs");
        check(rr[0].begin == 1 && rr[0].end == 3 && rr[1].begin == 4 && rr[1].end == 5,
              "runs: gap index excluded from both sides (no invented connection)");
    }
    // Shallow near-plane prefix: depth 0.02 excluded, 0.06 kept.
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, -0.02}, {0, 1.7, -0.06}, {0, 1.7, -1}};
        auto rr = runs(pts, 1);
        check(rr.size() == 1 && rr[0].begin == 2 && rr[0].end == 4, "runs: unsafe shallow prefix skipped, drawable rest kept");
    }
    // Degenerate inputs never crash and yield nothing drawable.
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, -1}};
        check(pearl::visiblePathRuns(pts.data(), pts.size(), 1, c, r, u, {0, 0, 0}, 60.0, 0.0, 800.0, 600.0).empty(),
              "runs: degenerate forward yields no runs");
        check(pearl::visiblePathRuns(nullptr, 0, 0, c, r, u, f, 60.0, 0.0, 800.0, 600.0).empty(),
              "runs: null/empty input yields no runs");
    }
    // skipFrom respected: a visible index below it never starts a run.
    {
        std::vector<pearl::Vec3> pts{{0, 1.7, 0}, {0, 1.7, -1}, {0, 1.7, -2}};
        auto rr = runs(pts, 2);
        check(rr.size() == 1 && rr[0].begin == 2 && rr[0].end == 3, "runs: skipFrom excludes the eye origin");
    }
}

void testProjectorZoomMapping() {
    // A 9-degree hold-zoom must project (not blank) and magnify far more
    // than the 60-degree option FOV; a 2-degree value stays rejected.
    pearl::Vec3 r{1, 0, 0}, u{0, 1, 0}, f{0, 0, -1};
    auto center = pearl::projectPointWithBasis({0, 1.7, -10}, {0, 1.7, 0}, r, u, f, 9.0, 0.0, 800.0, 600.0);
    check(!center.behind, "zoommap: 9-deg hold-zoom projects (never a blank overlay)");
    check(near(center.x, 400.0, 1e-6) && near(center.y, 300.0, 1e-6), "zoommap: zoom keeps the ahead point centered");
    auto zoom = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 9.0, 0.0, 800.0, 600.0);
    auto wide = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 60.0, 0.0, 800.0, 600.0);
    check(
        !zoom.behind && !wide.behind && (zoom.x - 400.0) > 3.0 * (wide.x - 400.0),
        "zoommap: hold-zoom magnifies the offset (radial drift fixed)"
    );
    auto sub = pearl::projectPointWithBasis({5, 1.7, -10}, {0, 1.7, 0}, r, u, f, 2.0, 0.0, 800.0, 600.0);
    check(sub.behind, "zoommap: sub-zoom FOV stays rejected");
}

void testSelectHitFaceSpan() {
    auto box = [](double x0, double y0, double z0, double x1, double y1, double z1,
                  int bx, int by, int bz, bool unloaded = false) {
        pearl::ShapeBox s;
        s.minX = x0;
        s.minY = y0;
        s.minZ = z0;
        s.maxX = x1;
        s.maxY = y1;
        s.maxZ = z1;
        s.bx = bx;
        s.by = by;
        s.bz = bz;
        s.unloaded = unloaded;
        return s;
    };
    // Full cube: trusted fit reproduces the exact full-cell span (no visual change).
    {
        auto fit = pearl::selectHitFaceSpan(
            {0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0, 0, 0, 1, 1, 1, 0, 0, 0)}
        );
        check(fit.use, "facespan: full cube is trusted");
        check(
            near(fit.u0, 0.0) && near(fit.u1, 1.0) && near(fit.v0, 0.0) && near(fit.v1, 1.0),
            "facespan: full cube span is unchanged"
        );
    }
    // Slab side (East face): span shrinks to the slab's 0.5 height, z stays full.
    {
        auto fit = pearl::selectHitFaceSpan(
            {1.0, 0.25, 0.5}, 0, +1, 0, 0, 0, {box(0, 0, 0, 1, 0.5, 1, 0, 0, 0)}
        );
        check(fit.use, "facespan: slab side is trusted");
        check(
            near(fit.u0, 0.0) && near(fit.u1, 0.5) && near(fit.v0, 0.0) && near(fit.v1, 1.0),
            "facespan: slab side spans slab height, full depth"
        );
    }
    // Stair multi-box: hit on the step top selects the step box, not the base.
    {
        std::vector<pearl::ShapeBox> two{
            box(0, 0, 0, 1, 0.5, 1, 0, 0, 0),
            box(0.5, 0.5, 0, 1, 1, 1, 0, 0, 0),
        };
        auto fit = pearl::selectHitFaceSpan({0.75, 1.0, 0.5}, 1, +1, 0, 0, 0, two);
        check(fit.use, "facespan: stair step top is trusted");
        check(
            near(fit.u0, 0.0) && near(fit.u1, 1.0) && near(fit.v0, 0.5) && near(fit.v1, 1.0),
            "facespan: stair fit spans the step, not the base (u=z full, v=x step)"
        );
        // Deterministic tie-break: two overlapping matches (same area, shared
        // boundary hit) resolve identically regardless of input order.
        std::vector<pearl::ShapeBox> tieA{
            box(0, 0, 0, 0.5, 1, 1, 0, 0, 0),
            box(0.5, 0, 0, 1, 1, 1, 0, 0, 0),
        };
        std::vector<pearl::ShapeBox> tieB{tieA[1], tieA[0]};
        auto fitA = pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, tieA);
        auto fitB = pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, tieB);
        check(
            fitA.use && fitB.use && near(fitA.v0, 0.0) && near(fitB.v0, 0.0) && near(fitA.v1, 0.5)
                && near(fitB.v1, 0.5),
            "facespan: tie-break picks smaller minV in either input order"
        );
    }
    // Wrong cell, wrong plane, unloaded, wrong-space and corrupt boxes fall back.
    check(
        !pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0, 0, 0, 1, 1, 1, 5, 0, 0)}).use,
        "facespan: neighbouring-cell shape never matches"
    );
    check(
        !pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0, 0, 0, 1, 0.5, 1, 0, 0, 0)}).use,
        "facespan: lower-step plane does not match an upper hit"
    );
    check(
        !pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0, 0, 0, 1, 1, 1, 0, 0, 0, true)}).use,
        "facespan: unloaded-chunk shape is rejected"
    );
    check(
        !pearl::selectHitFaceSpan({300.5, 64.0, 200.5}, 1, +1, 300, 63, 200, {box(0, 0, 0, 1, 1, 1, 300, 63, 200)})
             .use,
        "facespan: local-space box paired with a world cell is rejected"
    );
    check(
        !pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0, 0, 0, 1, std::nan(""), 1, 0, 0, 0)})
             .use,
        "facespan: NaN extents are rejected"
    );
    check(
        !pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0.5, 0, 0, 0.5, 1, 1, 0, 0, 0)}).use,
        "facespan: zero tangential span is rejected (nothing drawable)"
    );
    check(
        !pearl::selectHitFaceSpan({0.5, 1.0, 0.5}, 1, +1, 0, 0, 0, {box(0, 1, 0, 1, 0, 1, 0, 0, 0)}).use,
        "facespan: inverted extents are rejected"
    );
}

void testFallbackFrame() {
    pearl::Vec3        start{0, 1.7, 0}, fwd{0.3, -0.1, -1.0};
    pearl::CameraBasis b = pearl::makeFallbackFrame(start, fwd, 70.0);
    check(pearl::isValidCameraBasis(b.right, b.up, b.forward), "fallback: derived basis is valid");
    check(near(b.fovYDeg, 70.0) && near(b.aspect, 0.0), "fallback: carries option FOV, unknown aspect");
    pearl::Vec3 ahead = start + b.forward * 10.0;
    auto        sp    = pearl::projectPointWithBasis(ahead, b.pos, b.right, b.up, b.forward, b.fovYDeg, b.aspect, 800.0, 600.0);
    check(!sp.behind && near(sp.x, 400.0, 1e-6) && near(sp.y, 300.0, 1e-6), "fallback: forward ray maps to screen center");
}

void testBplOverlayAbi() {
    // ABI contract with BedrockPackLab (BplSubmitOverlayV1): exact field
    // order, 76-byte size, R-low/A-high packing, fill-rect kind, item cap.
    // Layout is also static_asserted in the header; these run in the suite.
    check(sizeof(pearlbpl::BplOverlayItemV1) == 76, "bpl: item is 76 bytes");
    check(offsetof(pearlbpl::BplOverlayItemV1, x0) == 0, "bpl: x0 at 0");
    check(offsetof(pearlbpl::BplOverlayItemV1, y0) == 4, "bpl: y0 at 4");
    check(offsetof(pearlbpl::BplOverlayItemV1, x1) == 8, "bpl: x1 at 8");
    check(offsetof(pearlbpl::BplOverlayItemV1, y1) == 12, "bpl: y1 at 12");
    check(offsetof(pearlbpl::BplOverlayItemV1, size) == 16, "bpl: size at 16");
    check(offsetof(pearlbpl::BplOverlayItemV1, rgba) == 20, "bpl: rgba at 20");
    check(offsetof(pearlbpl::BplOverlayItemV1, kind) == 24, "bpl: kind at 24");
    check(offsetof(pearlbpl::BplOverlayItemV1, text) == 28, "bpl: text at 28");
    check(pearlbpl::kBplSourcePearl == 1, "bpl: source id is 1");
    check(pearlbpl::kBplKindFillRect == 0, "bpl: fill-rect kind is 0");
    check(pearlbpl::kBplMaxItems == 1024, "bpl: batch cap is 1024");
    // R low, A high: white opaque -> 0xFFFFFFFF; black 0.40 alpha -> 0x66000000.
    check(pearlbpl::bplPackRgba(1.0f, 1.0f, 1.0f, 1.0f) == 0xFFFFFFFFu, "bpl: white opaque packs to 0xFFFFFFFF");
    check(pearlbpl::bplPackRgba(0.0f, 0.0f, 0.0f, 0.4f) == 0x66000000u, "bpl: black 0.40 packs to 0x66000000");
    // Hit-face fill (64,150,255 @ 0.30): A rounds half up 76.5 -> 77.
    check(
        pearlbpl::bplPackRgba(64.0f / 255.0f, 150.0f / 255.0f, 1.0f, 0.3f) == 0x4DFF9640u,
        "bpl: face fill packs to 0x4DFF9640"
    );
    // Hit-face edge (95,175,255 @ 0.95): A = 242.
    check(
        pearlbpl::bplPackRgba(95.0f / 255.0f, 175.0f / 255.0f, 1.0f, 0.95f) == 0xF2FFAF5Fu,
        "bpl: face edge packs to 0xF2FFAF5F"
    );
    // Clamping: over/under-range channels saturate, never wrap.
    check(pearlbpl::bplPackRgba(2.0f, -1.0f, 0.5f, 1.5f) == 0xFF8000FFu, "bpl: channels clamp without wrap");
    // Push helper: order preserved, size/text zero, kind filled, cap enforced.
    std::vector<pearlbpl::BplOverlayItemV1> batch;
    check(pearlbpl::bplPushRect(batch, 1, 2, 3, 4, 0x11223344u), "bpl: push first rect");
    check(pearlbpl::bplPushRect(batch, 5, 6, 7, 8, 0x55667788u), "bpl: push second rect");
    bool order = batch.size() == 2 && batch[0].x0 == 1.0f && batch[0].y1 == 4.0f &&
                 batch[0].rgba == 0x11223344u && batch[1].x0 == 5.0f && batch[1].rgba == 0x55667788u;
    check(order, "bpl: push preserves order and fields");
    bool zeroed = batch[0].kind == 0 && batch[0].size == 0.0f && batch[0].text[0] == '\0' &&
                  batch[0].text[47] == '\0';
    check(zeroed, "bpl: kind/size/text default to fill-rect zero");
    std::vector<pearlbpl::BplOverlayItemV1> full(pearlbpl::kBplMaxItems);
    check(!pearlbpl::bplPushRect(full, 0, 0, 1, 1, 0), "bpl: push past 1024 refused");
    check(full.size() == pearlbpl::kBplMaxItems, "bpl: refused push leaves batch at cap");
}

} // namespace

int main() {
    testGravityIntegration();
    testInitialSpeedScaling();
    testCollisionStopsAtBlock();
    testNoHitNoMarker();
    testMaxTicksCap();
    testMinYStopIsNotAHit();
    testNonPositiveMaxTicksAndBoundaryHit();
    testMaxDistanceStopIsNotAHit();
    testPredicateThrowIsNotAHit();
    testDisplayGate();
    testProjectionCenter();
    testProjectionBehind();
    testProjectionSides();
    testProjectionFovScaling();
    testProjectionDegenerate();
    testLookingStraightUp();
    testBasisCenter();
    testBasisRightUp();
    testBasisFovScaling();
    testBasisAspect();
    testBasisRoll();
    testBasisInvalid();
    testBasisBehindAndOffscreen();
    testSanitizeFovAspect();
    testSanitizeZoomFov();
    testSelectEffectiveFov();
    testSelectPreviewLaunch();
    testRenderAimContinuity();
    testSelectHitFaceSpan();
    testFirstPersonPreviewOrigin();
    testOverlayPrefs();
    testPearlHitSecondsAndEtaBadge();
    testActivePearlTracker();
    testFastTurnRenderAim();
    testVisiblePathRuns();
    testProjectorZoomMapping();
    testFallbackFrame();
    testIsEnderPearlItem();
    testParseFov();
    testVerticalArcNotTruncated();
    testTallDropNotTruncated();
    testFlatHighThrowNotTruncated();
    testFlatHighArrowShotNotTruncated();
    testIsBowItem();
    testTrident();
    testBowGate();
    testBowGatePearlRegression();
    testBowChargePower();
    testArrowInitialVelocity();
    testArrowDragSteps();
    testArrowLiquidDrag();
    testArrowLiquidPredicateThrow();
    testArrowNoHitNoMarker();
    testArrowWallHit();
    testArrowEyeOffset();
    testRasterAxisAlignedIsOneRect();
    testRasterOffscreenCostsNothing();
    testRasterNearTargetHugeFace();
    testRasterShallowDiagonalUsesRuns();
    testRasterBudgetKeepsContinuity();
    testRasterBlowupGuardPreserved();
    testRasterTaperPreserved();
    testScanFillStaysInsideFace();
    testBplOverlayAbi();
    std::printf("pearl_tests: %d passed, %d failed\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
