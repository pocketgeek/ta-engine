// Total Annihilation's in-game interface, laid out as the TAK engine lays out its
// HUD rather than in retail's 640x480 frame (docs/retail-gui.md section 3 has that
// frame): the world view runs beside a column against the window's left edge (as
// retail's side panel) or its right (SIDE PANEL), the whole height of the window.
// The column holds, top down, the minimap as wide as
// the column, the STATS PANEL under it, and the <SIDE>GEN order buttons (retail's art
// and rules, client/orderpage.h) scaled to the column's width at its bottom
// (client/hudcolumn.h). The selected builder's menu
// is a row of pictures along the bottom of the view (GameView::drawPanel,
// client/buildrow.h) and the metal / energy bar (PANELTOP with sidedata's readouts)
// floats over the top of the view. Each piece has its own scale in Options, and the
// build row and the resource bar their own left / center / right placement.

#include "client/buildrow.h"
#include "client/gameview.h"
#include "client/artscale.h"
#include "client/guiart.h"
#include "client/orderpage.h"
#include "client/reclaimpick.h"
#include "client/taguiview.h"
#include "gaf/gaf.h"
#include "gui/tagui.h"
#include "sim/sides.h"
#include "tdf/tdf.h"

#include <cstring>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace {
std::string upperStr(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

    ta::TaGuiView* GameView::taPage(const std::string& name) {
        auto it = taPages_.find(name);
        if (it != taPages_.end()) return it->second.get();
        std::unique_ptr<ta::TaGuiView> view;
        try {
            if (ta::tagui::exists(vfs_, name))
                view = std::make_unique<ta::TaGuiView>(ren_, vfs_, ta::tagui::load(vfs_, name), false);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "ta hud: %s: %s\n", name.c_str(), e.what());
        }
        auto* p = view.get();
        taPages_[name] = std::move(view);
        return p;
    }

    // The orders page for the current selection: TotalA.exe's 0x41b2e0 counts the
    // shown player's selected units, and any selection shows <SIDE>GEN
    // (0x41b853..0x41b883 -> 0x41b0f0). The build pages are not used: the build row
    // (drawPanel) shows the builder's menu. Nothing selected shows nothing.
    std::string GameView::taSidebarPage() {
        // "Is there one?" -- asked twice a frame; the list itself is applyTaOrderPage's.
        const int owner = hudPlayer();
        const bool any = std::any_of(selection_.begin(), selection_.end(), [&](int id) {
            const UnitR* u = frameUnitP(id);
            return u && u->type && u->alive() && u->player == owner;
        });
        if (!any) return {};
        const int side = std::max(0, ta::sides::find(side_));
        return ta::sides::at(side).prefix + "GEN";
    }

    std::vector<const UnitR*> GameView::taOrderUnits() const {
        std::vector<const UnitR*> out;
        const int owner = hudPlayer();
        for (int id : selection_)
            if (const UnitR* u = frameUnitP(id); u && u->type && u->alive() && u->player == owner) out.push_back(u);
        return out;
    }

    // The <SIDE>GEN page for the selection (client/orderpage.h: TotalA.exe 0x41b2e0
    // folds the selection, 0x41a120 greys, hides and stages the gadgets). The
    // ORDERS / BUILD tabs are hidden: the build row is always on show.
    void GameView::applyTaOrderPage(ta::TaGuiView& page, const std::string& prefix) {
        const auto units = taOrderUnits();
        std::vector<ta::client::OrderPageUnit> sel;
        sel.reserve(units.size());
        for (const UnitR* u : units)
            sel.push_back({u->type->orderFlags, u->moveState, u->fireState, u->active, u->cloakOn});
        const auto summary = ta::client::orderSummary(sel);   // once: the page and the AUTO REPAIR slot
        if (taStatePendingSel_ != selection_) { taStatePending_.clear(); taStatePendingSel_ = selection_; }
        const uint32_t now = SDL_GetTicks();
        for (const auto& b : ta::client::orderPage(summary, false)) {
            const std::string name = prefix + std::string(b.name);
            page.setVisible(name, b.shown);
            page.setGrayed(name, b.grayed);
            page.setStage(name, std::max(0, b.stage));
            // A pressed state button holds the state it asked for until the units show it.
            if (auto it = taStatePending_.find(std::string(b.name)); it != taStatePending_.end()) {
                if (it->second.first == b.stage || int32_t(now - it->second.second) >= 0) taStatePending_.erase(it);
                else page.setStage(name, it->second.first);
            }
        }
        // The latched order buttons (GUI attribs 0x40) are down while their command
        // mode is armed (docs/retail-gui.md: "stays down while that command mode is
        // active"), and only then; armed fight-move presses MOVE (0x4b0e40).
        for (const auto& [btn, mode] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"MOVE", "mf"}, {"ATTACK", "a"}, {"PATROL", "p"}, {"DEFEND", "g"}, {"REPAIR", "r"},
                 {"RECLAIM", "c"}, {"LOAD", "l"}, {"UNLOAD", "u"}, {"BLAST", "d"}, {"CAPTURE", "k"}})
            page.setPressed(prefix + btn, pendingCmd_ != 0 && std::strchr(mode, pendingCmd_) != nullptr);
        page.setVisible(prefix + "ORDERS", false);
        page.setVisible(prefix + "BUILD", false);
        // Engine features for aircraft: REPAIR sends them to a repair pad (Cmd::AirRepair),
        // and the first free state button under MOVEORD -- ONOFF, else CLOAK -- becomes
        // AUTO REPAIR (Cmd::AutoRepair): off, on, or mixed as ONOFF's lights show.
        int flyers = 0, autoOn = 0;
        for (const UnitR* u : units)
            if (u->type->canFly && !u->type->isStructure()) { ++flyers; autoOn += u->autoRepair ? 1 : 0; }
        const std::string oldSlot = taAutoRepairSlot_;
        taAutoRepairSlot_.clear();
        if (flyers) {
            page.setGrayed(prefix + "REPAIR", false);
            taAutoRepairSlot_ = summary.onOff == 3 ? "ONOFF" : summary.cloak == 3 ? "CLOAK" : "";
        }
        for (const char* slot : {"ONOFF", "CLOAK"}) {
            const std::string name = prefix + slot;
            if (taAutoRepairSlot_ == slot) {
                page.setGrayed(name, false);
                const int shown = autoOn == 0 ? 0 : autoOn == flyers ? 1 : 2;
                page.setStage(name, shown);
                if (auto it = taStatePending_.find("AUTOREPAIR"); it != taStatePending_.end()) {
                    if (it->second.first == shown || int32_t(now - it->second.second) >= 0) taStatePending_.erase(it);
                    else page.setStage(name, it->second.first);
                }
                page.setLabelOverride(name, "AUTO REPAIR", 84, true);
            } else if (oldSlot == slot || taAutoRepairSlot_.empty()) {
                page.setLabelOverride(name, "", 0);
            }
        }
    }

    // sidedata.tdf's interface rectangles for the shown side, in 640x480 space,
    // read the way TotalA.exe's 0x431950 reads them (x1, y1, x2, y2), and the side's
    // console font.
    void GameView::loadTaFrame() {
        const int side = std::max(0, ta::sides::find(side_));
        const auto& s = ta::sides::at(side);
        if (taTopBar_ && taFrameSide_ == side) return;
        taFrameSide_ = side;
        ta::tagui::Screen sc;
        sc.name = upperStr(s.intGaf);
        sc.gadgets.push_back(ta::tagui::Gadget{});
        taTopBar_ = std::make_unique<ta::TaGuiView>(ren_, vfs_, sc, false);   // palette.pal
        taBarRects_.clear();
        try {
            auto b = vread("gamedata/sidedata.tdf");
            auto root = ta::tdf::parseText(std::string(b.begin(), b.end()), "sidedata.tdf");
            if (const auto* n = root.child("SIDE" + std::to_string(side))) {
                for (const char* key : {"LOGO", "METALBAR", "ENERGYBAR", "METALNUM", "ENERGYNUM", "METALMAX",
                                        "ENERGYMAX", "METAL0", "ENERGY0", "METALPRODUCED", "METALCONSUMED",
                                        "ENERGYPRODUCED", "ENERGYCONSUMED"})
                    if (const auto* r = n->child(key))
                        taBarRects_[key] = SDL_Rect{r->intOr("x1", 0), r->intOr("y1", 0),
                                                    r->intOr("x2", 0), r->intOr("y2", 0)};
            }
        } catch (...) {}
        taConsole_ = std::make_unique<ta::TaFont>();
        try { taConsole_->loadFnt(ren_, vread("fonts/" + (s.font.empty() ? std::string("console") : s.font) + ".fnt"),
                                  SDL_Color{255, 255, 255, 255}); } catch (...) {}
        // The order page's size, for the column's layout whether or not it is on show.
        taGenCrop_ = {0, 0, 0};
        if (ta::TaGuiView* gen = taPage(s.prefix + "GEN")) taGenCrop_ = taOrdersCrop(*gen);
    }

    // The player's colour emblem: frame <colour> of textures\logos.gaf's 32xlogos
    // (game +0x148db), drawn into a sidedata LOGO rectangle by 0x467c00.
    SDL_Texture* GameView::taLogo(int colorSlot) {
        auto it = taLogos_.find(colorSlot);
        if (it != taLogos_.end()) return it->second;
        SDL_Texture* tex = nullptr;
        try {
            const std::string pal = "palettes/palette.pal", gp = "textures/logos.gaf";
            for (auto& sq : ta::gaf::load(vfs_.read(gp), ta::gaf::Palette::fromBytes(vfs_.read(pal), pal), -1, gp)) {
                if (sq.name != "32xlogos" || sq.frames.empty()) continue;
                const auto& f = sq.frames[size_t(std::clamp(colorSlot, 0, int(sq.frames.size()) - 1))];
                if (f.width && f.height) tex = ta::art::makeTexture(ren_, f.rgba, f.width, f.height);
                break;
            }
        } catch (...) {}
        taLogos_[colorSlot] = tex;
        return tex;
    }

    // The stockpile button on a type's first build page: guis\\<UNIT>1.GUI's
    // MAKENUKE / MAKEANTI gadget (0x4199b0, gadget flag 8), "" when it has none.
    // Stockpilers (the silos, the anti-nukes) are not builders, so the registry has
    // no build pages for them; the button is the whole of their menu.
    const std::string& GameView::stockButtonOf(const std::string& typeId) const {
        auto it = stockButtons_.find(typeId);
        if (it != stockButtons_.end()) return it->second;
        std::string found;
        try {
            const std::string gui = typeId + "1";
            if (ta::tagui::exists(vfs_, gui))
                for (const auto& g : ta::tagui::load(vfs_, gui).gadgets) {
                    const std::string n = upperStr(g.name);
                    if (g.type == ta::tagui::Type::Button && n.size() >= 8 &&
                        (n.compare(n.size() - 8, 8, "MAKENUKE") == 0 || n.compare(n.size() - 8, 8, "MAKEANTI") == 0)) {
                        found = n.substr(n.size() - 8);
                        break;
                    }
                }
        } catch (...) {}
        return stockButtons_[typeId] = found;
    }

    // The side column's backing, behind the minimap and everything under it, with a
    // border line on its edge next to the view.
    void GameView::renderTaFrame(int winW, int winH) {
        loadTaFrame();
        const ta::hud::Frame f = hudFrame(winW);
        const float x = f.colX;
        const SDL_FRect col{x, 0, float(hudColW()), float(winH)};
        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(ren_, kHudColumnBack.r, kHudColumnBack.g, kHudColumnBack.b, 255);
        SDL_RenderFillRectF(ren_, &col);
        SDL_SetRenderDrawColor(ren_, kHudColumnEdge.r, kHudColumnEdge.g, kHudColumnEdge.b, 255);
        SDL_RenderDrawLineF(ren_, f.edgeX, 0, f.edgeX, float(winH));
        {   // the minimap's well
            const ta::hud::ColumnOut c = hudColumn(winH);
            const SDL_FRect well{x + std::floor((float(hudColW()) - c.boxW) / 2) - 1, hudColPad() - 1, c.boxW + 2, c.boxH + 2};
            SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
            SDL_RenderFillRectF(ren_, &well);
            SDL_SetRenderDrawColor(ren_, kHudColumnEdge.r, kHudColumnEdge.g, kHudColumnEdge.b, 255);
            SDL_RenderDrawRectF(ren_, &well);
        }
    }

    // Everything of the HUD but the minimap, in window coordinates: down the column
    // the STATS PANEL and the order buttons (hudColumn); then the metal / energy bar,
    // the build row and the selection over the view.
    void GameView::renderTaHud(int winW, int winH) {
        loadTaFrame();
        taHudPage_.clear();
        taOrdersRect_ = {};
        statsBottom_ = 0;
        const float pad = hudColPad();
        const float colX = hudColX(winW);
        const ta::hud::ColumnOut col = hudColumn(winH);
        // The STATS PANEL drops rows rather than run under the order buttons; with none
        // on show (nothing selected) it has the column down to the bottom. The minimap
        // keeps its size either way (hudColumn reserves the page).
        const float statsBot = hudShown() && !taSidebarPage().empty() ? col.statsBot : float(winH) - pad;
        if (statsBot > col.statsTop) drawStatsPanel(colX + pad, colX + float(hudColW()) - pad, col.statsTop + pad / 2, statsBot);
        if (hudShown()) {
            renderTaOrders(winW, col);
            renderTaResourceBar(winW, winH);
            drawPanel(winW, winH);
            renderTaSelection(winW, winH);
        }
    }

    // The orders page's size in its own units, less the tab strip: its width, its
    // height and the rows cut off its top (4 above the highest button not a tab).
    GameView::TaOrdersCrop GameView::taOrdersCrop(ta::TaGuiView& page) const {
        const std::string prefix = ta::sides::at(std::max(0, ta::sides::find(side_))).prefix;
        const auto& gads = page.screen().gadgets;
        TaOrdersCrop c;
        c.w = gads.empty() ? 128.0f : float(std::max(1, gads.front().w));
        c.h = gads.empty() ? 352.0f : float(std::max(1, gads.front().h));
        c.top = c.h;
        for (const auto& g : gads) {
            if (g.index == 0 || g.type != ta::tagui::Type::Button) continue;
            const std::string n = upperStr(g.name);
            if (n == prefix + "ORDERS" || n == prefix + "BUILD") continue;
            c.top = std::min(c.top, float(g.y) - 4.0f);
        }
        c.top = std::clamp(c.top, 0.0f, c.h - 1);
        return c;
    }

    // The <SIDE>GEN order buttons, the page's tab strip (ORDERS / BUILD, rows 0..30)
    // cut off, scaled uniformly to the column's width at its bottom (hudColumn; ours:
    // retail draws the page 1:1 in its 640x480 frame). Art, text and hit boxes all go
    // through taHudLayout_, so clicks land on what is drawn.
    void GameView::renderTaOrders(int winW, const ta::hud::ColumnOut& col) {
        if (col.pageScale <= 0) return;
        const std::string pageName = taSidebarPage();
        if (pageName.empty()) return;
        ta::TaGuiView* page = taPage(pageName);
        if (!page) return;
        taHudPage_ = pageName;
        const std::string prefix = ta::sides::at(std::max(0, ta::sides::find(side_))).prefix;
        applyTaOrderPage(*page, prefix);
        const TaOrdersCrop crop = taOrdersCrop(*page);
        const float pageW = crop.w, pageH = crop.h, cropTop = crop.top;
        const float s = col.pageScale;
        const float x0 = hudColX(winW) + col.pageX;
        ta::GuiLayout L;
        L.scale = s;
        L.ox = x0 - float(page->originX()) * s;
        L.oy = col.pageTop - (float(page->originY()) + cropTop) * s;
        taHudLayout_ = L;
        taOrdersRect_ = {x0, col.pageTop, pageW * s, (pageH - cropTop) * s};
        const SDL_Rect clip{int(taOrdersRect_.x), int(taOrdersRect_.y), int(std::ceil(taOrdersRect_.w)),
                            int(std::ceil(taOrdersRect_.h))};
        SDL_RenderSetClipRect(ren_, &clip);
        page->draw(L);
        SDL_RenderSetClipRect(ren_, nullptr);
    }

    // The selected unit's readout at `top` in the column (retail's footer, 0x46a860..
    // 0x46b789, as a block): its owner's emblem and its name (palette colour 0x53),
    // its health (hp / maxdamage, the rest of the bar in the empty colour), its kills
    // ("%d kill(s)", " - Veteran" past 4); for one of the shown player's own units
    // its metal make / use "+%.1f" / "-%.1f" and energy "+%.0f" / "-%.0f"
    // (0x46b16d..0x46b2b3); then the unit under the pointer, its name and health
    // (0x46b492..0x46b55f). At UI SCALE x STATS SCALE.
    // The selection, in the gap between the top bar's metal and energy halves,
    // hanging from it (taGapRect_; ours). One unit: its picture, emblem and name, health, kill count, and for one
    // of the viewed player's its metal / energy made and used. Several: one portrait
    // per type with how many (drawSelPortraits; a click keeps that type, Shift+click
    // drops it). The unit under the pointer gets the same card beside it (drawHoverCard).
    void GameView::renderTaSelection(int winW, int winH) {
        (void)winW; (void)winH;
        taSelPanelRect_ = {};
        const SDL_FRect slot = taGapRect_;
        if (!taConsole_ || !taTopBar_ || slot.w <= 0 || selection_.empty()) return;
        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
        const auto panel = [&](const SDL_FRect& box) {
            taSelPanelRect_ = box;
            SDL_SetRenderDrawColor(ren_, 14, 12, 10, 215);
            SDL_RenderFillRectF(ren_, &box);
            SDL_SetRenderDrawColor(ren_, 96, 84, 60, 255);
            SDL_RenderDrawRectF(ren_, &box);
        };
        if (selection_.size() > 1) {
            namespace sp = ta::selportraits;
            const auto groups = selTypeGroups();
            if (groups.size() > 1 || (groups.size() == 1 && groups.front().ids.size() > 1)) {
                // In the gap, hanging from the top bar: the portraits shrink (or go to two
                // rows) to its width.
                const TaGroupCard G = taGroupCard(slot.w);
                const float tpx0 = G.tpx, P = G.P, gap = G.gap, room = G.room;
                const sp::Layout L = sp::layout(std::max(2, int(groups.size())), P, P, gap, room, kSelPortraitMinScale);
                const float stripW = L.width + P;
                const SDL_FRect primary{std::round(slot.x + slot.w / 2 - stripW / 2 + L.width), slot.y + 6 + tpx0 * 7 + 12, P, P};
                // Over the strip, as tak-engine's info bar: the squad label when the
                // selection is exactly one group or formation ("GROUP 3", "FORMATION 3"),
                // and the selection's total health.
                const std::string squad = selSquadLabel();
                const auto tot = selTotals();
                const float tpx = tpx0, headH = G.headH;
                const float left = primary.x - L.width;
                panel({slot.x, slot.y, slot.w, G.h});
                float hx = left;
                if (!squad.empty()) {
                    blockText(squad, hx, primary.y - headH, tpx, {120, 240, 130, 255});
                    hx += blockWidth(squad, tpx) + 10 * tpx;
                }
                if (tot.maxHp > 0) {
                    const float bw = std::max(20.0f, left + stripW - hx), frac = std::clamp(tot.hpFrac(), 0.0f, 1.0f);
                    const float by = primary.y - headH + 7 * tpx / 2 - 2;
                    const SDL_FRect full{hx, by, std::floor(bw * frac), 4}, rest{hx + std::floor(bw * frac), by, bw - std::floor(bw * frac), 4};
                    SDL_SetRenderDrawColor(ren_, 0, 220, 0, 255);
                    SDL_RenderFillRectF(ren_, &full);
                    SDL_SetRenderDrawColor(ren_, 200, 0, 0, 255);
                    SDL_RenderFillRectF(ren_, &rest);
                }
                if (groups.size() == 1) {   // one type: its portrait and how many
                    selPortraitRects_.clear();
                    SDL_Texture* ic = iconFor(groups.front().type);
                    if (ic) SDL_RenderCopyF(ren_, ic, nullptr, &primary);
                    const std::string num = std::to_string(groups.front().ids.size());
                    const float bpx = 2.2f * uiScale_, nw = blockWidth(num, bpx);
                    const SDL_FRect nb{primary.x + P - nw - 6, primary.y + P - 7 * bpx - 6, nw + 4, 7 * bpx + 4};
                    SDL_SetRenderDrawColor(ren_, 0, 0, 0, 205);
                    SDL_RenderFillRectF(ren_, &nb);
                    blockText(num, nb.x + 2, nb.y + 2, bpx, {255, 235, 140, 255});
                } else drawSelPortraits(primary, room, gap, 2.2f * uiScale_, &groups);
                return;
            }
        }
        const UnitR* u = frameUnitP(selection_.front());
        if (!u || !u->alive() || !u->type) return;
        const float k = slot.w / 294.0f;   // taGapWidth's units: the panel fills the gap
        // The kills, the squad and the economy as retail's footer: economy for the shown
        // player's own, kills for what can kill (drawUnitCard).
        const auto detail = u->player == hudPlayer() ? ta::client::hovercard::Detail::Full
                                                     : ta::client::hovercard::Detail::Allied;
        const SDL_FPoint sz = unitCardSize(*u, detail, k);
        const SDL_FRect box{slot.x, slot.y, std::max(sz.x, slot.w), sz.y};   // hanging from the top bar's gap
        drawUnitCard(*u, detail, box, k);
        taSelPanelRect_ = box;
    }

    // The single-selection card's measures (drawUnitCard), in its own units before the
    // scale k: a 64 px portrait, then a 210 px column of the emblem and name, the health
    // bar, the kills and the metal / energy rows; 6 units of margin all round.
    GameView::UnitCardMetrics GameView::unitCardMetrics(const UnitR& u, ta::client::hovercard::Detail detail) const {
        namespace hc = ta::client::hovercard;
        bool armed = false;   // a kill count only for what can kill
        if (u.type) for (const auto& wp : u.type->weapons) armed = armed || wp.damage > 0;
        return unitCardMetrics(hc::showsEconomy(detail), armed && hc::showsKills(detail));
    }

    GameView::UnitCardMetrics GameView::unitCardMetrics(bool economy, bool kills) const {
        UnitCardMetrics m;
        m.fh = float(std::max(8, taConsole_ ? taConsole_->height() : 8));
        m.logo = std::max(m.fh, 16.0f);
        m.kills = kills;
        m.economy = economy;
        m.textH = m.logo + 3 + 6 + (m.fh + 2) * ((m.economy ? 2 : 0) + (m.kills ? 1 : 0));
        m.innerH = std::max(m.pic, m.textH);
        return m;
    }

    SDL_FPoint GameView::unitCardSize(const UnitR& u, ta::client::hovercard::Detail detail, float k) const {
        const UnitCardMetrics m = unitCardMetrics(u, detail);
        return {(m.pic + 8 + m.textW + 12) * k, (m.innerH + 12) * k};
    }

    // One unit's card in `box` (window coordinates) at scale k: the panel, its portrait,
    // its owner's emblem and its name (palette colour 0x53), its health (hp / maxdamage,
    // the rest of the bar in the empty colour), and as `detail` allows its kills ("%d
    // kill(s)", " - Veteran" past 4), its group, and its metal make / use "+%.1f" / "-%.1f"
    // and energy "+%.0f" / "-%.0f" (0x46b16d..0x46b2b3). The single selection's card
    // (renderTaSelection) and the HOVER CARD (drawHoverCard) alike.
    void GameView::drawUnitCard(const UnitR& u, ta::client::hovercard::Detail detail, const SDL_FRect& box, float k) {
        if (!taConsole_ || !taTopBar_ || !u.type) return;
        const UnitCardMetrics m = unitCardMetrics(u, detail);
        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren_, 14, 12, 10, 215);
        SDL_RenderFillRectF(ren_, &box);
        SDL_SetRenderDrawColor(ren_, 96, 84, 60, 255);
        SDL_RenderDrawRectF(ren_, &box);
        const float fh = m.fh, pic = m.pic, logo = m.logo, innerH = m.innerH, textH = m.textH;
        ta::GuiLayout F;
        F.scale = k;
        F.ox = box.x + 6 * k;
        F.oy = box.y + 6 * k;
        if (SDL_Texture* ic = iconFor(u.type->id)) {
            const SDL_FRect d = F.rect(0, (innerH - pic) / 2, pic, pic);
            SDL_RenderCopyF(ren_, ic, nullptr, &d);
        }
        const float x0 = pic + 8, w = m.textW;
        const SDL_Color nameC = taTopBar_->paletteColor(0x53);
        const SDL_Color white{255, 255, 255, 255}, made{0, 255, 0, 255}, spent{255, 64, 64, 255}, dim{170, 175, 185, 255};
        float y = (innerH - textH) / 2;
        if (SDL_Texture* t = taLogo(playerColorSlot(u.player))) {
            const SDL_FRect d = F.rect(x0, y, logo, logo);
            SDL_RenderCopyF(ren_, t, nullptr, &d);
        }
        taConsole_->draw(ren_, F, x0 + logo + 4, y + (logo - fh) / 2, u.displayName(), nameC);
        if (m.economy && u.squad != 0) {   // its group or formation, right of the name
            const std::string sq = ta::selportraits::squadLabel(int(u.squad));
            taConsole_->draw(ren_, F, x0 + w - float(taConsole_->width(sq)), y + (logo - fh) / 2, sq,
                             SDL_Color{120, 240, 130, 255});
        }
        y += logo + 3;
        if (u.type->maxHp > 0) {
            const float frac = std::clamp(u.hp / float(u.type->maxHp), 0.0f, 1.0f);
            const float filled = std::floor(w * frac);
            const SDL_FRect full = F.rect(x0, y, filled, 3), rest = F.rect(x0 + filled, y, w - filled, 3);
            SDL_SetRenderDrawColor(ren_, 0, 220, 0, 255);
            SDL_RenderFillRectF(ren_, &full);
            SDL_SetRenderDrawColor(ren_, 200, 0, 0, 255);
            SDL_RenderFillRectF(ren_, &rest);
        }
        y += 6;
        if (m.kills) {
            std::string kl = std::to_string(u.kills) + (u.kills == 1 ? " kill" : " kills");
            if (u.kills > 4) kl += " - Veteran";
            taConsole_->draw(ren_, F, x0, y, kl, white);
            y += fh + 2;
        }
        if (m.economy) {
            char b[32];
            auto row = [&](const char* label, const char* mfmt, float mk, const char* ufmt, float us) {
                taConsole_->draw(ren_, F, x0, y, label, dim);
                std::snprintf(b, sizeof b, mfmt, double(std::max(0.0f, mk)));
                taConsole_->draw(ren_, F, x0 + w * 0.45f, y, b, made);
                std::snprintf(b, sizeof b, ufmt, double(std::max(0.0f, us)));
                taConsole_->draw(ren_, F, x0 + w * 0.73f, y, b, spent);
                y += fh + 2;
            };
            row("Metal", "+%.1f", u.make[1], "-%.1f", u.use[1]);
            row("Energy", "+%.0f", u.make[0], "-%.0f", u.use[0]);
        }
    }

    // HOVER CARD: the unit the pointer rests on, when it may show (hovercard.h). Not
    // while a menu or dialog is up, chat input is open, the full-screen radar is up, a
    // box is being dragged (select or area order), the minimap or the replay marker is
    // in the hand, or a build is being placed -- each of those wants the area under the
    // pointer clear. An ARMED order keeps it: the card then tells what the click would
    // act on (attack, repair, capture ...). On the main view and the minimap's dots alike;
    // not through the HUD drawn over the view (build row, resource bar, selection
    // panel, idle builders).
    bool GameView::hoverCardGate(ta::client::PointerArea& area) {
        using ta::client::PointerArea;
        area = PointerArea::Unknown;
        if (!hoverCardOn_ || posterFrame_ || inLobbyPhase()) return false;
        if (exitMenu_ || giveUnitsMenu_ || options_ || hotkeysScreen_ || benchmarkMode_) return false;
        if (unitInfo_) return false;   // an F1 dialog up: it is the player's focus
        if (!pointerInWindow_ || chatTyping_ || fsRadar_) return false;   // the pointer off the window: its last place is stale
        if (placing_ || dragging_ || rightDrag_ || draggingMinimap_ || replayDragging_) return false;
        area = pointerArea();
        if (area != PointerArea::World && area != PointerArea::Minimap) return false;
        const float sx = screenMouseX_, sy = screenMouseY_;
        if (area == PointerArea::World) {
            if (overBuildMenu(sx, sy) || overRect(taSelPanelRect_, sx, sy) || overRect(stockIconRect_, sx, sy) ||
                (overRect(taResourceRect_, sx, sy) && !overRect(taGapRect_, sx, sy)))
                return false;
            for (const auto& i : idleRects_) if (overRect(i.r, mouseX_, mouseY_)) return false;   // view coordinates
            for (const auto& pr : selPortraitRects_) if (overRect(pr.first, sx, sy)) return false;
        }
        return true;
    }

    const UnitR* GameView::hoverCardUnit(ta::client::hovercard::Detail& detail) {
        namespace hc = ta::client::hovercard;
        using ta::client::PointerArea;
        detail = hc::Detail::None;
        PointerArea area = PointerArea::Unknown;
        if (!hoverCardGate(area)) return nullptr;
        const float sx = screenMouseX_, sy = screenMouseY_;
        const UnitR* u = area == PointerArea::Minimap ? hoveredUnitAt(area, sx, sy) : hoveredUnit(area);
        if (!u || !u->alive() || !u->type) return nullptr;
        hc::Facts f;
        f.watcher = watchOnly();
        f.own = u->player == hudPlayer();
        f.allied = worldTables().allied(u->player, localPlayer_);
        f.inSight = unitShownR(*u);   // a radar-only blip on the minimap is not
        detail = hc::detailFor(f);
        return detail == hc::Detail::None ? nullptr : u;
    }

    SDL_FRect GameView::unitPickBox(const UnitR& u) {
        float cx = 0, cy = 0, hw = 0, hh = 0;
        if (dotsFrame_) {
            const SDL_FPoint c = dotCentre(u);
            cx = c.x; cy = c.y;
            hw = hh = std::max(dotSide(u) * 0.5f + 1.0f, 9.0f);
        } else {
            const float zms = mapView_.zoom();
            const SDL_FPoint p = unitScreen(u);
            const SDL_FRect& hb = unitHitBox(u.type);
            cx = p.x + (hb.x + hb.w * 0.5f) * zms;
            cy = p.y + 12.0f * zms + (hb.y + hb.h * 0.5f) * zms;
            hw = std::max(hb.w * zms * 0.5f, 9.0f);
            hh = std::max(hb.h * zms * 0.5f, 9.0f);
        }
        return {cx - hw, cy - hh, 2 * hw, 2 * hh};
    }

    // The card at the single selection's size (the gap's scale), beside the unit and the
    // cursor and inside the main view (hovercard::place), once the dwell is up.
    void GameView::drawHoverCard(int winW, int winH) {
        namespace hc = ta::client::hovercard;
        hoverCardShownId_ = -1;
        hoverCardShownDetail_ = hc::Detail::None;
        hoverCardShownFeature_ = hc::kNone;
        hoverCardRect_ = {};
        const uint64_t now = SDL_GetPerformanceCounter();
        const float dt = hoverCardDt_ >= 0 ? hoverCardDt_
                       : hoverCardClock_ ? float(double(now - hoverCardClock_) / double(SDL_GetPerformanceFrequency()))
                                         : 0.0f;
        hoverCardClock_ = now;
        hc::Detail detail = hc::Detail::None;
        const UnitR* u = hoverCardUnit(detail);
        // No unit card: the feature or wreck under the pointer (a unit wins).
        std::optional<FeatureHover> fh;
        if (!u) fh = hoverCardFeature();
        const int64_t target = u ? int64_t(u->id) : fh ? fh->key : hc::kNone;
        if (!hoverCardDwell_.step(target, dt) || (!u && !fh)) return;
        loadTaFrame();
        if (!taConsole_ || !taTopBar_) return;
        const float k = taGapRect_.w > 0 ? taGapRect_.w / 294.0f : statsScaleEff();
        const float vx = float(viewX0()), vy = float(viewY0());
        const hc::Rect bounds{vx, vy, std::min(float(mapViewW(winW)), float(winW) - vx),
                              std::min(float(mapViewH(winH)), float(winH) - vy)};
        const float sx = screenMouseX_, sy = screenMouseY_;
        // The cursor's sprite round its hot spot: retail's are 32 px or less, the hot
        // spot anywhere from the corner (Normal) to the middle (Select, Attack).
        const float cs = float(std::max(1, settings_ ? settings_->cursorScale : 1));
        const hc::Rect cursor{sx - 16 * cs, sy - 16 * cs, 48 * cs, 48 * cs};
        if (fh) {
            const auto facts = featureFacts(fh->name);
            if (!facts) return;
            const ta::client::featurecard::Card card = ta::client::featurecard::card(*facts, fh->taken);
            float pw = 0, ph = 0;
            SDL_Texture* pic = featureHoverPic(*fh, pw, ph);
            const SDL_FPoint sz = featureCardSize(card, pic != nullptr, k);
            const SDL_FRect b = featureHoverBox(*fh);
            const hc::Rect featBox{b.x + vx, b.y + vy, b.w, b.h};
            const hc::Rect r = hc::place(bounds, sx, sy, hc::unite(featBox, cursor), sz.x, sz.y, 4 * uiScale_);
            const SDL_FRect box{std::round(r.x), std::round(r.y), sz.x, sz.y};
            drawFeatureCard(card, pic, pw, ph, box, k);
            hoverCardShownFeature_ = fh->key;
            hoverCardShownFeatureCard_ = card;
            hoverCardRect_ = box;
            return;
        }
        const SDL_FPoint sz = unitCardSize(*u, detail, k);
        hc::Rect unitBox{sx - 4, sy - 4, 8, 8};   // a minimap dot
        if (pointerArea() == ta::client::PointerArea::World) {
            const SDL_FRect b = unitPickBox(*u);
            unitBox = {b.x + vx, b.y + vy, b.w, b.h};
        }
        const hc::Rect r = hc::place(bounds, sx, sy, hc::unite(unitBox, cursor), sz.x, sz.y, 4 * uiScale_);
        const SDL_FRect box{std::round(r.x), std::round(r.y), sz.x, sz.y};
        drawUnitCard(*u, detail, box, k);
        hoverCardShownId_ = u->id;
        hoverCardShownDetail_ = detail;
        hoverCardRect_ = box;
    }

    // The hovered feature's box in view coordinates: its sprite as the painter places it
    // (featureSprite), with its reclaim pick circle; a wreck's pick circle, lifted onto
    // the relief as its body is drawn.
    SDL_FRect GameView::featureHoverBox(const FeatureHover& h) {
        const float zm = mapView_.zoom();
        const float x = h.feat ? h.feat->x : h.body->x, z = h.feat ? h.feat->z : h.body->z;
        const int fx = h.feat ? h.feat->fx : h.body->corpseFootX, fz = h.feat ? h.feat->fz : h.body->corpseFootZ;
        const float cx = (x - mapView_.offX()) * zm - terrainLiftX(x, z) * zm;
        const float cy = (z - mapView_.offY()) * zm - terrainLift(x, z) * zm;
        const float r = ta::client::reclaimPickRadius(fx, fz) * zm;
        SDL_FRect box{cx - r, cy - r, 2 * r, 2 * r};
        if (h.feat) {
            const FeatureSprite sp = featureSprite(*h.feat, zm);
            if (sp.tex && sp.dst.w > 0 && sp.dst.h > 0) {
                const float x0 = std::min(box.x, sp.dst.x), y0 = std::min(box.y, sp.dst.y);
                const float x1 = std::max(box.x + box.w, sp.dst.x + sp.dst.w), y1 = std::max(box.y + box.h, sp.dst.y + sp.dst.h);
                box = {x0, y0, x1 - x0, y1 - y0};
            }
        }
        return box;
    }

    // The card's picture: the frame the feature shows now; for a wreck, its corpse
    // feature's model drawn to a still (modelFeaturePicture). Sized in world pixels.
    SDL_Texture* GameView::featureHoverPic(const FeatureHover& h, float& w, float& ht) {
        w = ht = 0;
        if (h.feat) {
            const FeatureSprite sp = featureSprite(*h.feat, 1.0f);
            if (!sp.tex) return nullptr;
            w = sp.dst.w; ht = sp.dst.h;
            return sp.tex;
        }
        const FeatArt* a = modelFeaturePicture(h.name);
        if (!a) {
            const auto it = featureDefs_.find(h.name);
            a = it != featureDefs_.end() ? featureArtFor(it->second) : nullptr;
        }
        if (!a || !a->tex) return nullptr;
        w = float(a->w); ht = float(a->h);
        return a->tex;
    }

    // The feature card's measures, in the unit card's units before the scale k: a 64
    // unit picture (when there is one), a 210 unit column of the description and one
    // row per figure or flag, 6 units of margin all round.
    SDL_FPoint GameView::featureCardSize(const ta::client::featurecard::Card& c, bool pic, float k) const {
        const float fh = float(std::max(8, taConsole_ ? taConsole_->height() : 8));
        const float textH = fh + 5 + (fh + 2) * float(c.rows.size());
        const float innerH = std::max(pic ? 64.0f : 0.0f, textH);
        return {((pic ? 64 + 8 : 0) + 210 + 12) * k, (innerH + 12) * k};
    }

    // A feature's card in `box` at scale k, the unit card's panel: its picture, its
    // description in the name colour (palette 0x53, as retail's footer prints it), then
    // its reclaim metal and energy and its flags (featurecard::card).
    void GameView::drawFeatureCard(const ta::client::featurecard::Card& c, SDL_Texture* pic, float picW, float picH,
                                   const SDL_FRect& box, float k) {
        namespace fc = ta::client::featurecard;
        if (!taConsole_ || !taTopBar_) return;
        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren_, 14, 12, 10, 215);
        SDL_RenderFillRectF(ren_, &box);
        SDL_SetRenderDrawColor(ren_, 96, 84, 60, 255);
        SDL_RenderDrawRectF(ren_, &box);
        const float fh = float(std::max(8, taConsole_->height()));
        const float textH = fh + 5 + (fh + 2) * float(c.rows.size());
        const float innerH = std::max(pic ? 64.0f : 0.0f, textH);
        ta::GuiLayout F;
        F.scale = k;
        F.ox = box.x + 6 * k;
        F.oy = box.y + 6 * k;
        float x0 = 0;
        if (pic) {
            if (picW > 0 && picH > 0) {
                // Fitted into the 64 unit square, centred; a small sprite at most doubled.
                const float s = std::min({64.0f / picW, 64.0f / picH, 2.0f});
                const float w = picW * s, h = picH * s;
                const SDL_FRect d = F.rect((64 - w) / 2, (innerH - h) / 2, w, h);
                SDL_RenderCopyF(ren_, pic, nullptr, &d);
            }
            x0 = 64 + 8;
        }
        const float w = 210;
        const SDL_Color nameC = taTopBar_->paletteColor(0x53);
        const SDL_Color white{255, 255, 255, 255}, dim{170, 175, 185, 255};
        const SDL_Color metalC{150, 205, 255, 255}, energyC{255, 225, 90, 255}, warnC{235, 150, 90, 255};
        float y = (innerH - textH) / 2;
        taConsole_->draw(ren_, F, x0, y, c.title, nameC);
        y += fh + 5;
        for (const fc::Row& r : c.rows) {
            const SDL_Color tone = r.tone == fc::Tone::Metal ? metalC : r.tone == fc::Tone::Energy ? energyC
                                 : r.tone == fc::Tone::Warn ? warnC : dim;
            if (r.value.empty()) taConsole_->draw(ren_, F, x0, y, r.label, tone);
            else {
                taConsole_->draw(ren_, F, x0, y, r.label, dim);
                taConsole_->draw(ren_, F, x0 + w * 0.62f, y, r.value, r.tone == fc::Tone::Plain ? white : tone);
            }
            y += fh + 2;
        }
    }

    int GameView::hoverUnitForShot(const char* spec) {
        const std::string want = spec ? spec : "";
        const UnitR* pick = nullptr;
        for (const UnitR* up : front().live) {
            const UnitR& u = *up;
            if (!mainViewVisible(u)) continue;
            const bool ours = u.player == localPlayer_;
            const bool match = want == "own" ? ours
                             : want == "enemy" ? !ours && !worldTables().allied(u.player, localPlayer_)
                             : u.type->id == want;
            if (match) { pick = &u; break; }
        }
        if (!pick) return -1;
        const SDL_FRect b = unitPickBox(*pick);
        trackMouse(float(viewX0()) + b.x + b.w / 2, float(viewY0()) + b.y + b.h / 2);
        hoverCardDwell_.id = pick->id;
        hoverCardDwell_.t = ta::client::hovercard::kDelaySeconds;
        return pick->id;
    }

    std::string GameView::hoverFeatureForShot(const char* spec) {
        const std::string want = spec ? spec : "";
        const auto& types = worldTables().featureTypes();
        // The harness asks before its first draw has told the view its size: the
        // target it draws into.
        if (winW_ <= 0 || winH_ <= 0) {
            int w = 0, h = 0;
            if (SDL_Texture* t = SDL_GetRenderTarget(ren_)) SDL_QueryTexture(t, nullptr, nullptr, &w, &h);
            else SDL_GetRendererOutputSize(ren_, &w, &h);
            winW_ = w; winH_ = h;
        }
        const auto wanted = [&](const std::string& name, bool body) {
            const auto facts = featureFacts(name);
            if (!facts) return false;
            const bool wreck = body || name.find("_dead") != std::string::npos || name.find("_heap") != std::string::npos;
            if (want == "wreck") return wreck;
            if (want == "tree") {   // a living one: category trees, not a burnt stage
                const auto it = featureDefs_.find(name);
                std::string cat = it != featureDefs_.end() ? it->second.valueOr("category", "") : "";
                std::transform(cat.begin(), cat.end(), cat.begin(), ::tolower);
                return cat == "trees" && facts->flamable;
            }
            if (want == "metal") return !wreck && !facts->indestructible && facts->reclaimable && facts->metal > 0;
            if (want == "deposit") return facts->deposit();
            if (want == "vent") return facts->geothermal;
            if (want == "car") return facts->description == "Car";
            return name.find(want) != std::string::npos || facts->description == want;
        };
        // Candidates: world point and target, nearest the view's centre first.
        const float zm = mapView_.zoom();
        const float cx = mapView_.offX() + float(mapViewW(winW_)) * 0.5f / zm;
        const float cz = mapView_.offY() + float(mapViewH(winH_)) * 0.5f / zm;
        struct Cand { float d; float x, z; int64_t key; std::string name; };
        std::vector<Cand> cands;
        for (const auto& f : features_)
            if (featureDrawnR(f) && wanted(f.name, false))
                cands.push_back({(f.x - cx) * (f.x - cx) + (f.z - cz) * (f.z - cz), f.x, f.z,
                                 ta::client::hovercard::featureKey(f.simId), f.name});
        for (const UnitR* up : front().live)
            if (bodyDrawnR(*up) && size_t(up->corpseFeat) < types.size() && wanted(types[size_t(up->corpseFeat)].name, true))
                cands.push_back({(up->x - cx) * (up->x - cx) + (up->z - cz) * (up->z - cz), up->x, up->z,
                                 ta::client::hovercard::bodyKey(up->id), types[size_t(up->corpseFeat)].name});
        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
        std::fprintf(stderr, "hover card shot: %zu feature(s) of %zu drawn are '%s'\n", cands.size(), features_.size(), want.c_str());
        for (const Cand& c : cands) {
            // The view centred on it, the pointer on its drawn centre; take it when the
            // card's own pick finds it there (no unit over it, no nearer feature).
            initialCamera_.reset();
            follow_ = false;
            mapView_.setOffset(c.x - float(mapViewW(winW_)) * 0.5f / zm, c.z - float(mapViewH(winH_)) * 0.4f / zm);
            const float px = (c.x - mapView_.offX()) * zm - terrainLiftX(c.x, c.z) * zm;
            const float py = (c.z - mapView_.offY()) * zm - terrainLift(c.x, c.z) * zm;
            trackMouse(float(viewX0()) + px, float(viewY0()) + py);
            const auto h = hoverCardFeature();
            if (!h || h->key != c.key) continue;
            hoverCardDwell_.id = c.key;
            hoverCardDwell_.t = ta::client::hovercard::kDelaySeconds;
            return c.name;
        }
        return {};
    }

    GameView::TaGroupCard GameView::taGroupCard(float gapW) const {
        TaGroupCard c;
        c.tpx = std::clamp(gapW / 230.0f, 1.0f, std::max(1.0f, 1.3f * uiScale_));
        c.P = std::min(64.0f * uiScale_, gapW - 12);
        c.gap = 4.0f * uiScale_;
        c.room = std::max(0.0f, gapW - 12 - c.P);
        c.headH = 7 * c.tpx + 12;
        c.h = c.P + 12 + c.headH;   // one row of portraits, or two folded into it
        return c;
    }

    GameView::TaBarGeom GameView::taResourceBarGeom(int winW) const {
        constexpr float kArtX = 129, kArtW = 640 - kArtX, kArtH = 32, kSplit = 400;
        TaBarGeom g;
        const float areaW = float(mapViewW(winW));
        const float gapW0 = std::min(taGapWidth(), areaW * 0.42f);   // the panel scales to it
        g.scale = std::max(0.1f, std::min(uiScale_ * resourceBarScale_, (areaW - gapW0) / kArtW));
        g.gapW = std::min(gapW0, std::max(0.0f, areaW - kArtW * g.scale));
        g.w = kArtW * g.scale + g.gapW;
        g.h = kArtH * g.scale;
        // Window coordinates: across the view, which starts past a left-hand column.
        g.x = float(viewX0()) + (resourceBarAlign_ == 0 ? 0.0f
                                : resourceBarAlign_ == 2 ? areaW - g.w
                                                         : std::round((areaW - g.w) / 2));
        g.y = replayMode_ && replayBar_.box.h > 0 ? replayBar_.box.y + replayBar_.box.h + 4 : 0.0f;
        g.splitX = g.x + (kSplit - kArtX) * g.scale;
        return g;
    }

    std::pair<float, float> GameView::overscrollMargins(int winW, int winH) const {
        if (poster_ || posterFrame_ || benchmarkMode_ || !hudShown()) return {0.0f, 0.0f};
        // Top: the resource bar, and the tallest selection panel that hangs from its gap
        // (renderTaSelection): one own armed unit's readout (every row), or the
        // several-type strip. The view's top is the window's (viewY0).
        const TaBarGeom g = taResourceBarGeom(winW);
        float top = g.y + g.h;
        if (g.gapW > 0) {
            // (one unit's card is (innerH + 12) * k tall, k = gap / 294: unitCardSize)
            top = std::max(top, g.y + (unitCardMetrics(true, true).innerH + 12) * (g.gapW / 294.0f));
            top = std::max(top, g.y + taGroupCard(g.gapW).h);
        }
        // Bottom: the build row (drawPanel) of the longest menu, wrapped as this window
        // wraps it; its box's top is what covers the view.
        if (maxBuildMenuN_ < 0) {
            maxBuildMenuN_ = 0;
            for (const auto& [id, type] : registry_.types())
                maxBuildMenuN_ = std::max(maxBuildMenuN_, int(registry_.buildable(id).size()));
            if (maxBuildMenuN_ == 0) maxBuildMenuN_ = 1;   // a stockpiler's one button at least
        }
        const float areaW = float(mapViewW(winW));
        const auto lay = ta::buildrow::layout(maxBuildMenuN_, float(winH), buildRowBaseH(), buildBarScale_,
                                              areaW, areaW, buildBarAlign_, 1.0f);
        const float bottom = lay.rows > 0 ? float(winH) - lay.box.y : 0.0f;
        // Never more than half the view: a big build scale on a short window wraps the
        // longest menu over most of it, and the map should not scroll away with it.
        const float cap = 0.5f * float(mapViewH(winH));
        return {std::clamp(top - float(viewY0()), 0.0f, cap), std::clamp(bottom, 0.0f, cap)};
    }

    // Past the playable area (overscroll), in view coordinates: the screen rows above
    // its top edge and below its bottom one (and the columns past its sides, which
    // the clamp never shows). The same edges drawOffMap fills.
    bool GameView::overOffMap(float vx, float vy) const {
        const float zm = std::max(mapView_.zoom(), 1e-6f);
        const float pw = float(MapView::playableW(mapView_.map().blocksX * 32)),
                    ph = float(MapView::playableH(mapView_.map().blocksY * 32));
        if (pw <= 0 || ph <= 0) return false;
        const float x0 = -mapView_.offX() * zm, y0 = -mapView_.offY() * zm;
        const float x1 = (pw - mapView_.offX()) * zm, y1 = (ph - mapView_.offY()) * zm;
        return vx < std::round(x0) || vy < std::round(y0) || vx >= std::round(x1) || vy >= std::round(y1);
    }

    // The side column's backing (renderTaFrame) over what the view shows past the
    // playable area, with the column's edge line along the map's edge: over the
    // terrain, units, effects and fog there, under the HUD. View coordinates.
    void GameView::drawOffMap(int viewW, int viewH) {
        const float zm = std::max(mapView_.zoom(), 1e-6f);
        const float pw = float(MapView::playableW(mapView_.map().blocksX * 32)),
                    ph = float(MapView::playableH(mapView_.map().blocksY * 32));
        if (pw <= 0 || ph <= 0) return;
        const float W = float(viewW), H = float(viewH);
        const float x0 = std::round(-mapView_.offX() * zm), y0 = std::round(-mapView_.offY() * zm);
        const float x1 = std::round((pw - mapView_.offX()) * zm), y1 = std::round((ph - mapView_.offY()) * zm);
        if (x0 <= 0 && y0 <= 0 && x1 >= W && y1 >= H) return;
        SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(ren_, kHudColumnBack.r, kHudColumnBack.g, kHudColumnBack.b, 255);
        const float my0 = std::clamp(y0, 0.0f, H), my1 = std::clamp(y1, 0.0f, H);
        if (y0 > 0) { const SDL_FRect r{0, 0, W, my0}; SDL_RenderFillRectF(ren_, &r); }
        if (y1 < H) { const SDL_FRect r{0, my1, W, H - my1}; SDL_RenderFillRectF(ren_, &r); }
        if (x0 > 0) { const SDL_FRect r{0, my0, std::min(x0, W), my1 - my0}; SDL_RenderFillRectF(ren_, &r); }
        if (x1 < W) { const SDL_FRect r{std::max(x1, 0.0f), my0, W - std::max(x1, 0.0f), my1 - my0}; SDL_RenderFillRectF(ren_, &r); }
        // The column's edge line, on the fill's side of each map edge.
        SDL_SetRenderDrawColor(ren_, kHudColumnEdge.r, kHudColumnEdge.g, kHudColumnEdge.b, 255);
        const float ex0 = std::max(x0, 0.0f), ex1 = std::min(x1, W);
        if (y0 > 0 && y0 <= H) SDL_RenderDrawLineF(ren_, ex0, y0 - 1, ex1 - 1, y0 - 1);
        if (y1 < H && y1 >= 0) SDL_RenderDrawLineF(ren_, ex0, y1, ex1 - 1, y1);
        if (x0 > 0 && x0 <= W) SDL_RenderDrawLineF(ren_, x0 - 1, my0, x0 - 1, my1 - 1);
        if (x1 < W && x1 >= 0) SDL_RenderDrawLineF(ren_, x1, my0, x1, my1 - 1);
    }

    // The metal / energy bar (TotalA.exe 0x4690ab..0x46960b): the side's PANELTOP art
    // (x 129..640 of retail's top bar) and sidedata's readouts on it, floating over the
    // top of the view at RESOURCE BAR (left / center / right) and UI SCALE x RESOURCE
    // BAR SCALE, shrunk only when the view is too narrow for it:
    //   - the LOGO: the shown player's emblem (0x4690ab -> 0x467c00);
    //   - each bar filled x1 .. x1 + (x2 - x1) * stored / storage over y1..y2, in the
    //     side's energycolor / metalcolor (palette.pal; 0x4690f3..0x46912e);
    //   - <RES>NUM the amount stored, "%d" at (x1, y1); <RES>0 a "0" at the bar's
    //     left end; <RES>MAX the storage, "%d" right-aligned to x1 (0x469247);
    //   - ENERGYPRODUCED / CONSUMED "%d" ("%dK" past 99999, 0x4692a5 / 0x469336),
    //     METALPRODUCED / CONSUMED "%.1f" (0x469578 / 0x4695cf).
    void GameView::renderTaResourceBar(int winW, int winH) {
        (void)winH;
        const auto& s = ta::sides::at(taFrameSide_);
        // Split at art x 400, between the metal half (logo, METAL*, to 395) and the
        // energy half (ENERGY*, from 400): the selection panel sits in the gap (ours).
        constexpr float kArtX = 129;
        const TaBarGeom g = taResourceBarGeom(winW);
        const float sc = g.scale, gapW = g.gapW, barW = g.w, barH = g.h, x = g.x, y = g.y, splitX = g.splitX;
        // The overlays in the view's corners stack under it.
        if (resourceBarAlign_ != 2) topLeft_.place(y, barH);
        if (resourceBarAlign_ != 0) statsBottom_ = y + barH;
        taResourceRect_ = {x, y, barW, barH};
        ta::GuiLayout L;   // the metal half
        L.scale = sc;
        L.ox = x - kArtX * sc;
        L.oy = y;
        ta::GuiLayout R = L;   // the energy half, past the gap
        R.ox += gapW;
        taGapRect_ = {splitX, y, gapW, barH};
        {
            // Backing under each half only: the gap shows the map until a selection
            // panel fills it.
            SDL_SetRenderDrawColor(ren_, 0, 0, 0, 255);
            const SDL_FRect backL{x, y, splitX - x, barH}, backR{splitX + gapW, y, x + barW - splitX - gapW, barH};
            SDL_RenderFillRectF(ren_, &backL);
            SDL_RenderFillRectF(ren_, &backR);
            const SDL_Rect left{int(x), int(y), int(std::ceil(splitX - x)), int(std::ceil(barH))};
            SDL_RenderSetClipRect(ren_, &left);
            taTopBar_->drawSequence(s.intGaf, "PANELTOP", 0, kArtX, 0, L);
            const SDL_Rect right{int(splitX + gapW), int(y), int(std::ceil(x + barW - splitX - gapW)), int(std::ceil(barH))};
            SDL_RenderSetClipRect(ren_, &right);
            taTopBar_->drawSequence(s.intGaf, "PANELTOP", 0, kArtX, 0, R);
            const SDL_Rect all{int(x), int(y), int(std::ceil(barW)), int(std::ceil(barH))};
            SDL_RenderSetClipRect(ren_, &all);
        }
        // +View: the viewed player's books (TotalA.exe reads +0x2a43 for the bar).
        const int shown = std::clamp(watchOnly() ? hudPlayer() : seenAs(), 0, std::max(0, frameNumPlayers() - 1));
        const PlayerR& p = framePlayer(shown);
        // The stored amounts as TotalA.exe shows them (0x468e7b..0x468f6c): a display
        // copy (game +0x37e3f, saved back at 0x468fec) steps toward the stored whole
        // number by a truncated eighth of the gap, at least one, then is held to the
        // storage cap -- energy then metal. It moves once per main-loop pass (the bar
        // is drawn at the end of 0x496790, which runs at most one sim tick), so the
        // readout rolls between the once-a-second settles and counts up from 0 at the
        // start. Stepped here 30 times a second of wall time, at any frame rate. The
        // bars fill from the same shown values (0x4690f3, 0x469184).
        {
            const uint64_t now = SDL_GetTicks64();
            if (!taShownAt_) taShownAt_ = now;
            int steps = int(std::min<uint64_t>((now - taShownAt_) * 30 / 1000, 30));
            taShownAt_ += uint64_t(steps) * 1000 / 30;
            if (steps == 30) taShownAt_ = now;   // a long stall: no catching up
            auto step = [](float shownV, float real) {
                const int a = int(shownV), b = int(real);   // _ftol (0x4e43a0) truncates
                int d = b - a;
                d = d / 8 != 0 ? d / 8 : (d > 0 ? 1 : d < 0 ? -1 : 0);
                return float(a + d);
            };
            while (steps-- > 0) {
                taShownE_ = step(taShownE_, p.energy);
                taShownM_ = step(taShownM_, p.metal);
                if (taShownE_ > p.energyCap) taShownE_ = p.energyCap;
                if (taShownM_ > p.metalCap) taShownM_ = p.metalCap;
            }
        }
        if (auto it = taBarRects_.find("LOGO"); it != taBarRects_.end())
            if (SDL_Texture* logo = taLogo(playerColorSlot(shown))) {
                const SDL_Rect r = it->second;
                const SDL_FRect d = L.rect(float(r.x), float(r.y), float(r.w - r.x + 1), float(r.h - r.y + 1));
                SDL_RenderCopyF(ren_, logo, nullptr, &d);
            }
        const auto half = [&](const char* key) -> const ta::GuiLayout& { return key[0] == 'E' ? R : L; };
        auto bar = [&](const char* key, float value, float cap, SDL_Color c) {
            auto it = taBarRects_.find(key);
            if (it == taBarRects_.end() || cap <= 0) return;
            const ta::GuiLayout& L = half(key);
            const SDL_Rect r = it->second;
            const float frac = std::clamp(value / cap, 0.0f, 1.0f);
            const SDL_FRect f = L.rect(float(r.x), float(r.y), float(r.w - r.x) * frac, float(std::max(1, r.h - r.y + 1)));
            SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, 255);
            SDL_RenderFillRectF(ren_, &f);
        };
        auto text = [&](const char* key, const std::string& t, SDL_Color c, bool right) {
            auto it = taBarRects_.find(key);
            if (it == taBarRects_.end() || !taConsole_) return;
            const ta::GuiLayout& L = half(key);
            float tx = float(it->second.x);
            if (right) tx -= float(taConsole_->width(t));
            taConsole_->draw(ren_, L, tx, float(it->second.y), t, c);
        };
        auto whole = [](float v) { return std::to_string(int(v)); };
        auto big = [](float v) {   // 0x46927a / 0x469308: past +-99999 the count goes in thousands
            const int n = int(std::fabs(v));
            return std::fabs(v) > 99999.0f ? std::to_string(n / 1000) + "K" : std::to_string(n);
        };
        auto tenth = [](float v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", double(std::fabs(v))); return std::string(b); };
        const SDL_Color white{255, 255, 255, 255};
        // The produced / consumed colours are entries of TA's interface colour table
        // (game +0xdcb, +0xa / +0xc); which palette slots those are is not traced.
        const SDL_Color made{0, 255, 0, 255}, spent{255, 64, 64, 255};
        bar("ENERGYBAR", taShownE_, p.energyCap, taTopBar_->paletteColor(s.energyColor ? s.energyColor : 208));
        bar("METALBAR", taShownM_, p.metalCap, taTopBar_->paletteColor(s.metalColor ? s.metalColor : 224));
        text("ENERGYNUM", whole(taShownE_), white, false);
        text("ENERGY0", "0", white, false);
        text("ENERGYMAX", whole(p.energyCap), white, true);
        text("ENERGYPRODUCED", big(p.energyIncome), made, false);
        text("ENERGYCONSUMED", big(p.energyExpense), spent, false);
        text("METALNUM", whole(taShownM_), white, false);
        text("METAL0", "0", white, false);
        text("METALMAX", whole(p.metalCap), white, true);
        text("METALPRODUCED", tenth(p.metalIncome), made, false);
        text("METALCONSUMED", tenth(p.metalExpense), spent, false);
        SDL_RenderSetClipRect(ren_, nullptr);
    }

    // Clicks on the order buttons. True when the click belonged to them.
    bool GameView::taHudEvent(const SDL_Event& e) {
        if (taHudPage_.empty()) return false;
        ta::TaGuiView* page = taPage(taHudPage_);
        if (!page) return false;
        const bool mouse = e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP;
        if (mouse) {
            const float mx = float(e.button.x), my = float(e.button.y);
            const SDL_FRect& r = taOrdersRect_;
            if (mx < r.x || my < r.y || mx >= r.x + r.w || my >= r.y + r.h) return false;   // the crop
            if (!page->at(mx, my, taHudLayout_)) return false;
        }
        if (watchOnly()) return mouse;
        if (mouse && e.button.button != SDL_BUTTON_LEFT) return true;   // any other press on the page
        const std::string hit = page->handle(e, taHudLayout_);
        if (hit.empty()) return mouse;
        const int side = std::max(0, ta::sides::find(side_));
        const std::string prefix = upperStr(ta::sides::at(side).prefix);
        std::string n = upperStr(hit);
        if (n.rfind(prefix, 0) == 0) n = n.substr(prefix.size());
        taPressButton(n);
        return true;
    }

    bool GameView::sidebarButtonLit(const std::string& n) {
        const std::string pageName = taSidebarPage();
        if (pageName.empty()) return false;
        ta::TaGuiView* page = taPage(pageName);
        if (!page) return false;
        const std::string prefix = ta::sides::at(std::max(0, ta::sides::find(side_))).prefix;
        taHudPage_ = pageName;
        applyTaOrderPage(*page, prefix);
        const std::string name = upperStr(prefix) + n;
        if (!page->visible(name)) return false;
        for (const auto& g : page->screen().gadgets)
            if (upperStr(g.name) == name) return !g.grayedOut;
        return false;
    }

    // A sidebar order button pressed, by click or by its key (retail's quickkeys
    // press the same gadgets, <SIDE>GEN.GUI `quickkey`): `n` without the side prefix.
    void GameView::taPressButton(const std::string& n) {
        const std::string prefix = upperStr(ta::sides::at(std::max(0, ta::sides::find(side_))).prefix);
        // The press's retail sound (client/guisound.h: 0x419be0 orders).
        playGuiSound(ta::guisound::sidebar(n), "sidebar", n);
        auto stopAll = [&] {
            for (int id : selection_) {
                ta::net::Command c;
                c.kind = ta::net::Cmd::Stop;
                c.unitId = id;
                issue(c);
            }
            pendingCmd_ = 0;
        };
        // An order button arms its mode; pressing the armed one again disarms it.
        const auto arm = [&](char mode) { pendingCmd_ = pendingCmd_ == mode ? 0 : mode; };
        if (n == "MOVE") arm('m');
        else if (n == "ATTACK") arm('a');
        else if (n == "PATROL") arm('p');
        else if (n == "DEFEND") arm('g');
        else if (n == "REPAIR") {
            // Aircraft that cannot repair go to a repair pad at once (engine feature,
            // Cmd::AirRepair); a selection with a repairer still takes the cursor.
            bool repairer = false;
            for (const UnitR* u : taOrderUnits()) {
                if (u->type->orderFlags & ta::sim::UnitType::kOrderRepair) repairer = true;
                else if (u->type->canFly && !u->type->isStructure()) {
                    ta::net::Command c;
                    c.kind = ta::net::Cmd::AirRepair;
                    c.unitId = u->id;
                    issue(c);
                }
            }
            if (repairer) arm('r');
            else if (ta::TaGuiView* pg = taPage(taHudPage_)) pg->setPressed(prefix + "REPAIR", false);   // a press, like STOP
        }
        else if ((n == "ONOFF" || n == "CLOAK") && n == taAutoRepairSlot_) {
            // AUTO REPAIR: every selected aircraft to the next state (mixed or off: on).
            int flyers = 0, autoOn = 0;
            for (const UnitR* u : taOrderUnits())
                if (u->type->canFly && !u->type->isStructure()) { ++flyers; autoOn += u->autoRepair ? 1 : 0; }
            const bool on = !(flyers && autoOn == flyers);
            taStatePending_["AUTOREPAIR"] = {on ? 1 : 0, SDL_GetTicks() + 1500};
            for (const UnitR* u : taOrderUnits())
                if (u->type->canFly && !u->type->isStructure()) {
                    ta::net::Command c;
                    c.kind = ta::net::Cmd::AutoRepair;
                    c.unitId = u->id;
                    c.targetId = on ? 1 : 0;
                    issue(c);
                }
        }
        else if (n == "LOAD") arm('l');
        else if (n == "BLAST") arm('d');   // the Commander's D-gun
        else if (n == "UNLOAD") arm('u');
        else if (n == "CAPTURE") arm('k');   // armed CAPTURE (0x419ffb: mode 13)
        else if (n == "RECLAIM") arm('c');   // armed reclaim (clickrules.h 'c', 0x43f0e0 action 12)
        else if (n == "STOP") stopAll();
        else if (n == "FIREORD" || n == "MOVEORD" || n == "ONOFF" || n == "CLOAK") {
            // A state button sets the whole selection to the summary's next state
            // (handler 0x41a490, client/orderpage.h); the order goes to every
            // selected unit (0x48cf30), the sim keeping it to the types that
            // take it (Standing_*Order: 0x48d0d7 / 0x48d104).
            std::vector<ta::client::OrderPageUnit> sel;
            for (const UnitR* u : taOrderUnits())
                sel.push_back({u->type->orderFlags, u->moveState, u->fireState, u->active, u->cloakOn});
            const auto s = ta::client::orderSummary(sel);
            const auto hold = [&](int stage) { taStatePending_[n] = {stage, SDL_GetTicks() + 1500}; };
            if (n == "FIREORD" && s.fire != 4) {        // STANDING_FIREORDER (0x41a5d9..0x41a6ad)
                issuePerUnit(ta::net::Cmd::StandingOrder, ta::client::nextStandingState(s.fire), 1);
                hold(ta::client::nextStandingState(s.fire));
            } else if (n == "MOVEORD" && s.move != 4) { // STANDING_MOVEORDER (0x41a4d5..0x41a5aa)
                issuePerUnit(ta::net::Cmd::StandingOrder, ta::client::nextStandingState(s.move), 0);
                hold(ta::client::nextStandingState(s.move));
            } else if (n == "ONOFF" && s.onOff != 3) {  // ACTIVATE / DEACTIVATE (0x41a7db..0x41a88f)
                issuePerUnit(ta::net::Cmd::SetActive, ta::client::nextOnOff(s.onOff) ? 1 : 0);
                hold(ta::client::nextOnOff(s.onOff) ? 1 : 0);
            } else if (n == "CLOAK" && s.cloak != 3) {  // CLOAK_ON / CLOAK_OFF (0x41a743..0x41a7a5)
                issuePerUnit(ta::net::Cmd::Cloak, ta::client::nextCloak(s.cloak) ? 1 : 0);
                hold(ta::client::nextCloak(s.cloak) ? 1 : 0);
            }
        }
    }


