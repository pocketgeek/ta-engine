#pragma once

// The side panel's layout (GameView::hudColumn), as arithmetic with no renderer, so
// tools/hudcolumn_test.cpp can check it at any window size (SDL's dummy driver cannot
// resize a window). An engine layout, not retail's 640x480 frame.
//
// The column stands against the window's left edge (SIDE PANEL Left, the default, as
// TotalA.exe's side panel) or its right edge (Right); placeColumn puts it and the
// world view beside it. Everything below is measured from the column's own left edge,
// so it is the same on either side.
//
// The column's WIDTH is not decided here: it is GameView::hudColW(), as wide as its
// widest piece at UI SCALE, and nothing below changes it. Top down the column holds:
//   * the minimap, a box as wide as the column's inside (colW less a pad each side). A
//     map wider than tall gets a box of its own height (no letterbox bars); a taller
//     one a square box, the map centred across it;
//   * the stats, from under the minimap to over the order buttons;
//   * the <SIDE>GEN order page, scaled uniformly so its art is as wide as the column,
//     its bottom on the window's bottom edge.
// When the three do not fit the window's height, the stats give way first (they drop
// rows, GameView::drawStatsPanel), then the minimap shrinks (centred, its aspect kept)
// down to `miniFloor` (its size at MINIMAP SCALE, so a wider column from that option
// never leaves it smaller), then the order page scales down from the column's width
// to `pageFloor` (its scale at UI SCALE x ORDERS SCALE, so its buttons stay legible),
// then the minimap again down to `miniMin`, and last the page, so it never runs under
// the minimap. The page's room is kept whether or not it is on show, so the minimap
// never changes size on a selection; with no page on show (nothing selected) the
// caller lets the stats run on down the column.

#include <algorithm>
#include <cmath>

namespace ta::hud {

// SIDE PANEL (Settings::hudSide): which edge of the window the column stands on.
enum class Side { Left = 0, Right = 1 };

// The window across: the column and the world view beside it, in window x.
struct Frame {
    float colX = 0;    // the column's left edge
    float viewX = 0;   // the world view's left edge (GameView::viewX0)
    float viewW = 0;   // the world view's width (GameView::mapViewW)
    float edgeX = 0;   // the column's border line, its pixel column next to the view
};

inline Frame placeColumn(float winW, float colW, Side side, float minViewW = 64) {
    Frame f;
    f.viewW = std::max(minViewW, winW - colW);
    if (side == Side::Left) {
        f.colX = 0;
        f.viewX = colW;
        f.edgeX = colW - 1;
    } else {
        f.colX = winW - colW;
        f.viewX = 0;
        f.edgeX = f.colX;
    }
    return f;
}

struct ColumnIn {
    float colW = 0;        // the column's width (hudColW)
    float winH = 0;        // the window's height
    float pad = 0;         // the column's padding (hudColPad)
    float mapAspect = 1;   // the playable map's height over its width
    float pageW = 0;       // the order page's crop in its own units; 0 wide or high = none on show
    float pageH = 0;
    float miniFloor = 0;   // the minimap's box (its longer side) before the page shrinks
    float miniMin = 0;     // the box's last-resort floor, once the page is at pageFloor
    float pageFloor = 0;   // the page's scale floor before the minimap passes miniFloor
};

struct ColumnOut {
    float miniW = 0, miniH = 0;   // the minimap (the map fitted, not its box), centred in the box
    float miniX = 0, miniY = 0;   // its offset from the column's top-left corner
    float boxH = 0;               // the minimap's box (its well), as wide as miniBoxW, from y = pad
    float boxW = 0;
    float statsTop = 0, statsBot = 0;   // the stats' band (statsBot <= statsTop: no room)
    float pageScale = 0;          // the order page's scale (0 = no page)
    float pageTop = 0;            // its cropped top edge, from the window's top
    float pageX = 0;              // its left edge, from the column's left
};

inline ColumnOut layoutColumn(const ColumnIn& in) {
    ColumnOut o;
    const float inner = std::max(1.0f, in.colW - 2 * in.pad);
    const float aspect = std::max(0.01f, in.mapAspect);
    // The box at full width: a wide map's own height, a tall map's square.
    const float fullW = inner, fullH = std::max(1.0f, std::floor(inner * std::min(1.0f, aspect)));
    float boxW = fullW, boxH = fullH;
    // The box's height for a longer side of `side` (never over the full box).
    const auto sideH = [&](float side) {
        return std::max(1.0f, std::floor(std::min(side, inner) * std::min(1.0f, aspect)));
    };
    const bool page = in.pageW > 0 && in.pageH > 0;
    const float sFull = page ? in.colW / in.pageW : 0.0f;
    float s = sFull;
    // Room for the box: above the page, less the pad over the box and the one under it.
    const auto room = [&](float scale) {
        return page ? in.winH - in.pageH * scale - 2 * in.pad : in.winH - in.pad;
    };
    // Squeeze the box down to `room`, but not under the height `floorH`.
    const auto squeeze = [&](float floorH) {
        if (boxH > room(s)) boxH = std::min(boxH, std::max(floorH, std::floor(room(s))));
    };
    // Scale the page down to fit under the box, but not under `floorS`.
    const auto shrinkPage = [&](float floorS) {
        if (page && boxH > room(s)) s = std::min(s, std::max(floorS, (in.winH - boxH - 2 * in.pad) / in.pageH));
    };
    squeeze(sideH(in.miniFloor));                         // the minimap to its floor
    shrinkPage(std::min(sFull, in.pageFloor));            // the page to its floor
    squeeze(sideH(std::min(in.miniMin, in.miniFloor)));   // the minimap to its last resort
    shrinkPage(0.01f);                                    // and the page, as far as it takes
    squeeze(1.0f);                                        // (a window too short for both)
    boxW = std::max(1.0f, std::floor(fullW * boxH / fullH));
    const float pageH = page ? in.pageH * s : 0.0f;
    o.boxW = boxW;
    o.boxH = boxH;
    // The map in its box: the longer side fills it (a tall map fills its height).
    float w = boxW, h = boxH;
    if (aspect > 1.0f) w = std::floor(boxH / aspect);
    else h = std::min(boxH, std::floor(boxW * aspect));
    o.miniW = w;
    o.miniH = h;
    o.miniX = std::floor((in.colW - w) / 2);
    o.miniY = in.pad + std::floor((boxH - h) / 2);
    o.pageScale = s;
    o.pageTop = page ? std::round(in.winH - pageH) : in.winH;
    o.pageX = page ? std::round((in.colW - in.pageW * s) / 2) : 0.0f;
    o.statsTop = in.pad + boxH + in.pad;
    o.statsBot = page ? o.pageTop - in.pad : in.winH - in.pad;
    return o;
}

}  // namespace ta::hud
