// Standalone tests for the overlay rasteriser's budget allocation
// (mod/OverlayRaster.h). Header-only, no LeviLamina, no pearl_core.
// Build (any C++20 compiler), e.g.:
//   clang-cl /std:c++20 /EHsc /I src tests/test_overlay_budget.cpp
// Exit code: 0 = all pass, 1 = any failure.

#include <cmath>
#include <cstdio>
#include <vector>

#include "mod/OverlayRaster.h"

namespace {

int gFail = 0;
int gPass = 0;

void check(bool cond, char const* name) {
    if (cond) {
        ++gPass;
        std::printf("PASS %s\n", name);
    } else {
        ++gFail;
        std::printf("FAIL %s\n", name);
    }
}

using pearloverlay::Rect;
using pearloverlay::Seg;

constexpr double kSW = 480.0, kSH = 270.0;

// True if some rect contains point (x, y) (with a small tolerance).
bool covered(std::vector<Rect> const& rs, double x, double y) {
    double const e = 1e-3;
    for (Rect const& r : rs)
        if (x >= r.x0 - e && x <= r.x1 + e && y >= r.y0 - e && y <= r.y1 + e) return true;
    return false;
}

// Every vertex of a polyline is covered by some rect.
bool verticesCovered(std::vector<Seg> const& segs, std::vector<Rect> const& rs) {
    for (Seg const& s : segs)
        if (!covered(rs, s.ax, s.ay) || !covered(rs, s.bx, s.by)) return false;
    return true;
}

// 60 expensive near-diagonal segments (dx +-9, dy +-10: 10 ideal runs each,
// circling inside a small box) followed by 200 cheap horizontal ones (1 run
// each), connected as one polyline. Ideal total 800. With a 500 budget the
// old allocator gave the head floor(10 * 0.625) = 6 runs each (360) and ran
// out after 140 tail segments, silently dropping the last 60.
std::vector<Seg> expensiveThenCheap() {
    std::vector<Seg> segs;
    double x = 100.0, y = 100.0;
    for (int i = 0; i < 60; ++i) {
        double nx = x + ((i % 2) ? -9.0 : 9.0), ny = y + (((i / 2) % 2) ? -10.0 : 10.0);
        segs.push_back({x, y, 0.5, nx, ny, 0.5});
        x = nx;
        y = ny;
    }
    for (int i = 0; i < 200; ++i) {
        double nx = x + 1.5;
        segs.push_back({x, y, 0.5, nx, y, 0.5});
        x = nx;
    }
    return segs;
}

void testTailNotDropped() {
    std::vector<Seg> segs = expensiveThenCheap();
    std::vector<Rect> out;
    auto st = pearloverlay::rasterSegments(segs, kSW, kSH, 500, true, out);
    check(st.idealRuns == 800, "budget: case really is over budget");
    check(st.segmentsDrawn == 260, "budget: all 260 segments visible");
    check(st.emitted <= 500 && st.loopIterations <= 500, "budget: hard cap holds");
    check(st.emitted >= 260, "budget: every visible segment got >= 1 rect");
    check(verticesCovered(segs, out), "budget: every vertex incl. the cheap tail is drawn");
    check(covered(out, segs.back().bx, segs.back().by), "budget: path end point drawn");
}

void testUnderBudgetUnchanged() {
    std::vector<Seg> segs = expensiveThenCheap();
    std::vector<Rect> out;
    auto st = pearloverlay::rasterSegments(segs, kSW, kSH, 100000, true, out);
    check(st.emitted == st.idealRuns, "budget: under budget emits ideal runs exactly");
    check(verticesCovered(segs, out), "budget: under budget covers every vertex");
}

void testExactBudgetUsed() {
    std::vector<Seg> segs = expensiveThenCheap();
    std::vector<Rect> out;
    auto st = pearloverlay::rasterSegments(segs, kSW, kSH, 300, true, out);
    check(st.idealRuns > 300 && st.emitted == 300, "budget: over budget uses exactly the budget");
    check(verticesCovered(segs, out), "budget: tight budget still covers every vertex");
}

void testMoreSegmentsThanBudgetConnected() {
    // 400 connected short diagonal segments, budget 50: merged into chords,
    // the whole polyline is still covered end to end.
    std::vector<Seg> segs;
    double x = 20.0, y = 20.0;
    for (int i = 0; i < 400; ++i) {
        double nx = x + 1.0, ny = y + ((i % 2) ? 0.3 : 0.2);
        segs.push_back({x, y, 0.7, nx, ny, 0.7});
        x = nx;
        y = ny;
    }
    std::vector<Rect> out;
    auto st = pearloverlay::rasterSegments(segs, kSW, kSH, 50, true, out);
    check(st.emitted <= 50 && st.loopIterations <= 50, "chords: hard cap holds");
    check(st.emitted >= 40, "chords: budget is actually used");
    check(covered(out, segs.front().ax, segs.front().ay) && covered(out, segs.back().bx, segs.back().by),
          "chords: both ends of the path drawn");
    // Whole path sampled densely: every sample within a rect.
    bool all = true;
    for (Seg const& s : segs)
        for (int k = 0; k <= 4; ++k) {
            double t = k / 4.0;
            if (!covered(out, s.ax + (s.bx - s.ax) * t, s.ay + (s.by - s.ay) * t)) all = false;
        }
    check(all, "chords: no gap anywhere along the connected path");
}

void testChainsNeverBridged() {
    // Two connected pieces separated by a real gap (e.g. path left the
    // screen): merging must not draw across the gap.
    std::vector<Seg> segs;
    for (int i = 0; i < 100; ++i) segs.push_back({10.0 + i, 50.0 + 0.1 * i, 0.5, 11.0 + i, 50.1 + 0.1 * i, 0.5});
    for (int i = 0; i < 100; ++i) segs.push_back({10.0 + i, 200.0 + 0.1 * i, 0.5, 11.0 + i, 200.1 + 0.1 * i, 0.5});
    std::vector<Rect> out;
    auto st = pearloverlay::rasterSegments(segs, kSW, kSH, 20, true, out);
    check(st.emitted <= 20, "chains: hard cap holds");
    check(covered(out, 10.0, 50.0) && covered(out, 110.0, 210.0), "chains: both pieces drawn");
    check(!covered(out, 60.0, 125.0), "chains: gap between pieces stays empty");
}

void testShareByWeight() {
    auto s = pearloverlay::shareByWeight({5, 0, 3, 2}, 7);
    int  sum = 0;
    bool capped = true;
    int const w[4] = {5, 0, 3, 2};
    for (int i = 0; i < 4; ++i) {
        sum += s[i];
        if (s[i] > w[i] || s[i] < 0) capped = false;
    }
    check(sum == 7 && capped && s[1] == 0, "share: exact total, each share within its weight");
}

} // namespace

int main() {
    testTailNotDropped();
    testUnderBudgetUnchanged();
    testExactBudgetUsed();
    testMoreSegmentsThanBudgetConnected();
    testChainsNeverBridged();
    testShareByWeight();
    std::printf("\n%d passed, %d failed\n", gPass, gFail);
    return gFail ? 1 : 0;
}
