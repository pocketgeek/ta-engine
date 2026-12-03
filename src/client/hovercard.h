// HOVER CARD (Options > User Interface; ours, not in retail): the pointer resting on a
// unit shows the selected-unit card (GameView::drawUnitCard, the card that hangs from the
// top bar for a single selection) beside the pointer, with only what the player may know
// of that unit. The rules, kept free of the renderer so a test can drive them:
//
//  - What the card shows (Detail). TotalA.exe's footer shows a selected unit's emblem,
//    name, health and kills for an own or ALLIED unit, and its metal / energy make and use
//    only for the shown player's own (0x46a860..0x46b789, docs/retail-gui.md "Bottom bar
//    readouts"); for the unit under the pointer, whoever owns it, only its name and health
//    (UNITNAME2 / DAMAGEBAR2, 0x46b492..0x46b55f). So: own -> Full (kills, economy,
//    squad), allied -> Allied (kills, no economy), an enemy in sight -> Enemy (portrait,
//    emblem, name, health; no kills, no economy). A unit not in sight -- a radar or sonar
//    blip on the minimap, which retail draws as a bare dot with no type -- gets no card,
//    so the card never names what radar alone has found. A spectator or replay viewer
//    gets Full for every unit it sees (a spectator sees them all: no fog).
//  - When (Dwell): the same unit under the pointer for kDelaySeconds of wall time; a
//    different unit restarts the wait, no unit hides the card at once. The unit moving
//    under a still pointer keeps it (same id).
//  - Where (place): beside the unit and the cursor, never over either while there is
//    room, inside the main view (never over the side panel, never off the window).
#pragma once

#include <algorithm>
#include <cstdint>

namespace ta::client::hovercard {

// The wait before the card shows: long enough that panning or sweeping the pointer
// across a crowd does not flash cards, short enough to read as a response.
inline constexpr float kDelaySeconds = 0.3f;

enum class Detail { None, Enemy, Allied, Full };

struct Facts {
    bool watcher = false;   // spectator or replay viewer
    bool own = false;       // the local (or shown) player's unit
    bool allied = false;    // an ally's
    bool inSight = false;   // drawn in the main view: own, sight-shared, or in line of sight
};

inline Detail detailFor(const Facts& f) {
    if (!f.inSight) return Detail::None;   // a radar blip: no type, no card
    if (f.watcher || f.own) return Detail::Full;
    return f.allied ? Detail::Allied : Detail::Enemy;
}
inline bool showsKills(Detail d) { return d == Detail::Allied || d == Detail::Full; }
inline bool showsEconomy(Detail d) { return d == Detail::Full; }

// What the pointer rests on, as one key: a unit's id, a feature's (featureKey) or a
// wreck's (bodyKey) -- a feature card's target is never mistaken for a unit's.
inline constexpr int64_t kNone = -1;
inline int64_t featureKey(int simId) { return (int64_t(1) << 40) + simId; }
inline int64_t bodyKey(int unitId) { return (int64_t(2) << 40) + unitId; }

// The pointer's dwell on one target. step() takes the target under the pointer this
// frame (kNone = none, or the card is suppressed: a unit's id, featureKey, bodyKey) and
// the frame's wall-clock seconds, and says whether the card shows.
struct Dwell {
    int64_t id = kNone;
    float t = 0;
    bool step(int64_t target, float dt) {
        if (target != id) { id = target; t = 0; return false; }
        if (id < 0) return false;
        t += std::max(0.0f, dt);
        return t >= kDelaySeconds;
    }
    void reset() { id = kNone; t = 0; }
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool overlaps(const Rect& o) const {
        return x < o.right() && o.x < right() && y < o.bottom() && o.y < bottom();
    }
    bool inside(const Rect& o) const {
        return x >= o.x && y >= o.y && right() <= o.right() + 0.01f && bottom() <= o.bottom() + 0.01f;
    }
};

inline Rect unite(const Rect& a, const Rect& b) {
    const float x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const float x1 = std::max(a.right(), b.right()), y1 = std::max(a.bottom(), b.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
}

// Where a w x h card goes: `avoid` is what it must not cover (the hovered unit's drawn
// box with the cursor's), `bounds` the main view. Tried in turn: right of `avoid`, its top
// at the pointer's row; left of it; under it; over it -- each slid along its free axis to
// stay in bounds. The first that fits and clears `avoid` wins; when none does (a unit
// zoomed up to fill the view), the card goes under-right of the pointer, clamped in.
inline Rect place(const Rect& bounds, float px, float py, const Rect& avoid, float w, float h, float gap) {
    const auto clampX = [&](float x) { return std::clamp(x, bounds.x, std::max(bounds.x, bounds.right() - w)); };
    const auto clampY = [&](float y) { return std::clamp(y, bounds.y, std::max(bounds.y, bounds.bottom() - h)); };
    const Rect tries[] = {
        {std::max(avoid.right() + gap, bounds.x), clampY(py), w, h},
        {std::min(avoid.x - gap - w, bounds.right() - w), clampY(py), w, h},
        {clampX(px - w / 2), avoid.bottom() + gap, w, h},
        {clampX(px - w / 2), avoid.y - gap - h, w, h},
    };
    for (const Rect& r : tries)
        if (r.inside(bounds) && !r.overlaps(avoid)) return r;
    return {clampX(px + gap), clampY(py + gap), w, h};
}

}  // namespace ta::client::hovercard
