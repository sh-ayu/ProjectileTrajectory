#pragma once

#include "core/pearl_sim.h"
#include "mod/ConfigPanel.h"
#include "mod/OverlayRaster.h"

#include <algorithm>
#include <array>
#include <limits>
#include <numbers>
#include <optional>

namespace pearl::android {

struct Settings { bool enabled = true, pearl = true, pearlTime = true, bow = true, trident = true; };
inline constexpr char kDefaultConfig[] =
    "{\n  \"enabled\": true,\n  \"pearl\": true,\n  \"pearlTime\": true,\n  \"bow\": true,\n  \"trident\": true\n}\n";

// Strictly validates known keys; missing keys keep their legacy default (true).
// Any known key with a non-boolean value rejects the whole file.
template <class Json>
std::optional<Settings> readSettings(Json const& object) {
    if (!object.is_object()) return std::nullopt;
    Settings result;
    auto read = [&](char const* name, bool& value) {
        if (auto it = object.find(name); it != object.end()) {
            if (!it->is_boolean()) return false;
            value = it->template get<bool>();
        }
        return true;
    };
    if (!read("enabled", result.enabled) || !read("pearl", result.pearl)
        || !read("pearlTime", result.pearlTime) || !read("bow", result.bow)
        || !read("trident", result.trident)) {
        return std::nullopt;
    }
    return result;
}

inline bool worldPosition(Vec3 p) noexcept {
    return std::abs(p.x) <= 32'000'000 && std::abs(p.y) <= 4096 && std::abs(p.z) <= 32'000'000;
}

inline Vec3 look(float pitch, float yaw) noexcept {
    double const p = pitch * std::numbers::pi / 180., y = yaw * std::numbers::pi / 180.;
    return {-std::sin(y) * std::cos(p), -std::sin(p), std::cos(y) * std::cos(p)};
}

struct Cell { int x, y, z; friend bool operator==(Cell const&, Cell const&) = default; };
enum class Voxel { Open, Solid, Unknown };
struct RayHit { Voxel voxel; Vec3 pos; };

// Grid traversal, not shape collision. Do not bridge an unloaded chunk or
// turn an unknown cell into an apparent landing. Ties cross all axes at once.
template <class Sample>
RayHit castVoxels(Vec3 from, Vec3 to, Sample&& sample) {
    if (!worldPosition(from) || !worldPosition(to)) return {Voxel::Unknown, from};
    auto const d = to - from;
    std::array<double, 3> a{from.x, from.y, from.z}, delta{d.x, d.y, d.z};
    std::array<double, 3> crossing{}, stride{};
    std::array<int, 3> cell{}, sign{};
    for (std::size_t j = 0; j < 3; ++j) {
        cell[j] = static_cast<int>(std::floor(a[j]));
        sign[j] = (delta[j] > 0) - (delta[j] < 0);
        if (sign[j] == 0) {
            crossing[j] = stride[j] = std::numeric_limits<double>::infinity();
        } else {
            if (sign[j] < 0 && a[j] == cell[j]) --cell[j];
            crossing[j] = (cell[j] + (sign[j] > 0) - a[j]) / delta[j];
            stride[j] = 1. / std::abs(delta[j]);
        }
    }
    double t = 0;
    for (int limit = 16; limit > 0; --limit) {
        auto const voxel = sample(Cell{cell[0], cell[1], cell[2]});
        if (voxel != Voxel::Open) return {voxel, from + d * t};
        t = std::min({crossing[0], crossing[1], crossing[2]});
        if (t > 1.) return {Voxel::Open, to};
        for (std::size_t j = 0; j < 3; ++j) {
            if (crossing[j] <= t + 1e-10) {
                cell[j] += sign[j];
                crossing[j] += stride[j];
            }
        }
    }
    return {Voxel::Unknown, from};
}

template <class Sample>
SimResult predict(Vec3 from, Vec3 velocity, Sample&& sample, bool arrow = false) {
    bool unknown = false;
    auto hit = [&](Vec3 const& a, Vec3 const& b, Vec3& end) {
        auto const result = castVoxels(a, b, sample);
        unknown = result.voxel == Voxel::Unknown;
        end = result.pos;
        return result.voxel != Voxel::Open;
    };
    auto result = arrow ? simulateArrowTrajectory(from, velocity, ArrowConfig{}, hit)
                        : simulateTrajectory(from, velocity, SimConfig{}, hit);
    if (unknown || (result.hit && result.hitTicks <= 0.0)) {
        result.hit = false;
        result.hitPos = {};
        result.hitTicks = 0;
    }
    return result;
}

struct PaintRect { float x0, y0, x1, y1; pearlpanel::Rgb rgb; };
inline constexpr int kPathBudget = 280;
inline constexpr pearlpanel::Rgb kArrowColor{0.95f, 0.72f, 0.33f};

// Rectangles only: ETA uses the shared glyph raster and doesn't call the game
// text API or pass any C++ allocator-owned object to the engine.
inline std::vector<PaintRect> overlay(SimResult const& path, CameraBasis const& basis,
                                      float w, float h, bool showPath, bool showTime,
                                      std::vector<double> const& tracked = {},
                                      pearlpanel::Rgb color = pearlpanel::kColAccent) {
    std::vector<PaintRect> out;
    if (!(w >= 100 && w <= 16384 && h >= 60 && h <= 16384)) return out;
    auto rect = [&](double x0, double y0, double x1, double y1, pearlpanel::Rgb rgb) {
        x0 = std::clamp(x0, 0., double(w)); x1 = std::clamp(x1, 0., double(w));
        y0 = std::clamp(y0, 0., double(h)); y1 = std::clamp(y1, 0., double(h));
        if (x0 < x1 && y0 < y1) out.push_back({float(x0), float(y0), float(x1), float(y1), rgb});
    };
    if (showPath && !path.points.empty()) {
        std::vector<pearloverlay::Seg> segments;
        auto project = [&](Vec3 p) {
            return projectPointWithBasis(p, basis.pos, basis.right, basis.up, basis.forward,
                                         basis.fovYDeg, basis.aspect, w, h);
        };
        auto prev = project(path.points.front());
        for (std::size_t i = 1; i < path.points.size(); ++i) {
            auto const p = project(path.points[i]);
            if (!prev.behind && !p.behind) segments.push_back({prev.x, prev.y, .65, p.x, p.y, .65});
            prev = p;
        }
        std::vector<pearloverlay::Rect> pixels;
        pearloverlay::rasterSegments(segments, w, h, kPathBudget, true, pixels);
        for (auto const& p : pixels) rect(p.x0, p.y0, p.x1, p.y1, color);
        if (path.hit) {
            auto const p = project(path.hitPos);
            if (!p.behind && !p.offscreen) {
                // Hollow square marks the known-solid voxel entry point.
                rect(p.x - 3, p.y - 3, p.x + 3, p.y - 2, color);
                rect(p.x - 3, p.y + 2, p.x + 3, p.y + 3, color);
                rect(p.x - 3, p.y - 2, p.x - 2, p.y + 2, color);
                rect(p.x + 2, p.y - 2, p.x + 3, p.y + 2, color);
            }
        }
    }
    if (showTime) {
        auto const time = path.hit ? std::optional{hitSeconds(path)} : std::nullopt;
        for (auto const& p : pearlpanel::buildPearlEtaStack(time, tracked, 0, 0, w, h)) {
            rect(p.x0, p.y0, p.x1, p.y1, p.color);
        }
    }
    return out;
}
} // namespace pearl::android
