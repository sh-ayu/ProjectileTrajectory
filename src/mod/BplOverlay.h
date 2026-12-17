#pragma once

// Opt-in BedrockPackLab overlay handoff (BplSubmitOverlayV1).
//
// This header is LeviLamina-free and Windows-free so the ABI contract is
// unit-tested (tests/test_pearl.cpp): exact field order/size, RGBA packing
// (R low, A high), and the item cap. The live resolve + call lives in
// PearlMod.cpp and degrades to the unchanged local fillRectangle draws when
// BedrockPackLab.dll (or the export) is absent or declines the batch.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pearlbpl {

// Must match BPL's BplOverlayItemV1 exactly: float x0,y0,x1,y1,size;
// uint32_t rgba,kind; char text[48]. Total 76 bytes, standard layout.
struct BplOverlayItemV1 {
    float    x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f, size = 0.0f;
    uint32_t rgba = 0, kind = 0;
    char     text[48] = {};
};
static_assert(sizeof(BplOverlayItemV1) == 76, "BplOverlayItemV1 must be 76 bytes");
static_assert(offsetof(BplOverlayItemV1, x0) == 0, "x0 offset");
static_assert(offsetof(BplOverlayItemV1, y0) == 4, "y0 offset");
static_assert(offsetof(BplOverlayItemV1, x1) == 8, "x1 offset");
static_assert(offsetof(BplOverlayItemV1, y1) == 12, "y1 offset");
static_assert(offsetof(BplOverlayItemV1, size) == 16, "size offset");
static_assert(offsetof(BplOverlayItemV1, rgba) == 20, "rgba offset");
static_assert(offsetof(BplOverlayItemV1, kind) == 24, "kind offset");
static_assert(offsetof(BplOverlayItemV1, text) == 28, "text offset");

inline constexpr uint32_t kBplSourcePearl  = 1;    // this mod's source id
inline constexpr uint32_t kBplKindFillRect = 0;    // filled rect (size/text zero)
inline constexpr size_t   kBplMaxItems     = 1024; // per-batch cap (budgets sum to <=1020)

// Pack R(low)..A(high) from 0..1 floats; channels clamp, alpha rounds half up.
inline uint32_t bplPackRgba(float r, float g, float b, float a) noexcept {
    auto byte = [](float v) -> uint32_t {
        float c = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        return static_cast<uint32_t>(c * 255.0f + 0.5f);
    };
    return byte(r) | (byte(g) << 8) | (byte(b) << 16) | (byte(a) << 24);
}

// Function type of BPL's extern "C" int __cdecl BplSubmitOverlayV1(...).
using BplSubmitFn = int(__cdecl*)(
    uint32_t source, float guiW, float guiH, float clipX0, float clipY0, float clipX1, float clipY1,
    BplOverlayItemV1 const* items, uint32_t count
) noexcept;

// Append one filled rect (absolute GUI coords, zeroed size/text). False when
// the batch is already at the cap — the caller then keeps local drawing.
inline bool bplPushRect(
    std::vector<BplOverlayItemV1>& out, float x0, float y0, float x1, float y1, uint32_t rgba
) {
    if (out.size() >= kBplMaxItems) return false;
    BplOverlayItemV1 it{};
    it.x0   = x0;
    it.y0   = y0;
    it.x1   = x1;
    it.y1   = y1;
    it.rgba = rgba;
    it.kind = kBplKindFillRect;
    out.push_back(it);
    return true;
}

} // namespace pearlbpl
