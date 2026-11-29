#include "util/appicon.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ta::appicon {

namespace {

struct Col { float r, g, b, a; };
constexpr Col hex(uint32_t rgb, float a = 1.0f) {
    return {float((rgb >> 16) & 255) / 255.0f, float((rgb >> 8) & 255) / 255.0f,
            float(rgb & 255) / 255.0f, a};
}

// A floating-point RGBA canvas we composite shapes onto (source-over), then
// box-downsample. All coordinates are in supersampled pixels.
struct Canvas {
    int w;
    std::vector<Col> px;   // straight (non-premultiplied) RGBA
    explicit Canvas(int side) : w(side), px(size_t(side) * side, {0, 0, 0, 0}) {}

    void over(int x, int y, Col s) {
        if (x < 0 || y < 0 || x >= w || y >= w || s.a <= 0) return;
        Col& d = px[size_t(y) * w + x];
        float oa = s.a + d.a * (1 - s.a);
        if (oa <= 1e-6f) { d = {0, 0, 0, 0}; return; }
        d.r = (s.r * s.a + d.r * d.a * (1 - s.a)) / oa;
        d.g = (s.g * s.a + d.g * d.a * (1 - s.a)) / oa;
        d.b = (s.b * s.a + d.b * d.a * (1 - s.a)) / oa;
        d.a = oa;
    }

    void disk(float cx, float cy, float rad, Col c) {
        int x0 = int(cx - rad) - 1, x1 = int(cx + rad) + 1;
        int y0 = int(cy - rad) - 1, y1 = int(cy + rad) + 1;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                if (dx * dx + dy * dy <= rad * rad) over(x, y, c);
            }
    }

    // Ring segment (annulus wedge) between angles a0..a1 (radians, 0 = +x, CCW).
    void arc(float cx, float cy, float rIn, float rOut, float a0, float a1, Col c) {
        int x0 = int(cx - rOut) - 1, x1 = int(cx + rOut) + 1;
        int y0 = int(cy - rOut) - 1, y1 = int(cy + rOut) + 1;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float d = std::sqrt(dx * dx + dy * dy);
                if (d < rIn || d > rOut) continue;
                float ang = std::atan2(-dy, dx);   // screen y is down
                if (ang < 0) ang += 6.2831853f;
                if (ang >= a0 && ang <= a1) over(x, y, c);
            }
    }

    // Filled convex/simple polygon (even-odd scanline).
    void poly(const std::vector<std::array<float, 2>>& p, Col c) {
        float miny = 1e9f, maxy = -1e9f;
        for (auto& v : p) { miny = std::min(miny, v[1]); maxy = std::max(maxy, v[1]); }
        for (int y = int(miny); y <= int(maxy); ++y) {
            float yc = y + 0.5f;
            std::vector<float> xs;
            for (size_t i = 0, n = p.size(); i < n; ++i) {
                auto& a = p[i];
                auto& b = p[(i + 1) % n];
                if ((a[1] <= yc) != (b[1] <= yc)) {
                    float t = (yc - a[1]) / (b[1] - a[1]);
                    xs.push_back(a[0] + t * (b[0] - a[0]));
                }
            }
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2)
                for (int x = int(xs[i]); x <= int(xs[i + 1]); ++x) over(x, y, c);
        }
    }

    void rect(float x0, float y0, float x1, float y1, Col c) {
        poly({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, c);
    }

    // Rounded-rect badge with a vertical top->bottom gradient + border ring.
    void badge(float m, float rad, Col top, Col bot, Col border, float bw) {
        auto inRR = [&](float x, float y, float inset) {
            float lx = m + inset, hy = w - m - inset, r = rad - inset;
            float ax = std::clamp(x, lx + r, w - m - inset - r);
            float ay = std::clamp(y, lx + r, hy - r);
            float dx = x - ax, dy = y - ay;
            return dx * dx + dy * dy <= r * r &&
                   x >= lx && x <= w - m - inset && y >= lx && y <= hy;
        };
        for (int y = 0; y < w; ++y)
            for (int x = 0; x < w; ++x) {
                float fx = x + 0.5f, fy = y + 0.5f;
                if (inRR(fx, fy, bw)) {
                    float t = (fy - m) / (w - 2 * m);
                    over(x, y, {top.r + (bot.r - top.r) * t, top.g + (bot.g - top.g) * t,
                                top.b + (bot.b - top.b) * t, 1});
                } else if (inRR(fx, fy, 0)) {
                    over(x, y, border);
                }
            }
    }
};

// Client: an armoured octagonal plate, amber targeting brackets and a glowing plasma
// core -- a war-machine emblem of our own (no game insignia).
void drawWarMachine(Canvas& c, float S) {
    const Col steelHi = hex(0xC3CCD6), steel = hex(0x8C98A6), steelSh = hex(0x5A6573), rim = hex(0x262C34);
    const Col amber = hex(0xF2A23A), core = hex(0x0C1A12);
    const float cx = S / 2, cy = S / 2;
    auto octagon = [&](float r) {
        std::vector<std::array<float, 2>> p;
        for (int k = 0; k < 8; ++k) {
            const float a = 0.3926991f + float(k) * 0.7853982f;
            p.push_back({cx + r * std::cos(a), cy - r * std::sin(a)});
        }
        return p;
    };
    c.poly(octagon(S * 0.33f), steelSh);
    // Light from the top left: the upper-left half of the plate brighter.
    {
        auto o = octagon(S * 0.33f);
        c.poly({o[1], o[2], o[3], o[4], o[5]}, steel);
        c.poly({o[2], o[3], o[4]}, steelHi);
    }
    c.poly(octagon(S * 0.255f), rim);
    // Rivets on the rim.
    for (int k = 0; k < 4; ++k) {
        const float a = 0.7853982f + float(k) * 1.5707963f;
        c.disk(cx + S * 0.29f * std::cos(a), cy - S * 0.29f * std::sin(a), S * 0.018f, rim);
    }
    // Targeting brackets round the core.
    const float b = S * 0.17f, len = S * 0.07f, th = S * 0.026f;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
            const float x = cx + float(sx) * b, y = cy + float(sy) * b;
            c.rect(std::min(x, x - float(sx) * len), std::min(y, y + float(sy) * 0) - th / 2,
                   std::max(x, x - float(sx) * len), y + th / 2, amber);
            c.rect(x - th / 2, std::min(y, y - float(sy) * len), x + th / 2, std::max(y, y - float(sy) * len), amber);
        }
    // The plasma core: dark well, green glow, white-hot centre.
    c.disk(cx, cy, S * 0.115f, core);
    c.disk(cx, cy, S * 0.10f, hex(0x2FBF5A, 0.55f));
    c.disk(cx, cy, S * 0.075f, hex(0x5CF08A));
    c.disk(cx, cy, S * 0.04f, hex(0xDFFFE8));
}

void drawCompass(Canvas& c, float S) {
    const Col lite = hex(0xF3EAD0), dark = hex(0x0E403C), gold = hex(0xD9B45A);
    float cx = S / 2, cy = S / 2;
    float R = S * 0.30f, r = S * 0.17f, wBase = S * 0.055f;
    // Thin outer ring.
    c.arc(cx, cy, R + S * 0.02f, R + S * 0.045f, 0, 6.2832f, gold);
    // Eight points as bicolour kites; majors long (N/E/S/W), minors short.
    const float ang[8] = {1.5708f, 0.7854f, 0.0f, -0.7854f, -1.5708f,
                          -2.3562f, 3.1416f, 2.3562f};
    for (int i = 0; i < 8; ++i) {
        bool major = (i % 2) == 0;
        float len = major ? R : r;
        float a = ang[i];
        float tx = cx + std::cos(a) * len, ty = cy - std::sin(a) * len;
        // perpendicular base offsets
        float px = std::cos(a + 1.5708f) * wBase, py = -std::sin(a + 1.5708f) * wBase;
        // two halves: the clockwise face light, the other dark, for a faceted look.
        c.poly({{cx, cy}, {tx, ty}, {cx + px, cy + py}}, lite);
        c.poly({{cx, cy}, {tx, ty}, {cx - px, cy - py}}, dark);
    }
    c.disk(cx, cy, S * 0.05f, gold);
    c.disk(cx, cy, S * 0.022f, dark);
}

// Server: a radar dish on a mast sending green signal arcs.
void drawRadar(Canvas& c, float S) {
    const Col steelHi = hex(0xD0D8E0), steel = hex(0x9AA6B3), steelSh = hex(0x5E6977), dark = hex(0x2A313A);
    const Col green = hex(0x5CF08A);
    // Base and mast.
    c.poly({{S * 0.34f, S * 0.80f}, {S * 0.66f, S * 0.80f}, {S * 0.60f, S * 0.72f}, {S * 0.40f, S * 0.72f}}, steelSh);
    c.rect(S * 0.47f, S * 0.46f, S * 0.53f, S * 0.73f, steel);
    c.rect(S * 0.50f, S * 0.46f, S * 0.53f, S * 0.73f, steelSh);
    // The dish: a bowl opening up and to the right (its lower-left half), shaded inside.
    const float dx = S * 0.45f, dy = S * 0.45f, R = S * 0.20f;
    c.arc(dx, dy, 0, R, 3.927f, 6.2831853f, steel);
    c.arc(dx, dy, 0, R, 0.0f, 0.7854f, steel);
    c.arc(dx, dy, 0, R * 0.80f, 3.927f, 6.2831853f, steelHi);
    c.arc(dx, dy, 0, R * 0.80f, 0.0f, 0.7854f, steelHi);
    c.disk(dx, dy, S * 0.03f, dark);
    // Feed arm to the horn, and the signal from it.
    const float hx = S * 0.58f, hy = S * 0.33f;
    c.poly({{dx - S * 0.012f, dy}, {dx + S * 0.012f, dy + S * 0.012f}, {hx + S * 0.01f, hy + S * 0.01f}, {hx - S * 0.01f, hy - S * 0.01f}}, steelSh);
    c.disk(hx, hy, S * 0.03f, green);
    for (int k = 1; k <= 3; ++k)
        c.arc(hx, hy, S * 0.048f * float(k) + S * 0.008f, S * 0.048f * float(k) + S * 0.03f, -0.35f + 6.2831853f, 6.2831853f, green),
        c.arc(hx, hy, S * 0.048f * float(k) + S * 0.008f, S * 0.048f * float(k) + S * 0.03f, 0.0f, 1.25f, green);
}

} // namespace

std::vector<uint8_t> render(Kind kind, int size) {
    const int SS = 4;
    const int W = size * SS;
    const float S = float(W);
    Canvas c(W);

    // Cohesive badge, per-app palette.
    switch (kind) {
        case Kind::Client:
            c.badge(S * 0.06f, S * 0.22f, hex(0x3A4450), hex(0x151A21), hex(0x07090C), S * 0.02f);
            drawWarMachine(c, S);
            break;
        case Kind::Cartographer:
            c.badge(S * 0.06f, S * 0.22f, hex(0x1E706A), hex(0x0C3B38), hex(0x05201E), S * 0.02f);
            drawCompass(c, S);
            break;
        case Kind::Server:
            c.badge(S * 0.06f, S * 0.22f, hex(0x2E3A46), hex(0x10161D), hex(0x06090C), S * 0.02f);
            drawRadar(c, S);
            break;
    }

    // Box-downsample SSxSS with premultiplied averaging (clean anti-aliased edges).
    std::vector<uint8_t> out(size_t(size) * size * 4);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            float ar = 0, ag = 0, ab = 0, aa = 0;
            for (int sy = 0; sy < SS; ++sy)
                for (int sx = 0; sx < SS; ++sx) {
                    const Col& p = c.px[size_t((y * SS + sy)) * W + (x * SS + sx)];
                    ar += p.r * p.a; ag += p.g * p.a; ab += p.b * p.a; aa += p.a;
                }
            uint8_t* o = &out[(size_t(y) * size + x) * 4];
            float inv = aa > 1e-6f ? 1.0f / aa : 0.0f;
            auto b = [](float v) { return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            o[0] = b(ar * inv); o[1] = b(ag * inv); o[2] = b(ab * inv);
            o[3] = b(aa / (SS * SS));
        }
    return out;
}

} // namespace ta::appicon
