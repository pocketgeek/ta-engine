// The side column's layout (src/client/hudcolumn.h): the minimap as wide as the
// column, the order page scaled to the column's width at the bottom, the stats between,
// and what gives way first when the window is short; and the column on either edge of
// the window (SIDE PANEL) with the world view beside it. Arithmetic only: SDL's dummy
// driver cannot resize a window, so a screenshot run cannot cover the sizes.

#include "client/hudcolumn.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace {

int failures = 0;

void check(const std::string& what, bool ok) {
    std::printf("  %-66s %s\n", what.c_str(), ok ? "ok" : "FAIL");
    if (!ok) ++failures;
}

// ARMGEN.GUI cropped: 128 wide, 352 high less the tab strip's rows.
constexpr float kPageW = 128, kPageH = 312;

ta::hud::ColumnOut lay(float colW, float winH, float aspect, bool page = true, float pad = 6, float floor = 126,
                       float pageFloor = 1, float miniMin = 64) {
    ta::hud::ColumnIn in;
    in.colW = colW;
    in.winH = winH;
    in.pad = pad;
    in.mapAspect = aspect;
    if (page) { in.pageW = kPageW; in.pageH = kPageH; }
    in.miniFloor = floor;
    in.pageFloor = pageFloor;
    in.miniMin = miniMin;
    return ta::hud::layoutColumn(in);
}

bool near(float a, float b) { return std::fabs(a - b) < 0.51f; }

}  // namespace

int main() {
    std::printf("hudcolumn:\n");
    {   // A tall window: everything at full size.
        const auto c = lay(202, 1080, 1.0f);
        check("square map: the minimap is the column's inside wide (190)", c.miniW == 190 && c.miniH == 190);
        check("and centred in the column", c.miniX == 6 && c.miniY == 6);
        check("the page is the column's width", near(kPageW * c.pageScale, 202) && c.pageX == 0);
        check("the page's bottom is the window's", near(c.pageTop + kPageH * c.pageScale, 1080));
        check("the stats run from under the minimap to over the page",
              c.statsTop == 6 + 190 + 6 && c.statsBot == c.pageTop - 6 && c.statsBot > c.statsTop);
    }
    {   // A wide map: the box follows its height; a tall map: a square box, pillarboxed.
        const auto w = lay(202, 1080, 0.5f);
        check("2:1 map: 190 x 95, no letterbox bars", w.miniW == 190 && w.miniH == 95 && w.boxH == 95);
        check("and the stats start under it", w.statsTop == 6 + 95 + 6);
        const auto t = lay(202, 1080, 2.0f);
        check("1:2 map: a square box, the map 95 x 190 centred", t.boxH == 190 && t.miniH == 190 && t.miniW == 95 &&
                                                               t.miniX == std::floor((202 - 95) / 2.0f));
    }
    {   // No page on show (a watcher): the minimap and the stats take the column.
        const auto c = lay(202, 768, 1.0f, false);
        check("no page: no scale, the stats to the bottom pad", c.pageScale == 0 && c.statsBot == 768 - 6);
    }
    {   // 1024x768: the page is ~492 high; the stats give way before the minimap.
        const auto c = lay(202, 768, 1.0f);
        check("768 high: the minimap keeps its full width", c.miniW == 190);
        check("the stats are what shrinks", c.statsBot - c.statsTop < 80 && c.statsBot >= c.statsTop);
    }
    {   // Shorter: the minimap shrinks, never under its floor, and the page never overlaps it.
        const auto c = lay(202, 640, 1.0f);
        check("640 high: the minimap shrinks to fit over the page", c.miniH < 190 && c.miniH >= 126);
        check("the minimap ends over the page", c.miniY + c.miniH + 6 <= c.pageTop + 0.5f);
        check("the page keeps the column's width", near(kPageW * c.pageScale, 202));
        const auto d = lay(202, 480, 1.0f);
        check("480 high: the minimap at its floor (126)", d.miniH == 126 && d.miniW == 126);
        check("the page scales down instead, its bottom on the window's", d.pageScale < 202 / kPageW &&
                                                                         near(d.pageTop + kPageH * d.pageScale, 480));
        check("and it never runs under the minimap", d.miniY + d.miniH + 6 <= d.pageTop + 0.5f);
        check("centred in the column", d.pageX > 0 && near(2 * d.pageX + kPageW * d.pageScale, 202));
    }
    {   // MINIMAP SCALE 200% at 1024x768: the column is 264 wide, the floor 252. The page
        // gives way, not the minimap: never smaller than at 100% (190).
        const auto c = lay(264, 768, 1.0f, true, 6, 252);
        check("MINIMAP SCALE 200%, 768 high: the minimap at its 252 floor", c.miniW == 252 && c.miniW >= 190);
        check("the page scales down under it, at least 1:1", c.pageScale >= 1 && c.miniY + c.miniH + 6 <= c.pageTop + 0.5f);
        check("and on the window's bottom", near(c.pageTop + kPageH * c.pageScale, 768));
        // ORDERS SCALE 200%: column 268, the minimap at its 100% floor, the page at 2x.
        const auto o = lay(268, 768, 1.0f, true, 6, 126, 2);
        check("ORDERS SCALE 200%, 768 high: the minimap at 126, the page at least 2x",
              o.miniW == 126 && o.pageScale >= 2 && o.miniY + o.miniH + 6 <= o.pageTop + 0.5f);
    }
    {   // UI SCALE 2 at 640x480 (stats panel: column 404, pad 12): the page keeps what it
        // can of 2x, the minimap goes under its 252 floor down to 128 instead.
        const auto c = lay(404, 480, 1.0f, true, 12, 252, 2, 128);
        check("UI SCALE 2, 480 high: the minimap at its last resort (128)", c.miniW == 128 && c.miniH == 128);
        check("the page at least 1:1, its bottom on the window's", c.pageScale >= 1 &&
                                                                 near(c.pageTop + kPageH * c.pageScale, 480));
        check("and it never runs under the minimap", c.miniY + c.miniH + 12 <= c.pageTop + 0.5f);
        // Shorter still: the page shrinks past its floor rather than overlap.
        const auto d = lay(404, 300, 1.0f, true, 12, 252, 2, 128);
        check("300 high: the page shrinks, never under the minimap",
              d.miniH == 128 && d.pageScale > 0 && d.miniY + d.miniH + 12 <= d.pageTop + 0.5f);
    }
    // SIDE PANEL: the column against either edge, the world view beside it. The column's
    // own layout is measured from its left edge, so on either side the minimap and the
    // page land inside it.
    for (const ta::hud::Side side : {ta::hud::Side::Left, ta::hud::Side::Right}) {
        const bool left = side == ta::hud::Side::Left;
        const std::string tag = left ? "left: " : "right: ";
        for (const auto& [w, h] : {std::pair{1024.0f, 768.0f}, std::pair{1920.0f, 1080.0f}, std::pair{640.0f, 480.0f}}) {
            const std::string at = tag + std::to_string(int(w)) + "x" + std::to_string(int(h)) + ": ";
            const auto f = ta::hud::placeColumn(w, 202, side);
            check(at + "the column is on its edge", left ? f.colX == 0 : f.colX + 202 == w);
            check(at + "the view and the column tile the window",
                  f.viewW == w - 202 && (left ? f.viewX == 202 : f.viewX == 0 && f.viewX + f.viewW == f.colX));
            check(at + "the border line is the column's pixel next to the view",
                  left ? f.edgeX == f.viewX - 1 : f.edgeX == f.viewX + f.viewW);
            const auto c = lay(202, h, 1.0f);
            const float miniX = f.colX + c.miniX, pageX = f.colX + c.pageX, pageW = kPageW * c.pageScale;
            check(at + "the minimap and the page sit inside the column, clear of the view",
                  miniX >= f.colX && miniX + c.miniW <= f.colX + 202 && pageX >= f.colX - 0.5f &&
                  pageX + pageW <= f.colX + 202.5f && (left ? pageX + pageW <= f.viewX + 0.5f
                                                           : miniX >= f.viewW && pageX >= f.viewW - 0.5f));
        }
        // A window too narrow for the column and a 64 px view: the view keeps its 64.
        const auto n = ta::hud::placeColumn(200, 202, side);
        check(tag + "a window narrower than the column keeps a 64 px view", n.viewW == 64);
    }
    // Right is what it always was: the column at winW - colW, the view from 0.
    {
        const auto f = ta::hud::placeColumn(1024, 202, ta::hud::Side::Right);
        check("right: the column at 822, the view 0..822, the line at 822",
              f.colX == 822 && f.viewX == 0 && f.viewW == 822 && f.edgeX == 822);
        const auto l = ta::hud::placeColumn(1024, 202, ta::hud::Side::Left);
        check("left: the column at 0, the view 202..1024, the line at 201",
              l.colX == 0 && l.viewX == 202 && l.viewW == 822 && l.edgeX == 201);
    }
    std::printf(failures ? "hudcolumn: %d FAILED\n" : "PASS: hudcolumn\n", failures);
    return failures ? 1 : 0;
}
