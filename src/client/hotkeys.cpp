#include "client/hotkeys.h"

#include <cstdio>
#include <SDL.h>

#include <algorithm>
#include <sstream>

namespace ta {

const std::vector<HotkeyDef>& hotkeyDefs() {
    // key chords use SDL keycodes; sections group the config screen.
    static const std::vector<HotkeyDef> defs = {
        // The sidebar's orders on their retail keys: <SIDE>GEN.GUI's `quickkey`s (M S P A G
        // F V X C E R L K D U; FIRE ORDERS moved to Shift+F, below), which press the same buttons (GameView::taPressButton).
        {Act::Move,           "order.move",         "MOVE",            "ORDERS",    {SDLK_m, 0}},
        {Act::Attack,         "order.attack",       "ATTACK",          "ORDERS",    {SDLK_a, 0}},
        // Retail's MoveFight has no sidebar key and F is FIRE ORDERS there; here F is
        // FIGHT-MOVE and FIRE ORDERS is Shift+F (the player's choice: a stray F put an
        // army on Hold Fire).
        {Act::FightMove,      "order.fightmove",    "FIGHT-MOVE",      "ORDERS",    {SDLK_f, 0}},
        {Act::Patrol,         "order.patrol",       "PATROL",          "ORDERS",    {SDLK_p, 0}},
        {Act::Guard,          "order.guard",        "GUARD",           "ORDERS",    {SDLK_g, 0}},
        {Act::Stop,           "order.stop",         "STOP",            "ORDERS",    {SDLK_s, 0}},
        {Act::Repair,         "order.repair",       "REPAIR",          "ORDERS",    {SDLK_r, 0}},
        {Act::Reclaim,        "order.reclaim",      "RECLAIM",         "ORDERS",    {SDLK_e, 0}},
        {Act::Capture,        "order.capture",      "CAPTURE",         "ORDERS",    {SDLK_c, 0}},
        {Act::Load,           "order.load",         "LOAD",            "ORDERS",    {SDLK_l, 0}},
        {Act::Unload,         "order.unload",       "UNLOAD",          "ORDERS",    {SDLK_u, 0}},
        {Act::DGun,           "order.dgun",         "D-GUN",           "ORDERS",    {SDLK_d, 0}},
        {Act::FireOrders,     "order.fireorders",   "FIRE ORDERS",     "ORDERS",    {SDLK_f, HK_SHIFT}},
        {Act::MoveOrders,     "order.moveorders",   "MOVE ORDERS",     "ORDERS",    {SDLK_v, 0}},
        {Act::OnOff,          "unit.onoff",         "ON/OFF",          "ORDERS",    {SDLK_x, 0}},
        {Act::ToggleCloak,    "unit.togglecloak",   "CLOAK",           "ORDERS",    {SDLK_k, 0}},

        {Act::NextUnit,       "order.nextunit",     "NEXT UNIT",       "ORDERS",    {SDLK_n, 0}},
        {Act::TrackSelection, "view.track",         "TRACK SELECTION", "ORDERS",    {SDLK_t, 0}},

        {Act::SelectAll,      "select.all",         "SELECT ALL",      "SELECTION", {SDLK_a, HK_CTRL}},
        {Act::SelectSameType, "select.sametype",    "SELECT SAME TYPE","SELECTION", {SDLK_z, HK_CTRL}},
        {Act::SelectOnScreen, "select.onscreen",    "SELECT ON SCREEN","SELECTION", {SDLK_u, HK_CTRL}},
        // (Its saved name keeps the old "select.monarch" so existing bindings load.)
        {Act::SelectCommander,  "select.monarch",     "SELECT COMMANDER",  "SELECTION", {SDLK_c, HK_CTRL}},
        {Act::SelectBuilders, "select.builders",    "SELECT BUILDERS", "SELECTION", {SDLK_b, HK_CTRL}},
        {Act::SelectFactory,  "select.factories",   "SELECT FACTORIES","SELECTION", {SDLK_f, HK_CTRL}},

        {Act::SelectBoats,    "select.boats",       "SELECT BOATS",    "SELECTION", {SDLK_n, HK_CTRL}},
        {Act::SelectArmed,    "select.armed",       "SELECT ATTACKERS","SELECTION", {SDLK_w, HK_CTRL}},
        {Act::SelectOnScreenType,"select.onscreentype","ON-SCREEN TYPE","SELECTION",{SDLK_x, HK_CTRL}},
        {Act::SelectFlying,   "select.flying",      "SELECT FLYING",   "SELECTION", {SDLK_y, HK_CTRL}},
        {Act::SelfDestruct,   "unit.selfdestruct",  "SELF-DESTRUCT",   "SELECTION", {SDLK_d, HK_CTRL | HK_SHIFT}},

        // Ours (retail had no such screen); D is the D-gun.
        {Act::GiveUnits,      "unit.give",          "DIPLOMACY",       "VIEW",      {SDLK_F2, 0}},
        {Act::RetailZoom,     "view.retailzoom",      "RETAIL ZOOM",     "VIEW",      {SDLK_z, HK_SHIFT}},
        {Act::ToggleCounts,   "view.counts",        "SCORE TABLE",     "VIEW",      {SDLK_F4, 0}},
        // TotalA.exe 3.1c hard-codes F1: its key translator (0x4c1fca) makes VK_F1 key
        // 0xe2, which the in-game handler (0x495e90, case 0x4960ea) sends to the
        // UNITINFOx.GUI dialog (0x4942e0) without Shift; Shift+F1 only sets a debug
        // probe nothing draws, and Ctrl+F1 is unbound (client/unitinfo.h).
        {Act::UnitInfo,       "view.unitinfo",      "UNIT INFO",       "VIEW",      {SDLK_F1, 0}},
        // Retail: `TAB = fsr;` in gamedata/keys.tdf, commented "Full-screen radar
        // toggle". The command is registered twice in the binary, as the console
        // alias "fsr" (handler 0x427f40) and as "FullScreenRadar" (0x48e8c0);
        // both flip one bool and nothing else.
        {Act::FullScreenRadar,"view.fullradar",     "FULL-SCREEN MAP", "VIEW",      {SDLK_TAB, 0}},
        // Read by the streaming panel itself, at the title screen too (streamingPanelPress).
        {Act::StreamingPanel,"view.streaming",     "STREAMING PANEL", "VIEW",      {SDLK_F9, 0}},
        // Read by every screen's event loop, the title screen's too (fullscreenPress).
        {Act::ToggleFullscreen,"view.fullscreen",  "FULLSCREEN",      "VIEW",      {SDLK_F11, 0}},
        // Voice chat, held while talking (client/voice.h). Space is free in the game:
        // retail binds nothing to it (gamedata/keys.tdf) and nothing else here does.
        {Act::PushToTalk,     "voice.ptt",          "PUSH TO TALK",    "VOICE",     {SDLK_SPACE, 0}},
        // The +MakePoster power code on a key: a whole-map picture into the screenshots
        // folder. Only in a match with CHEAT CODES on. Retail has no key for it; Print
        // Screen is free (gamedata/keys.tdf binds nothing to it).
        {Act::MakePoster,     "view.poster",        "MAKE POSTER",     "CHEAT CODES",{SDLK_p, HK_SHIFT}},
    };
    return defs;
}

uint16_t normMod(uint16_t sdlMod) {
    uint16_t m = 0;
    if (sdlMod & KMOD_CTRL) m |= HK_CTRL;
    if (sdlMod & KMOD_SHIFT) m |= HK_SHIFT;
    if (sdlMod & KMOD_ALT) m |= HK_ALT;
    return m;
}

std::string chordName(const KeyChord& c) {
    if (!c.bound()) return "UNBOUND";
    std::string s;
    if (c.mod & HK_CTRL) s += "Ctrl+";
    if (c.mod & HK_SHIFT) s += "Shift+";
    if (c.mod & HK_ALT) s += "Alt+";
    const char* kn = SDL_GetKeyName(SDL_Keycode(c.key));
    s += (kn && *kn) ? kn : "?";
    return s;
}

bool parseChord(const std::string& s, KeyChord& out) {
    out = {};
    if (s.empty() || s == "NONE") return true;   // valid: unbound
    std::stringstream ss(s);
    std::string tok, keyName;
    while (std::getline(ss, tok, '+')) {
        std::string low = tok;
        std::transform(low.begin(), low.end(), low.begin(), ::tolower);
        if (low == "ctrl") out.mod |= HK_CTRL;
        else if (low == "shift") out.mod |= HK_SHIFT;
        else if (low == "alt") out.mod |= HK_ALT;
        else keyName = tok;   // the last non-modifier token is the key
    }
    if (keyName.empty()) return false;
    SDL_Keycode k = SDL_GetKeyFromName(keyName.c_str());
    if (k == SDLK_UNKNOWN) return false;
    out.key = int32_t(k);
    return true;
}

void Hotkeys::load(const std::map<std::string, std::string>& overrides) {
    for (const auto& d : hotkeyDefs())
        chords_[size_t(d.act)] = effectiveChord(overrides, d.act);
}

Act Hotkeys::match(int32_t key, uint16_t sdlMod) const {
    uint16_t m = normMod(sdlMod);
    for (const auto& d : hotkeyDefs()) {
        const KeyChord& c = chords_[size_t(d.act)];
        if (c.bound() && c.key == key && c.mod == m) return d.act;
    }
    return Act::Count;
}

bool pushToTalkReserved(int32_t key) {
    return key == SDLK_RETURN || key == SDLK_KP_ENTER || (key >= SDLK_0 && key <= SDLK_9) ||
           key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_UP || key == SDLK_DOWN;
}

bool Hotkeys::pushToTalkPress(int32_t key, uint16_t sdlMod) const {
    const KeyChord c = chord(Act::PushToTalk);
    const uint16_t m = normMod(sdlMod);
    if (!c.bound() || c.key != key || (m & c.mod) != c.mod) return false;
    const Act exact = match(key, sdlMod);
    return exact == Act::Count || exact == Act::PushToTalk;
}

// --- override map helpers ---------------------------------------------------

static const HotkeyDef& defFor(Act a) {
    for (const auto& d : hotkeyDefs()) if (d.act == a) return d;
    return hotkeyDefs()[0];   // unreachable
}

KeyChord effectiveChord(const std::map<std::string, std::string>& overrides, Act a) {
    const HotkeyDef& d = defFor(a);
    auto it = overrides.find(d.id);
    if (it == overrides.end()) return d.def;   // no override: the default
    KeyChord c;
    if (!parseChord(it->second, c)) return d.def;   // corrupt override: fall back
    return c;
}

void setChordOverride(std::map<std::string, std::string>& overrides, Act a, KeyChord c) {
    const HotkeyDef& d = defFor(a);
    if (c == d.def) { overrides.erase(d.id); return; }   // back to default: drop the override
    overrides[d.id] = c.bound() ? chordName(c) : "NONE";
}

static bool globalPress(const std::map<std::string, std::string>& overrides, Act a, int32_t key,
                        uint16_t sdlMod, bool typing) {
    const KeyChord c = effectiveChord(overrides, a);
    if (!c.bound() || c.key != key || normMod(sdlMod) != c.mod) return false;
    const bool character = key >= SDLK_SPACE && key <= SDLK_z;
    return !(typing && character && !(c.mod & (HK_CTRL | HK_ALT)));
}

bool streamingPanelPress(const std::map<std::string, std::string>& overrides, int32_t key,
                         uint16_t sdlMod, bool typing) {
    return globalPress(overrides, Act::StreamingPanel, key, sdlMod, typing);
}

bool fullscreenPress(const std::map<std::string, std::string>& overrides, int32_t key,
                     uint16_t sdlMod, bool typing) {
    return globalPress(overrides, Act::ToggleFullscreen, key, sdlMod, typing);
}

bool toggleFullscreenKey(const SDL_Event& e, const std::map<std::string, std::string>& overrides,
                         bool& fullscreen) {
    if (e.type != SDL_KEYDOWN || e.key.repeat || hotkeyCaptureActive ||
        !fullscreenPress(overrides, e.key.keysym.sym, e.key.keysym.mod, SDL_IsTextInputActive()))
        return false;
    // The saved flag decides (SDL_GetWindowFlags is unreliable on Wayland).
    fullscreen = !fullscreen;
    SDL_Window* w = SDL_GetWindowFromID(e.key.windowID);
    if (!w) w = SDL_GetKeyboardFocus();
    if (w) applyFullscreen(w, fullscreen);
    return true;
}

void applyFullscreen(SDL_Window* w, bool on) {
    if (SDL_SetWindowFullscreen(w, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) != 0)
        std::fprintf(stderr, "fullscreen: %s\n", SDL_GetError());
    if (on) return;
    // Leaving fullscreen into a window as big as the screen (the 1920x1080 the window
    // is created at, on a 1080p desktop) looks like nothing happened: give it three
    // quarters of the usable desktop, centred.
    SDL_RestoreWindow(w);
    const int display = std::max(0, SDL_GetWindowDisplayIndex(w));
    SDL_Rect usable{};
    if (SDL_GetDisplayUsableBounds(display, &usable) != 0 || usable.w <= 0 || usable.h <= 0) return;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(w, &ww, &wh);
    if (ww * 20 < usable.w * 19 && wh * 20 < usable.h * 19) return;   // already a real window
    const int nw = usable.w * 3 / 4, nh = usable.h * 3 / 4;
    SDL_SetWindowSize(w, nw, nh);
    SDL_SetWindowPosition(w, usable.x + (usable.w - nw) / 2, usable.y + (usable.h - nh) / 2);
}

}  // namespace ta
