#pragma once

// The right-hand column's vertical layout (GameView::hudColumn), as arithmetic with no
// renderer, so tools/hudcolumn_test.cpp can check it at any window size (SDL's dummy
// driver cannot resize a window). An engine layout, not retail's 640x480 frame.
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
// down to `miniFloor`, and only then does the order page scale down from the column's
// width so it still never runs under the minimap. The page's room is kept whether or
// not it is on show, so the minimap never changes size on a selection; with no page on
// show (nothing selected) the caller lets the stats run on down the column.

#include <algorithm>
#include <cmath>

namespace ta::hud {

struct ColumnIn {
    float colW = 0;        // the column's width (hudColW)
    float winH = 0;        // the window's height
    float pad = 0;         // the column's padding (hudColPad)
    float mapAspect = 1;   // the playable map's height over its width
    float pageW = 0;       // the order page's crop in its own units; 0 wide or high = none on show
    float pageH = 0;
    float miniFloor = 0;   // the smallest the minimap's box is squeezed to (its longer side)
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
    float boxW = inner, boxH = std::floor(inner * std::min(1.0f, aspect));
    const bool page = in.pageW > 0 && in.pageH > 0;
    float s = page ? in.colW / in.pageW : 0.0f;
    float pageH = page ? in.pageH * s : 0.0f;
    // Room for the box: above the page, less the pad over the box and the one under it.
    const float room = in.winH - pageH - (page ? 2 * in.pad : in.pad);
    if (boxH > room) {
        // The minimap gives way, down to its floor (the floor on the box's longer side).
        const float floorH = std::floor(std::min(in.miniFloor, inner) * std::min(1.0f, aspect));
        const float h = std::max(floorH, std::floor(room));
        boxW = std::floor(boxW * h / std::max(1.0f, boxH));
        boxH = h;
        if (page && boxH > room) {   // and then the page
            s = std::max(0.1f, (in.winH - boxH - 2 * in.pad) / in.pageH);
            pageH = in.pageH * s;
        }
    }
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
