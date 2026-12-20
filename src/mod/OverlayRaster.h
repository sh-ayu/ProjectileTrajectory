// ProjectileTrajectory overlay rasteriser: turns screen-space polylines and convex
// polygons into axis-aligned rectangles for UIRenderContext::fillRectangle
// (the only verified 2D primitive). Header-only and LeviLamina-free so the
// geometry and its cost bounds are unit-tested (tests/test_pearl.cpp).
//
// Cost model. Each emitted Rect is one fillRectangle call, so the work per
// frame is bounded by the caller's budgets, never by how far a segment
// extends off screen:
//  * Segments are clipped to the screen (plus a margin wider than any line)
//    BEFORE iterating, so offscreen length costs nothing.
//  * Each segment is covered by "runs" along its major axis. A run is as
//    long as possible while the line's cross-axis drift inside it stays
//    <= its half width: an axis-aligned edge is ONE rect, a shallow diagonal
//    a few, a 45-degree diagonal one per UI unit (the old fixed step).
//  * If a polyline's ideal run count exceeds its budget, every visible
//    segment still gets >= 1 run and the rest of the budget is shared by
//    complexity, so runs get longer (coarser steps) but no segment — in
//    particular not the tail of the path — is dropped. Each rect's cross
//    extent widens to cover the drift, so the line stays continuous.
//  * If there are more visible segments than budget, consecutive connected
//    segments are merged into chords; only more disconnected on-screen
//    pieces than budget can lose anything (see rasterSegments).
//  * Polygon fills use at most `maxStrips` horizontal strips.

#pragma once

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace pearloverlay {

// Screen-space rect in rect-local coordinates. `horiz` records the run
// direction of line runs (for padCross); fills leave it at true.
struct Rect {
    float x0, y0, x1, y1;
    bool  horiz = true;
};

// One screen segment with a half width at each end (linearly interpolated).
struct Seg {
    double ax, ay, aHalf, bx, by, bHalf;
};

inline Seg verticalGuide(double width, double height, double y) noexcept {
    return {width * 0.5, height * 0.5, 0.55, width * 0.5, std::max(height * 0.5, y), 0.55};
}

struct RasterStats {
    int segmentsIn      = 0; // segments offered
    int segmentsDrawn   = 0; // segments that survived guards and clipping
    int idealRuns       = 0; // runs needed at full quality
    int emitted         = 0; // rects produced (== fillRectangle calls)
    int loopIterations  = 0; // run-loop iterations (bounded by budget)
};

// Liang-Barsky clip of segment s to [x0,x1]x[y0,y1]. Half widths are
// interpolated to the clipped endpoints. Returns false when nothing remains.
inline bool clipSeg(Seg& s, double x0, double y0, double x1, double y1) {
    double dx = s.bx - s.ax, dy = s.by - s.ay;
    double t0 = 0.0, t1 = 1.0;
    double const p[4] = {-dx, dx, -dy, dy};
    double const q[4] = {s.ax - x0, x1 - s.ax, s.ay - y0, y1 - s.ay};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            if (q[i] < 0.0) return false; // parallel and outside
            continue;
        }
        double r = q[i] / p[i];
        if (p[i] < 0.0) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
    }
    if (!(t1 > t0)) return false;
    double const ah = s.aHalf, bh = s.bHalf;
    Seg c{
        s.ax + dx * t0, s.ay + dy * t0, ah + (bh - ah) * t0,
        s.ax + dx * t1, s.ay + dy * t1, ah + (bh - ah) * t1,
    };
    s = c;
    return true;
}

// Ideal run count for a (clipped) segment: runs as long as possible while
// cross-axis drift per run stays <= the thinner end's half width (>= 0.5).
inline int idealRunCount(Seg const& s) {
    double dx = std::abs(s.bx - s.ax), dy = std::abs(s.by - s.ay);
    double major = std::max(dx, dy), minor = std::min(dx, dy);
    if (!(major > 1e-9)) return 0;
    double tol = std::max(0.5, std::min(s.aHalf, s.bHalf));
    if (minor <= 1e-9) return 1;                          // axis-aligned: one rect
    double run = std::max(1.0, tol * major / minor);       // >= 1 UI unit per run
    return std::max(1, static_cast<int>(std::ceil(major / run)));
}

// Emit exactly `runs` rects covering segment s. Runs abut along the major
// axis (no overlap, so translucent shadows never double up); each rect's
// cross extent is mid +- max(half, drift/2) so neighbours always overlap or
// touch across the axis (continuous line at any run length).
inline void emitRuns(Seg const& s, int runs, std::vector<Rect>& out) {
    double dx = s.bx - s.ax, dy = s.by - s.ay;
    bool   horiz = std::abs(dx) >= std::abs(dy);
    double cross = horiz ? std::abs(dy) : std::abs(dx);
    double drift = cross / runs;
    for (int k = 0; k < runs; ++k) {
        double t0 = static_cast<double>(k) / runs;
        double t1 = static_cast<double>(k + 1) / runs;
        double tm = (t0 + t1) * 0.5;
        double h  = std::max(s.aHalf + (s.bHalf - s.aHalf) * tm, drift * 0.5);
        double cx = s.ax + dx * tm, cy = s.ay + dy * tm;
        if (horiz) {
            double x0 = s.ax + dx * t0, x1 = s.ax + dx * t1;
            out.push_back({static_cast<float>(std::min(x0, x1)), static_cast<float>(cy - h),
                           static_cast<float>(std::max(x0, x1)), static_cast<float>(cy + h), true});
        } else {
            double y0 = s.ay + dy * t0, y1 = s.ay + dy * t1;
            out.push_back({static_cast<float>(cx - h), static_cast<float>(std::min(y0, y1)),
                           static_cast<float>(cx + h), static_cast<float>(std::max(y0, y1)), false});
        }
    }
}

// Split `total` units over items in proportion to `weight` (largest
// remainder, ties to the lower index). Requires total <= sum(weight); then
// every share is <= its weight and the shares sum to exactly `total`.
inline std::vector<int> shareByWeight(std::vector<int> const& weight, int total) {
    std::vector<int> share(weight.size(), 0);
    long long        sum = 0;
    for (int w : weight) sum += w;
    if (total <= 0 || sum <= 0) return share;
    std::vector<std::pair<long long, size_t>> rem; // (remainder, index)
    rem.reserve(weight.size());
    long long given = 0;
    for (size_t i = 0; i < weight.size(); ++i) {
        long long p = static_cast<long long>(weight[i]) * total;
        share[i]    = static_cast<int>(p / sum);
        given      += share[i];
        rem.push_back({p % sum, i});
    }
    std::sort(rem.begin(), rem.end(), [](auto const& a, auto const& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    for (size_t k = 0; k < rem.size() && given < total; ++k) {
        if (share[rem[k].second] >= weight[rem[k].second]) continue;
        ++share[rem[k].second];
        ++given;
    }
    return share;
}

// Rasterise a set of segments into at most `budget` rects (appended to
// `out`). `blowupGuard`: drop segments whose UNCLIPPED major length exceeds
// 4*(sw+sh) — used for the path, where such a segment means a point just in
// front of the near plane (preserves the original renderer's behaviour).
// Face edges pass false: their corners are known-good, and clipping makes
// huge near-target edges cheap.
//
// Budget allocation, in segment order (the input is a polyline for the
// path):
//  * idealRuns <= budget: every segment at full quality.
//  * visible segments <= budget: each gets 1 run, the remaining budget is
//    shared by extra complexity (ideal - 1). Nothing visible is dropped.
//  * visible segments > budget: segments are grouped into connected chains
//    (end of one == start of the next after clipping; a screen exit or a
//    guard-dropped segment starts a new chain). Each chain keeps >= 1 rect
//    and its consecutive segments are merged into that many chords, so the
//    whole chain is still covered end to end, only coarser. Gaps between
//    chains are real (offscreen or guarded) and are never bridged. Only if
//    there are more chains than budget are the later chains dropped.
//    (The mod's path has <= 300 ticks against a 500 budget, so this branch
//    is a safety net, not a normal case.)
inline RasterStats rasterSegments(
    std::vector<Seg> const& segs,
    double                  sw,
    double                  sh,
    int                     budget,
    bool                    blowupGuard,
    std::vector<Rect>&      out
) {
    RasterStats st;
    st.segmentsIn = static_cast<int>(segs.size());
    if (budget <= 0 || !(sw > 0.0) || !(sh > 0.0)) return st;

    std::vector<Seg> clipped;
    std::vector<int> ideal;
    clipped.reserve(segs.size());
    ideal.reserve(segs.size());
    for (Seg s : segs) {
        double major = std::max(std::abs(s.bx - s.ax), std::abs(s.by - s.ay));
        if (!(major > 1e-9)) continue;
        if (blowupGuard && major > 4.0 * (sw + sh)) continue;
        // Margin: wider than any half width, so a line hugging the screen
        // border is still drawn up to the edge.
        double m = std::max(s.aHalf, s.bHalf) + 2.0;
        if (!clipSeg(s, -m, -m, sw + m, sh + m)) continue;
        int n = idealRunCount(s);
        if (n <= 0) continue;
        clipped.push_back(s);
        ideal.push_back(n);
        st.idealRuns += n;
    }
    st.segmentsDrawn = static_cast<int>(clipped.size());
    if (clipped.empty()) return st;

    size_t const start = out.size();
    auto         emit  = [&](Seg const& s, int n) {
        emitRuns(s, n, out);
        st.loopIterations += n;
    };
    int const count = st.segmentsDrawn;

    if (st.idealRuns <= budget || count <= budget) {
        // Every visible segment gets >= 1 run; spare budget follows
        // complexity, capped at the ideal count.
        std::vector<int> runs = ideal;
        if (st.idealRuns > budget) {
            std::vector<int> extra(ideal.size());
            for (size_t i = 0; i < ideal.size(); ++i) extra[i] = ideal[i] - 1;
            std::vector<int> share = shareByWeight(extra, budget - count);
            for (size_t i = 0; i < ideal.size(); ++i) runs[i] = 1 + share[i];
        }
        for (size_t i = 0; i < clipped.size(); ++i) emit(clipped[i], runs[i]);
    } else {
        // More visible segments than budget: merge connected neighbours.
        std::vector<size_t> chainStart{0};
        for (size_t i = 1; i < clipped.size(); ++i) {
            Seg const& p = clipped[i - 1];
            Seg const& c = clipped[i];
            double tol = 1e-6 * std::max({1.0, std::abs(c.ax), std::abs(c.ay)});
            if (std::abs(p.bx - c.ax) > tol || std::abs(p.by - c.ay) > tol) chainStart.push_back(i);
        }
        size_t const chains = std::min(chainStart.size(), static_cast<size_t>(budget));
        chainStart.push_back(clipped.size());
        std::vector<int> extra(chains);
        for (size_t j = 0; j < chains; ++j) extra[j] = static_cast<int>(chainStart[j + 1] - chainStart[j]) - 1;
        std::vector<int> share = shareByWeight(extra, budget - static_cast<int>(chains));
        for (size_t j = 0; j < chains; ++j) {
            size_t const first = chainStart[j], len = chainStart[j + 1] - first;
            size_t const pieces = 1 + static_cast<size_t>(share[j]); // 1..len
            for (size_t k = 0; k < pieces; ++k) {
                Seg const& a = clipped[first + len * k / pieces];
                Seg const& b = clipped[first + len * (k + 1) / pieces - 1];
                Seg chord{a.ax, a.ay, a.aHalf, b.bx, b.by, b.bHalf};
                if (idealRunCount(chord) > 0) emit(chord, 1);
            }
        }
    }
    st.emitted = static_cast<int>(out.size() - start);
    return st;
}

// Horizontal span of a convex polygon at height y. False if y misses it.
inline bool convexSpanAt(double const (*pts)[2], int n, double y, double& xl, double& xr) {
    xl = 1e300;
    xr = -1e300;
    for (int i = 0; i < n; ++i) {
        double const* a = pts[i];
        double const* b = pts[(i + 1) % n];
        if ((a[1] <= y && b[1] > y) || (b[1] <= y && a[1] > y)) {
            double x = a[0] + (y - a[1]) / (b[1] - a[1]) * (b[0] - a[0]);
            xl = std::min(xl, x);
            xr = std::max(xr, x);
        }
    }
    return xr >= xl;
}

// Fill a convex polygon with at most `maxStrips` horizontal strips, clamped
// to the screen. Each strip spans the INTERSECTION of the polygon's spans at
// its top and bottom, which for a convex polygon lies entirely inside it —
// the tint never spills past the face onto a neighbouring block. Strips
// abut vertically, so translucency is even.
inline int scanFillConvex(
    std::vector<Rect>& out,
    double const (*pts)[2],
    int    n,
    double sw,
    double sh,
    int    maxStrips
) {
    if (n < 3 || maxStrips <= 0) return 0;
    double minY = pts[0][1], maxY = pts[0][1];
    for (int i = 1; i < n; ++i) {
        minY = std::min(minY, pts[i][1]);
        maxY = std::max(maxY, pts[i][1]);
    }
    minY = std::max(minY, 0.0);
    maxY = std::min(maxY, sh);
    if (!(maxY > minY)) return 0;
    int const strips = std::max(1, std::min(maxStrips, static_cast<int>(std::ceil(maxY - minY))));
    double const step = (maxY - minY) / strips;
    int emitted = 0;
    for (int k = 0; k < strips; ++k) {
        double yt = minY + step * k, yb = (k + 1 == strips) ? maxY : minY + step * (k + 1);
        double eps = std::min(1e-6, (yb - yt) * 0.25);
        double l0, r0, l1, r1;
        if (!convexSpanAt(pts, n, yt + eps, l0, r0) || !convexSpanAt(pts, n, yb - eps, l1, r1)) continue;
        double xl = std::max({l0, l1, 0.0});
        double xr = std::min({r0, r1, sw});
        if (!(xr > xl)) continue;
        out.push_back({static_cast<float>(xl), static_cast<float>(yt), static_cast<float>(xr), static_cast<float>(yb)});
        ++emitted;
    }
    return emitted;
}

} // namespace pearloverlay
