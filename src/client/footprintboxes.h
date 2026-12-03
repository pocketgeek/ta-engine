#pragma once
// Footprint boxes while a building is being placed.
//
// Retail (TotalA.exe) draws one box in the main view while the placement is armed
// (mode 0xE): the footprint rectangle under the cursor, computed by 0x4197d0 --
// x0 = the footprint-origin cell's corner (16 px cells), x1 = x0 + footprintx * 16,
// the same on z, lifted by half the ground height (G+0x2c92..0x2ca6) -- and drawn by
// the main view 0x469e13..0x469f1e as two rectangles, the second 1 px inside the first
// (0x469eda..0x469edd), in UI colour entry 10 when the placement test 0x47d2e0 passes
// (G+0x2cc6 bit 0x40, set at 0x4198d1) and entry 4 when it fails. The engine keeps its
// model ghost and adds that box round it (green / red).
//
// Ours, not retail (user request 2026-12-02: "when placing a new building all of the
// existing stuff and ghost stuff should have its green box around it to denote where
// other stuff is"): while a placement ghost is up, every building the main view shows
// (own, allied, an enemy's in sight; nanoframes and placed sites included), every
// queued build ghost of the viewed player (Shift placements, any builder's), and every
// blocking scenery feature no builder can clear gets the same double box round its
// footprint, so buildings can be spaced by eye (its inner rectangle a shade darker,
// also ours). Retail draws no box but the placement's own (the only world rectangles
// 0x469xxx draws are it and the drag box).
//
// Screen space only, culled to the view: the callers project the footprint centre
// with the same lift as the body (terrainLift), so the box sits on the tile art
// under the building.
#include <algorithm>
#include <cstdint>
#include <vector>

#include <SDL.h>

namespace ta::client::footbox {

enum class Kind : uint8_t {
    PlaceOk,       // the placement's own box, the site is placeable (retail entry 10)
    PlaceBlocked,  // the placement's own box, the site is refused (retail entry 4)
    Structure,     // a building in the world (any player the main view shows)
    Queued,        // a queued build ghost of the viewed player
    Feature,       // blocking scenery no builder can clear
};

inline SDL_Color color(Kind k) {
    switch (k) {
    case Kind::PlaceOk:      return {70, 240, 90, 255};    // the selection-UI green
    case Kind::PlaceBlocked: return {240, 50, 40, 255};
    case Kind::Structure:    return {70, 240, 90, 200};    // the same green, a touch fainter
    case Kind::Queued:       return {150, 255, 210, 220};  // a paler mint: not built yet
    case Kind::Feature:      return {200, 220, 120, 170};  // olive: scenery, not a building
    }
    return {255, 255, 255, 255};
}

// A footprint's box on screen, from its centre (sx, sy already projected and lifted)
// and its footprint in cells.
struct Box { float x0, y0, x1, y1; };

inline Box boxAt(float sx, float sy, int footX, int footZ, float zoom) {
    const float hx = float(std::max(1, footX)) * 8.0f * zoom;
    const float hz = float(std::max(1, footZ)) * 8.0f * zoom;
    return {sx - hx, sy - hz, sx + hx, sy + hz};
}

// Any part of the box inside a w x h view.
inline bool onScreen(const Box& b, float w, float h) {
    return b.x1 >= 0.0f && b.x0 <= w && b.y1 >= 0.0f && b.y0 <= h;
}

// The line width of each of the two rectangles: retail's 1 px at 1:1, scaled up
// with the zoom.
inline float lineWidth(float zoom) { return std::max(1.0f, zoom); }

namespace detail {
inline void quad(std::vector<SDL_Vertex>& b, float x0, float y0, float x1, float y1, SDL_Color c) {
    const SDL_Vertex tl{{x0, y0}, c, {0, 0}}, tr{{x1, y0}, c, {1, 0}},
                     br{{x1, y1}, c, {1, 1}}, bl{{x0, y1}, c, {0, 1}};
    b.push_back(tl); b.push_back(tr); b.push_back(br);
    b.push_back(tl); b.push_back(br); b.push_back(bl);
}
// One rectangle outline of width t, inside (x0, y0)..(x1, y1): four bars, no overlap.
inline void frame(std::vector<SDL_Vertex>& b, float x0, float y0, float x1, float y1, float t, SDL_Color c) {
    if (x1 - x0 <= 2 * t || y1 - y0 <= 2 * t) { quad(b, x0, y0, x1, y1, c); return; }
    quad(b, x0, y0, x1, y0 + t, c);
    quad(b, x0, y1 - t, x1, y1, c);
    quad(b, x0, y0 + t, x0 + t, y1 - t, c);
    quad(b, x1 - t, y0 + t, x1, y1 - t, c);
}
}  // namespace detail

// Retail's double rectangle: the outer one at 0x469ec5, the second 1 px inside at
// 0x469f1e (0x469eda..0x469edd), both in the one colour byte loaded at 0x469e94 (ebx,
// pushed at 0x469eb6 and again at 0x469f02) -- a solid 2 px outline. Only retail's
// drag-select box takes another colour (entry 0) for its inner rectangle (0x469f0b).
// The placement's own box (PlaceOk / PlaceBlocked) is drawn so. Ours, not retail: the
// boxes round other buildings, queued ghosts and features draw the inner rectangle a
// shade darker, so the boxes of buildings standing side by side stay apart.
// 48 vertices per box.
inline constexpr size_t kVertsPerBox = 48;
inline bool darkerInner(Kind k) { return k != Kind::PlaceOk && k != Kind::PlaceBlocked; }
inline void push(std::vector<SDL_Vertex>& batch, const Box& b, float t, Kind k) {
    const SDL_Color c = color(k);
    detail::frame(batch, b.x0, b.y0, b.x1, b.y1, t, c);
    SDL_Color in = c;
    if (darkerInner(k)) { in.r = Uint8(c.r * 3 / 4); in.g = Uint8(c.g * 3 / 4); in.b = Uint8(c.b * 3 / 4); }
    detail::frame(batch, b.x0 + t, b.y0 + t, b.x1 - t, b.y1 - t, t, in);
}

}  // namespace ta::client::footbox
