// TA's F1 unit-information dialog, UNITINFOx.GUI, through the .GUI runtime
// (client/taguiview.h). The rules -- which unit, the texts, the placement -- are
// client/unitinfo.h; docs/retail-gui.md section 3.2 has the retail reading.
// Client only: it reads the render frame and the type registry, and sends nothing.

#include "client/gameview.h"
#include "client/artscale.h"
#include "client/guisound.h"
#include "client/unitinfo.h"
#include "gaf/gaf.h"
#include "gui/tagui.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ui = ta::client::unitinfo;

// TotalA.exe 0x4942e0. First the gadget under the pointer: a build picture is named
// after its unit (0x488b10 looks the name up), any other gadget -- an order button,
// the dialog's own DONE or HOTR -- is no unit and opens nothing, without falling back
// to the world. With no gadget, the unit under the pointer in the view or the minimap
// dot within 2 px (game +0x2cba, 0x48cd80), if it passes 0x465ac0 for the viewer: own,
// or seen (not cloaked, not under the sea unless a sonar contact). The engine's own
// type pictures (the selection's portraits, the IDLE BUILDERS icons) count as build
// pictures; its other HUD pieces (the resource bar, the selection panel) as gadgets.
// Asked only with no dialog up (F1 with one up closes it, toggleUnitInfo).
GameView::UnitInfoSubject GameView::unitInfoSubject() {
    using ta::client::PointerArea;
    const float sx = screenMouseX_, sy = screenMouseY_;
    if (sx < 0 || sy < 0) return {};
    for (const auto& [r, type] : iconRects_)
        if (type && overRect(r, sx, sy)) return {type};
    for (const auto& [r, id] : selPortraitRects_)
        if (!id.empty() && overRect(r, sx, sy)) return {registry_.find(id)};
    for (const auto& icon : idleRects_)
        if (icon.type && overRect(icon.r, mouseX_, mouseY_)) return {icon.type};   // view coordinates
    if (overBuildMenu(sx, sy) || overRect(taSelPanelRect_, sx, sy) || overRect(taOrdersRect_, sx, sy) ||
        (overRect(taResourceRect_, sx, sy) && !overRect(taGapRect_, sx, sy)))
        return {};
    const PointerArea area = pointerArea();
    if (area != PointerArea::World && area != PointerArea::Minimap) return {};
    const UnitR* u = hoveredUnit(area);
    // 0x465ac0: a cloaked unit only for its owner (ours: and the players it shares
    // sight with), and otherwise what the viewer's sight shows -- a radar dot is not
    // enough. The view's pick already asks canPickUnit; the minimap's takes radar.
    if (!u || !u->alive() || !u->type || (u->cloaked && !u->sightShared) || !canPickUnit(*u)) return {};
    return {u->type, int(u->worldPosition[1] >> 16)};   // the height the range rings take
}

void GameView::toggleUnitInfo() {
    if (unitInfo_) closeUnitInfo();
    else {
        const UnitInfoSubject s = unitInfoSubject();
        openUnitInfo(s.type, s.heightPx);
    }
}

void GameView::openUnitInfo(const ta::sim::UnitType* type, int heightPx) {
    if (!type) return;
    UnitInfoDialog d;
    d.type = type;
    try {
        ta::tagui::Screen screen = ta::tagui::load(vfs_, ui::kGui);
        // panel=NULL would tile commongui BackTile (retail): drawUnitInfo puts the
        // plain panel (ui::kPanel*) under the GUI instead.
        if (!screen.gadgets.empty()) screen.gadgets.front().panel.clear();
        d.view = std::make_unique<ta::TaGuiView>(ren_, vfs_, std::move(screen), false);   // palette.pal
    } catch (const std::exception& e) {
        std::fprintf(stderr, "unit info: %s: %s\n", ui::kGui, e.what());
        return;
    }
    auto& gadgets = d.view->screen().gadgets;
    // Build Time is for one of the player's own selected builders that can build it,
    // else the type's usual builder (ui::builderFor). The engine's Sensors and
    // Weapons (ui::sheet) widen the container and grow it to fit, DONE under them.
    std::vector<const ta::sim::UnitType*> selected;
    for (int id : selection_)
        if (const UnitR* u = frameUnitP(id); u && u->type && u->player == localPlayer_) selected.push_back(u->type);
    const ta::TaGuiView& view = *d.view;
    const ui::Sheet sheet = ui::sheet(*type, ui::builderFor(registry_, *type, selected),
                                      ta::client::rangeRingStats(worldTables(), *type, heightPx, true),
                                      [&view](const std::string& s) { return view.textWidth(s); });
    gadgets.front().w = sheet.w;
    gadgets.front().h = sheet.h;
    if (ta::tagui::Gadget* done = d.view->screen().find("DONE")) done->y = sheet.doneY;
    const int containerW = gadgets.front().w;
    // 0x4ab1b0 appends a type-5 "TEXT" label; the re-init that follows (flags 0x40)
    // skips the per-gadget init, so each keeps colour 15 and attribs 0x411.
    const auto addText = [&](const std::string& text, int x, int y) {
        ta::tagui::Gadget g;
        g.type = ta::tagui::Type::Label;
        g.index = int(gadgets.size());
        g.name = "TEXT";
        g.x = x; g.y = y;
        g.w = ui::textWidth(containerW, x);
        g.h = ui::kTextH;
        g.attribs = ui::kTextAttribs;
        g.colorf = ui::kTextColor;
        g.text = text;
        gadgets.push_back(std::move(g));
    };
    for (const auto& t : sheet.texts) addText(t.text, t.x, t.y);
    d.view->setText("NAME", ui::name(*type));
    // HOTR: [HOTR+0xba] = the picture, [HOTR+0xb6] = 0x494290, which blits it 1:1 at
    // the gadget's top-left; a picture that failed to load draws nothing.
    int factor = 1;
    const std::string path = ui::picturePath(*type);
    try {
        if (vfs_.has(path)) {
            const auto img = ta::gaf::loadPcx(vfs_.read(path), path);
            d.pic = ta::art::makeTexture(ren_, img.rgba, img.width, img.height, &factor);
            d.picW = img.width; d.picH = img.height;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "unit info: %s: %s\n", path.c_str(), e.what());
    }
    if (d.pic) {
        SDL_Texture* pic = d.pic;
        const int pw = d.picW, ph = d.picH;
        d.view->drawSurface = [this, pic, pw, ph, factor](const ta::tagui::Gadget& g, SDL_FRect r) {
            if (g.w <= 0 || g.h <= 0) return;
            const float s = r.w / float(g.w);
            const int w = std::min(pw, g.w), h = std::min(ph, g.h);
            const SDL_Rect src{0, 0, w * factor, h * factor};
            const SDL_FRect dst{r.x, r.y, float(w) * s, float(h) * s};
            SDL_RenderCopyF(ren_, pic, &src, &dst);
        };
    }
    unitInfo_ = std::move(d);
}

void GameView::closeUnitInfo() {
    if (!unitInfo_) return;
    // DONE (0x49fd60): smlbutton through 0x47f1a0, then the manager pops the GUI.
    playGuiSound(ta::guisound::kSmlButton, "unitinfo", "DONE");
    unitInfo_.reset();
}

ta::GuiLayout GameView::unitInfoLayout(const UnitInfoDialog& d, int winW, int winH) const {
    const auto& c = d.view->screen().container();
    // Retail draws the dialog 1:1 in screen pixels; ours at UI SCALE, as the order page.
    const float s = uiScale_;
    const ta::hud::Frame f = hudFrame(winW);
    const ui::Pos p = ui::place(int(f.viewX), int(f.viewW), winW, winH, int(std::lround(float(c.w) * s)),
                                int(std::lround(float(c.h) * s)));
    ta::GuiLayout L;
    L.scale = s;
    L.ox = float(p.x) - float(d.view->originX()) * s;
    L.oy = float(p.y) - float(d.view->originY()) * s;
    return L;
}

SDL_FRect GameView::unitInfoRect(int winW, int winH) const {
    if (!unitInfo_) return {0, 0, 0, 0};
    const auto& d = *unitInfo_;
    const auto& c = d.view->screen().container();
    const ta::GuiLayout L = unitInfoLayout(d, winW, winH);
    return L.rect(float(d.view->originX()), float(d.view->originY()), float(c.w), float(c.h));
}

// The dialog's input. The GUI manager hit-tests only the top GUI (0x4aa15f): a
// press on it is its own; Enter and Esc go to its crdefault / escdefault, DONE
// (0x4a9c80 / 0x4a9c09). F1..F10 are left for the game's key handler (0x4aa019): F1
// closes the dialog there (toggleUnitInfo; retail stacks another). Ours lets a press
// off the dialog through to the game (docs/ta-port-plan.md: retail's world mouse with
// a popup up is unread), so
// a release is the dialog's only when its press was: a world drag (a right-click
// order, 0x5281ad, a box, a build line) that ends over the dialog still ends.
bool GameView::unitInfoInput(const SDL_Event& e) {
    const bool button = e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP;
    const uint32_t bit = button ? uint32_t(SDL_BUTTON(e.button.button)) : 0;
    if (e.type == SDL_MOUSEBUTTONUP && (unitInfoPressed_ & bit)) {
        unitInfoPressed_ &= ~bit;
        if (!unitInfo_) return true;   // closed under the press (Esc, F1): the release is still not the game's
    } else if (!unitInfo_) {
        if (e.type == SDL_MOUSEBUTTONDOWN) unitInfoPressed_ &= ~bit;
        return false;
    } else if (e.type == SDL_MOUSEBUTTONUP) {
        return false;   // its press went to the game
    }
    UnitInfoDialog& top = *unitInfo_;
    bool mine = e.type == SDL_MOUSEBUTTONUP;
    if (e.type == SDL_MOUSEBUTTONDOWN) {
        mine = overRect(unitInfoRect(winW_, winH_), float(e.button.x), float(e.button.y));
        unitInfoPressed_ = mine ? unitInfoPressed_ | bit : unitInfoPressed_ & ~bit;
    } else if (e.type == SDL_KEYDOWN && !chatTyping_) {
        const SDL_Keycode k = e.key.keysym.sym;
        mine = k == SDLK_ESCAPE || k == SDLK_RETURN || k == SDLK_KP_ENTER;
    }
    if (!mine) return false;
    if (button && e.button.button != SDL_BUTTON_LEFT) return true;   // the GUI answers the left button only
    std::string hit = top.view->handle(e, unitInfoLayout(top, winW_, winH_));
    for (char& ch : hit) ch = char(std::toupper(static_cast<unsigned char>(ch)));
    if (hit == "DONE") closeUnitInfo();   // any other gadget: 0x4ab0a0, it stays
    return true;
}

void GameView::drawUnitInfo(int winW, int winH) {
    if (!unitInfo_) return;
    UnitInfoDialog& d = *unitInfo_;
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
    const ta::GuiLayout L = unitInfoLayout(d, winW, winH);
    const auto& c = d.view->screen().container();
    const SDL_FRect r = L.rect(float(d.view->originX()), float(d.view->originY()), float(c.w), float(c.h));
    // The panel (a deviation from retail's tiled BackTile, client/unitinfo.h): the
    // stone rings, each a UI SCALE pixel wide, then the plain dark fill.
    const float px = std::max(1.0f, std::round(L.scale));
    SDL_FRect ring{std::round(r.x), std::round(r.y), std::round(r.w), std::round(r.h)};
    for (const auto& col : ui::kPanelRings) {
        SDL_SetRenderDrawColor(ren_, col.r, col.g, col.b, 255);
        SDL_RenderFillRectF(ren_, &ring);
        ring = {ring.x + px, ring.y + px, ring.w - 2 * px, ring.h - 2 * px};
    }
    SDL_SetRenderDrawColor(ren_, ui::kPanelFill.r, ui::kPanelFill.g, ui::kPanelFill.b, 255);
    SDL_RenderFillRectF(ren_, &ring);
    // Each GUI draws on its own surface the container's size: nothing spills past it.
    const SDL_Rect clip{int(std::floor(r.x)), int(std::floor(r.y)), int(std::ceil(r.w)), int(std::ceil(r.h))};
    SDL_RenderSetClipRect(ren_, &clip);
    d.view->draw(L);
    SDL_RenderSetClipRect(ren_, nullptr);
}
