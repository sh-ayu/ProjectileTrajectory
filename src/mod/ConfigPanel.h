#pragma once
// Shared ETA badge layout. No keyboard or platform dependencies.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/pearl_sim.h"

namespace pearlpanel {
// --- Drawing ------------------------------------------------------------

struct Rgb {
    float r = 0.0f, g = 0.0f, b = 0.0f;
};
struct PanelRect {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    Rgb   color;
};

// Palette: dark slate panel, ender-pearl teal accent, amber for in-flight ETA.
inline constexpr Rgb kColBg{0.082f, 0.094f, 0.114f};           // #15181D
inline constexpr Rgb kColBorder{0.180f, 0.204f, 0.239f};       // #2E343D
inline constexpr Rgb kColAccent{0.235f, 0.784f, 0.706f};       // #3CC8B4
inline constexpr Rgb kColFlightAccent{0.941f, 0.706f, 0.298f}; // #F0B44C
inline constexpr Rgb kColTitle{0.902f, 0.918f, 0.941f};        // #E6EAF0

// Layout in UI units (GUI-scaled, like the overlay).
inline constexpr float  kGlyphW           = 5.0f;
inline constexpr float  kGlyphH           = 7.0f;
inline constexpr float  kGlyphAdv         = 6.0f;
inline constexpr float  kEtaBadgeH        = kGlyphH + 6.0f;
inline constexpr float  kEtaBadgeGap      = 2.0f;
inline constexpr size_t kMaxEtaRects      = 128;  // hard cap for single ETA badge
inline constexpr size_t kMaxEtaFlightRows = 4;    // max stacked in-flight pearl timers
inline constexpr size_t kMaxEtaStackRects = 512;  // hard cap for stacked ETA badges

// 5x7 glyph rows, bit 4 = leftmost column. Unknown characters draw nothing.
inline uint8_t const* glyphRows(char c) noexcept {
    static constexpr uint8_t kLetters[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // A
        {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, // B
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, // C
        {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}, // D
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, // E
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, // F
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, // G
        {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // H
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, // I
        {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, // J
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, // K
        {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, // L
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, // M
        {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}, // N
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // O
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, // Q
        {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, // S
        {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // U
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, // V
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, // W
        {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}, // X
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, // Y
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}, // Z
    };
    static constexpr uint8_t kDigits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, // 0
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, // 1
        {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, // 2
        {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, // 3
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, // 4
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, // 5
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, // 6
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, // 7
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, // 8
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, // 9
    };
    static constexpr uint8_t kColon[7]  = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00};
    static constexpr uint8_t kDash[7]   = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static constexpr uint8_t kDot[7]    = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return kLetters[c - 'A'];
    if (c >= '0' && c <= '9') return kDigits[c - '0'];
    if (c == ':') return kColon;
    if (c == '-') return kDash;
    if (c == '.') return kDot;
    return nullptr;
}

inline uint8_t const* glyphRowsExact(char c) noexcept {
    static constexpr uint8_t kLowerS[7] = {0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E};
    if (c == 's') return kLowerS;
    return glyphRows(c);
}

inline float textWidth(std::string_view text) noexcept {
    return text.empty() ? 0.0f : static_cast<float>(text.size()) * kGlyphAdv - (kGlyphAdv - kGlyphW);
}

// One rect per horizontal run of lit pixels in each glyph row.
inline void pushText(
    std::vector<PanelRect>& out, float x, float y, std::string_view text, Rgb color, bool exactCase = false
) {
    for (char ch : text) {
        if (uint8_t const* rows = exactCase ? glyphRowsExact(ch) : glyphRows(ch)) {
            for (int ry = 0; ry < 7; ++ry) {
                int col = 0;
                while (col < 5) {
                    if (!(rows[ry] & (0x10 >> col))) {
                        ++col;
                        continue;
                    }
                    int const start = col;
                    while (col < 5 && (rows[ry] & (0x10 >> col))) ++col;
                    out.push_back({x + start, y + ry, x + col, y + ry + 1, color});
                }
            }
        }
        x += kGlyphAdv;
    }
}

inline void pushBox(std::vector<PanelRect>& out, float x0, float y0, float x1, float y1, Rgb color) {
    out.push_back({x0, y0, x1, y1, color});
}


// Formats predicted flight duration in seconds to two decimal places ("1.35s").
// Locale-independent integer rounding; returns empty on negative/non-finite.
inline std::string formatPearlEta(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) return {};
    if (seconds > 99.99) seconds = 99.99;
    long long const cs    = static_cast<long long>(std::llround(seconds * 100.0));
    long long const whole = cs / 100;
    long long const frac  = cs % 100;
    std::string     out   = std::to_string(whole);
    out.push_back('.');
    out.push_back(static_cast<char>('0' + (frac / 10)));
    out.push_back(static_cast<char>('0' + (frac % 10)));
    out.push_back('s');
    return out;
}

// Compact ETA badge anchored just below-right of the crosshair (screen center)
// in absolute GUI coordinates. Empty on invalid seconds or tiny viewports.
inline std::vector<PanelRect> buildPearlEtaBadge(double seconds, float ox, float oy, float sw, float sh) {
    std::vector<PanelRect> out;
    std::string const      label = formatPearlEta(seconds);
    if (label.empty() || !(sw > 0.0f) || !(sh > 0.0f)) return out;
    float const tw = textWidth(label);
    float const bw = tw + 8.0f;
    float const bh = kEtaBadgeH;
    if (sw < bw + 4.0f || sh < bh + 4.0f) return out;
    float x = std::floor(ox + sw * 0.5f + 8.0f);
    float y = std::floor(oy + sh * 0.5f + 8.0f);
    if (x + bw > ox + sw - 2.0f) x = ox + sw - 2.0f - bw;
    if (y + bh > oy + sh - 2.0f) y = oy + sh - 2.0f - bh;
    if (x < ox + 2.0f) x = ox + 2.0f;
    if (y < oy + 2.0f) y = oy + 2.0f;
    out.reserve(64);
    pushBox(out, x, y, x + bw, y + bh, kColBorder);
    pushBox(out, x + 1.0f, y + 1.0f, x + bw - 1.0f, y + bh - 1.0f, kColBg);
    pushBox(out, x + 1.0f, y + 1.0f, x + 2.0f, y + bh - 1.0f, kColAccent);
    pushText(out, x + 4.0f, y + 3.0f, label, kColTitle, true);
    if (out.size() > kMaxEtaRects) out.resize(kMaxEtaRects);
    return out;
}

// Vertical stack of ETA badges below-right of the crosshair: optional aimed
// preview ETA (teal accent) on top, followed by up to kMaxDisplayedPearls
// active in-flight pearl countdowns (amber accent). Empty when nothing valid
// fits in the viewport.
inline std::vector<PanelRect> buildPearlEtaStack(
    std::optional<double>      previewSeconds,
    std::vector<double> const& flightSeconds,
    float ox, float oy, float sw, float sh
) {
    struct RowItem {
        std::string label;
        Rgb         accent;
    };
    std::vector<RowItem> rows;
    rows.reserve(1 + flightSeconds.size());
    if (previewSeconds.has_value()) {
        std::string lbl = formatPearlEta(*previewSeconds);
        if (!lbl.empty()) rows.push_back({std::move(lbl), kColAccent});
    }
    for (double sec : flightSeconds) {
        if (rows.size() >= (previewSeconds.has_value() ? 1u : 0u) + kMaxEtaFlightRows) break;
        std::string lbl = formatPearlEta(sec);
        if (!lbl.empty()) rows.push_back({std::move(lbl), kColFlightAccent});
    }
    std::vector<PanelRect> out;
    if (rows.empty() || !(sw > 0.0f) || !(sh > 0.0f)) return out;
    float maxW = 0.0f;
    for (auto const& r : rows) {
        float const w = textWidth(r.label) + 8.0f;
        if (w > maxW) maxW = w;
    }
    float const totalH = static_cast<float>(rows.size()) * kEtaBadgeH
                       + static_cast<float>(rows.size() - 1) * kEtaBadgeGap;
    if (sw < maxW + 4.0f || sh < kEtaBadgeH + 4.0f) return out;
    float x = std::floor(ox + sw * 0.5f + 8.0f);
    float y = std::floor(oy + sh * 0.5f + 8.0f);
    if (x + maxW > ox + sw - 2.0f) x = ox + sw - 2.0f - maxW;
    if (y + totalH > oy + sh - 2.0f) y = oy + sh - 2.0f - totalH;
    if (x < ox + 2.0f) x = ox + 2.0f;
    if (y < oy + 2.0f) y = oy + 2.0f;
    out.reserve(rows.size() * 64);
    for (size_t i = 0; i < rows.size(); ++i) {
        float const ry = y + static_cast<float>(i) * (kEtaBadgeH + kEtaBadgeGap);
        if (ry + kEtaBadgeH > oy + sh - 1.0f) break;
        float const bw = textWidth(rows[i].label) + 8.0f;
        pushBox(out, x, ry, x + bw, ry + kEtaBadgeH, kColBorder);
        pushBox(out, x + 1.0f, ry + 1.0f, x + bw - 1.0f, ry + kEtaBadgeH - 1.0f, kColBg);
        pushBox(out, x + 1.0f, ry + 1.0f, x + 2.0f, ry + kEtaBadgeH - 1.0f, rows[i].accent);
        pushText(out, x + 4.0f, ry + 3.0f, rows[i].label, kColTitle, true);
    }
    if (out.size() > kMaxEtaStackRects) out.resize(kMaxEtaStackRects);
    return out;
}

} // namespace pearlpanel

