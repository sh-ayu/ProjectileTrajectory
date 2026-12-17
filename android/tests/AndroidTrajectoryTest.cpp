#include "Trajectory.hpp"
#include "core/pearl_tracker.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>

using namespace pearl;
using namespace pearl::android;

namespace {
void check(bool ok, char const* name) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", name);
        std::exit(1);
    }
}
}

int main() {
    auto solidFloor = [](Cell cell) { return cell.y < 0 ? Voxel::Solid : Voxel::Open; };
    auto const ray = castVoxels(Vec3{.2, 1.5, .2}, Vec3{.6, -.5, .6}, solidFloor);
    check(ray.voxel == Voxel::Solid && std::abs(ray.pos.y) < 1e-9, "floor ray returns voxel boundary");
    auto const reversed = castVoxels(Vec3{0, .5, 0}, Vec3{-1, .5, 0},
                                    [](Cell c) { return c.x == -1 ? Voxel::Solid : Voxel::Open; });
    check(reversed.voxel == Voxel::Solid && reversed.pos.x == 0, "negative move on voxel boundary");
    auto const tie = castVoxels(Vec3{.5, .5, .5}, Vec3{1.5, 1.5, 1.5}, [](Cell c) {
        return c == Cell{1, 0, 1} ? Voxel::Solid : Voxel::Open;
    });
    check(tie.voxel == Voxel::Open, "corner crossing does not count neighbor that isn't entered");
    check(castVoxels({}, {NAN, 0, 0}, solidFloor).voxel == Voxel::Unknown, "reject invalid coordinate");

    auto const cam = makeFallbackFrame({0, 2, 0}, look(20, 0), 70);
    auto const path = predict(cam.pos, initialVelocity(cam.forward, 1.5), solidFloor);
    check(path.hit && !path.points.empty() && path.hitPos.y == 0 && hitSeconds(path) > 0, "pearl path hits floor");
    auto const unknown = predict(cam.pos, initialVelocity(cam.forward, 1.5), [](Cell c) {
        return c.z >= 2 ? Voxel::Unknown : Voxel::Open;
    });
    check(!unknown.hit && unknown.hitTicks == 0 && unknown.points.back().z <= 2, "unloaded chunk stops path without ETA");
    auto const time = overlay(path, cam, 320, 180, false, true);
    check(time.size() > 4, "ETA not dependent on path toggle");
    check(overlay(path, cam, 320, 180, false, false).empty(), "all overlays disabled");
    check(overlay(unknown, cam, 320, 180, false, true).empty(), "no badge for unknown landing");
    auto const pathOnly = overlay(path, cam, 320, 180, true, false);
    check(pathOnly.size() > 4 && pathOnly.size() <= kPathBudget + 4, "path + impact within draw budget");
    for (auto const& r : pathOnly) {
        check(r.x0 >= 0 && r.x1 <= 320 && r.y0 >= 0 && r.y1 <= 180 && r.x1 > r.x0 && r.y1 > r.y0,
              "raster rectangles respect viewport");
    }

    // Verify the reusable tracking/ETA path without enabling an Android
    // actor adapter. Only observations with an externally verified ID and
    // owner would be wired into a live build.
    ActivePearlTracker tracker;
    TrackerPlayerContext ctx{8, {0, 2, 0}, cam.forward, true, 100};
    ObservedPearl observed{4, cam.pos, {1.5, 0, 0}, true, 8};
    tracker.update(ctx, {observed}, [&](Vec3 const& p, Vec3 const& v) { return predict(p, v, solidFloor); });
    auto const entries = tracker.getCountdowns(100);
    check(entries.size() == 1 && entries[0].remainingS > 0, "tracked pearl ETA using shared core");
    check(!overlay({}, cam, 320, 180, false, true, {entries[0].remainingS}).empty(), "flight badge without held pearl");
    ctx.holdingPearl = false;
    ctx.nowMs = 150;
    tracker.update(ctx, {}, {});
    check(tracker.trackedCount() == 0, "despawn forgets ETA");

    // Strict config parsing for the shared Android settings format.
    check(readSettings(nlohmann::json{{"enabled", false}, {"bow", false}}).has_value(),
          "partial config keeps defaults");
    check(readSettings(nlohmann::json{{"enabled", false}, {"bow", false}})->bow == false,
          "config boolean value reloads");
    check(!readSettings(nlohmann::json{{"pearlTime", "yes"}}).has_value(),
          "config rejects non-boolean value");
    check(!readSettings(nlohmann::json::array()).has_value(), "config rejects non-object");
    std::puts("Android trajectory: DDA, path, marker/raster, ETA, and synthetic tracking passed");
}
